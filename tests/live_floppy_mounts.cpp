#include "LiveFloppyMounts.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
void writeImage(const std::string& path,std::size_t length,BYTE fill) {
    std::ofstream out(path,std::ios::binary);
    std::vector<BYTE> bytes(length,fill);
    out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    if(!out)throw std::runtime_error("test image creation failed");
}
// Synthetic canonical D88/D77 container with a bad CRC/deleted mark
// in sector one. The filename extension must not affect its metadata.
std::vector<BYTE> container(unsigned ch) {
    std::vector<BYTE> img(0x2b0);
    img[0x1b]=ch?0x20:0;
    auto put=[&](std::size_t at,unsigned val,unsigned n) {
        for(unsigned i=0;i<n;++i)img[at+i]=BYTE(val>>(8*i));
    };
    const unsigned sectors=ch?26:16;
    for(unsigned t=0;t<(ch?154u:80u);++t) {
        put(0x20+t*4,unsigned(img.size()),4);
        const unsigned size=ch && t==0?128:256;
        for(unsigned r=1;r<=sectors;++r) {
            const auto pos=img.size();img.resize(pos+16+size,0);
            img[pos]=BYTE(t/2);img[pos+1]=BYTE(t&1);
            img[pos+2]=BYTE(r);img[pos+3]=BYTE(size==256);
            put(pos+4,sectors,2);img[pos+6]=size==128?0x40:0;
            if(t==0 && r==1){img[pos+7]=0x10;img[pos+8]=0xb0;}
            put(pos+14,size,2);
            std::fill_n(img.begin()+pos+16,size,BYTE(r));
        }
    }
    put(0x1c,unsigned(img.size()),4);
    return img;
}
void writeContainer(const std::string& path,const std::vector<BYTE>& img) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.write(reinterpret_cast<const char*>(img.data()),img.size());
    if(!out)throw std::runtime_error("test container creation failed");
}
std::vector<BYTE> readContainer(const std::string& path) {
    std::ifstream in(path,std::ios::binary);
    return {std::istreambuf_iterator<char>{in},std::istreambuf_iterator<char>{}};
}
// The actual frontend loader and host writers are used, including
// persistence on a deleted-mark write, remount and header protection.
bool containerRoundTrips(const std::filesystem::path& base) {
    auto f=std::make_shared<FloppyDevice>();
    HostImageSync sync;
    auto mounts=std::make_shared<LiveFloppyMounts>(f,sync);
    mounts->installWriters();
    for(unsigned ch=0;ch<2;++ch)for(const char* ext:{".d88",".d77"}) {
        const auto path=(base/(std::to_string(ch)+ext)).string();
        auto img=container(ch);
        writeContainer(path,img);
        mounts->exchange(ch,0,path);
        const unsigned size=ch?128:256;
        if(f->sectorLength(ch,0,0,1)!=size ||
           !f->beginSector(ch,0,0,1,0,false))return false;
        for(unsigned i=0;i<size;++i)if(f->transferRead(ch)!=1)return false;
        if(f->transferStatus(ch)!=0x28)return false;
        if(!f->beginSector(ch,0,0,2,0,true,0xa1))return false;
        for(unsigned i=0;i<size;++i)f->transferWrite(ch,0x72);
        if(f->transferStatus(ch)!=0)return false;
        const auto saved=readContainer(path);
        const auto h=0x2b0+16+size;
        img[h+7]=0x10;
        std::fill_n(img.begin()+h+16,size,0x72);
        if(saved!=img)return false; // only that header mark and sector change
        mounts->exchange(ch,0,{});
        mounts->exchange(ch,0,path);
        if(f->sectorReadStatus(ch,0,0,1)!=0x28 ||
           !f->beginSector(ch,0,0,2,0,false))return false;
        for(unsigned i=0;i<size;++i)if(f->transferRead(ch)!=0x72)return false;
        if(f->transferStatus(ch)!=0x20)return false;
        // Format side 1 without altering side 0's data or error/mark
        // metadata. The whole-container writer must work for D77 too.
        std::vector<BYTE> stream;
        const unsigned sectors=ch?26:16;
        const auto track1=0x2b0+sectors*(16+size);
        for(unsigned r=1;r<=sectors;++r) {
            stream.insert(stream.end(),{0xfe,0,1,BYTE(r),1,0xf7,0xfb});
            stream.insert(stream.end(),256,0xe5);
            stream.push_back(0xf7);
            std::fill_n(img.begin()+track1+(r-1)*(16+256)+16,256,0xe5);
        }
        if(!f->formatTrack(ch,0,1,0,stream) || readContainer(path)!=img)return false;
        mounts->exchange(ch,0,{});
        mounts->exchange(ch,0,path);
        if(f->sectorReadStatus(ch,0,0,1)!=0x28 ||
           !f->beginSector(ch,0,1,1,0,false))return false;
        for(unsigned i=0;i<256;++i)if(f->transferRead(ch)!=0xe5)return false;
        if(f->transferStatus(ch)!=0)return false;
        // Remount the very same file with the on-media protection bit.
        mounts->exchange(ch,0,{});img[0x1a]=0x10;writeContainer(path,img);
        mounts->exchange(ch,0,path);
        if(!f->writeProtected(ch,0) ||
           f->beginSector(ch,0,0,2,0,true) || f->transferStatus(ch)!=0x40 ||
           f->formatTrack(ch,0,0,0,{}) || readContainer(path)!=img)return false;
        mounts->exchange(ch,0,{});
    }
    return sync.shutdown();
}
// Variable-size containers can coincide with an implicit RAW size.
bool sameSizeContainerRoundTrips(const std::filesystem::path& base) {
    auto f=std::make_shared<FloppyDevice>();
    HostImageSync sync;
    auto mounts=std::make_shared<LiveFloppyMounts>(f,sync);
    mounts->installWriters();
    for(unsigned ch=0;ch<2;++ch) {
        const std::size_t rawSize=ch?77u*2*8*1024:327680;
        for(const char* ext:{".D77",".d88",".img"}) {
            const auto path=(base/(std::string("same-")+std::to_string(ch)+ext)).string();
            std::vector<BYTE> img(rawSize,0xa5);
            std::fill_n(img.begin(),0x2b0+16,0);
            auto put32=[&](unsigned off,std::uint32_t n) {
                for(unsigned i=0;i<4;++i)img[off+i]=BYTE(n>>(8*i));
            };
            img[0x1b]=ch?0x20:0;
            put32(0x1c,std::uint32_t(rawSize));put32(0x20,0x2b0);
            img[0x2b0+2]=9;img[0x2b0+4]=1;img[0x2b0+14]=128;
            writeContainer(path,img);
            mounts->exchange(ch,0,path);
            if(!f->sectorPresent(ch,0,0,9,0) || f->sectorPresent(ch,0,0,1,0) ||
               f->sectorLength(ch,0,0,9,0)!=128)return false;
            // Reject a recognized but invalid container without changing
            // the current medium, even when it has a known RAW size.
            const auto invalid=(base/(std::string("invalid-")+std::to_string(ch)+ext)).string();
            put32(0x24,0x2b0);writeContainer(invalid,img);
            try {mounts->exchange(ch,0,invalid);return false;}
            catch(const std::invalid_argument&) {}
            if(mounts->path(ch,0)!=path || !f->sectorPresent(ch,0,0,9,0))return false;
            // Keep the payload length identical, but replace the ID.
            std::vector<BYTE> fmt={0xfe,0,0,7,0,0xf7,0xfb};
            fmt.insert(fmt.end(),128,0x44);fmt.push_back(0xf7);
            if(!f->formatTrack(ch,0,0,0,fmt) ||
               readContainer(path).size()!=rawSize)return false;
            mounts->exchange(ch,0,{});
            mounts->exchange(ch,0,path);
            std::size_t offset=0;
            if(!f->sectorOffset(ch,0,0,7,0,offset) ||
               f->sectorPresent(ch,0,0,9,0) || f->read(ch,offset)!=0x44)return false;
            mounts->exchange(ch,0,{});
        }
    }
    return sync.shutdown();
}
BYTE firstByte(const std::string& path) {
    std::ifstream in(path,std::ios::binary);
    return BYTE(in.get());
}
}
int main() {
    char name[]="/tmp/fm11-hot-fdd-XXXXXX";
    const char* dir=::mkdtemp(name);
    if(!dir)return 1;
    const auto base=std::filesystem::path(dir);
    const auto imageA=(base/"a.img").string();
    const auto imageB=(base/"b.dsk").string();
    const auto imageC=(base/"c.raw").string();
    const auto imageHd=(base/"hd.img").string();
    writeImage(imageA,40u*2*16*256,0x11);
    writeImage(imageB,40u*2*16*256,0x22);
    writeImage(imageC,40u*2*16*256,0x33);
    writeImage(imageHd,77u*2*8*1024,0x44);
    auto fdc=std::make_shared<FloppyDevice>();
    HostImageSync sync;
    auto mounts=std::make_shared<LiveFloppyMounts>(fdc,sync);
    mounts->installWriters();

    mounts->exchange(0,0,imageA);
    if(!fdc->has2d(0) || fdc->raw2d(0)[0]!=0x11)return 2;
    if(!fdc->beginSector(0,0,0,1,0,true))return 3;
    // Commit one complete sector, then interrupt a different partial
    // write. Neither that sector nor the replacement may be modified.
    for(unsigned n=0;n<256;++n)fdc->transferWrite(0,0x99);
    if(firstByte(imageA)!=0x99)return 6;
    if(!fdc->beginSector(0,0,0,2,0,true))return 3;
    fdc->transferWrite(0,0x88);
    if(!mounts->exchange(0,0,imageB))return 4;
    if(fdc->transferPosition(0)!=fdc->transferLength(0) ||
       (fdc->transferStatus(0)&2))return 5;
    for(unsigned n=1;n<256;++n)fdc->transferWrite(0,0x88);
    {
        std::ifstream old(imageA,std::ios::binary);
        old.seekg(256);
        if(BYTE(old.get())!=0x11 || firstByte(imageB)!=0x22)return 27;
    }
    if(mounts->path(0,0)!=imageB || fdc->raw2d(0)[0]!=0x22)return 7;
    if(!fdc->beginSector(0,0,0,1,0,true))return 8;
    for(unsigned n=0;n<256;++n)fdc->transferWrite(0,0x66);
    if(firstByte(imageB)!=0x66 || firstByte(imageA)!=0x99)return 9;

    // A second virtual drive cannot mount the same physical file even
    // through an alias; the existing media must remain unchanged.
    mounts->exchange(0,1,imageC);
    try {mounts->exchange(0,1,imageB);return 10;}
    catch(const std::runtime_error&) {}
    if(mounts->path(0,1)!=imageC || fdc->raw2d(1)[0]!=0x33)return 11;
    const auto link=(base/"alias.raw").string();
    std::filesystem::create_symlink(imageB,link);
    try {mounts->exchange(0,1,link);return 12;}
    catch(const std::runtime_error&) {}
    if(mounts->path(0,1)!=imageC)return 13;

    // Validation must finish before any host descriptor is detached.
    const auto invalid=(base/"wrong.bin").string();
    writeImage(invalid,100,0xee);
    try {mounts->exchange(0,0,invalid);return 14;}
    catch(const std::invalid_argument&) {}
    if(mounts->path(0,0)!=imageB || fdc->raw2d(0)[0]!=0x66)return 15;

    // The two controllers share a callback but maintain independent slots.
    mounts->exchange(1,3,imageHd);
    if(!fdc->has2hd(3) || !fdc->has2d(1))return 16;
    mounts->exchange(0,0,{});
    if(fdc->has2d(0) || mounts->path(0,0)!="")return 17;
    if(!fdc->has2hd(3) || !fdc->has2d(1))return 18;
    mounts->exchange(0,0,imageA);
    if(fdc->raw2d(0)[0]!=0x99)return 19;
    // Packed native 2HD: 26 x 128-byte boot sectors, then 256-byte sectors.
    const auto compact=(base/"compact.img").string();
    writeImage(compact,FloppyDevice::compact2hdSize,0x55);
    mounts->exchange(1,0,compact);
    if(fdc->sectorLength(1,0,0,26,0)!=128 ||
       fdc->sectorLength(1,0,1,1,0)!=256)return 21;
    for(const auto& address:std::array<std::array<unsigned,3>,3>{
            {{0,0,26},{0,1,1},{76,1,26}}}) {
        const auto [track,side,sector]=address;
        if(!fdc->beginSector(1,track,side,sector,0,true))return 22;
        const auto length=fdc->transferLength(1);
        for(std::size_t n=0;n<length;++n)fdc->transferWrite(1,0x77);
        if(fdc->transferStatus(1)!=0)return 23;
    }
    std::ifstream packedIn(compact,std::ios::binary);
    std::vector<BYTE> packed(std::istreambuf_iterator<char>{packedIn},
                             std::istreambuf_iterator<char>{});
    if(packed.size()!=FloppyDevice::compact2hdSize ||
       packed!=fdc->image2hd(0))return 24;
    if(packed[25*128-1]!=0x55 || packed[25*128]!=0x77 ||
       packed[26*128+255]!=0x77 || packed[26*128+256]!=0x55 ||
       packed[packed.size()-257]!=0x55 || packed.back()!=0x77)return 25;
    mounts->exchange(1,0,{});
    mounts->exchange(1,0,compact);
    if(fdc->image2hd(0)!=packed)return 26;
    // A busy drive may be ejected without cancelling another drive's
    // independent timed operation. Invalid media must not abort I/O.
    fdc->enableSeekTiming(true);
    if(!fdc->beginTypeII(0,0,0,0,1,0x80) ||
       !fdc->beginTypeII(1,3,0,0,1,0x80))return 28;
    try {mounts->exchange(0,0,invalid);return 29;}
    catch(const std::invalid_argument&) {}
    if(!fdc->typeIIBusy(0,0) || !fdc->typeIIBusy(1,3))return 30;
    if(!mounts->exchange(0,0,{}) || fdc->typeIIBusy(0,0) ||
       !fdc->typeIIBusy(1,3) || fdc->has2d(0))return 31;
    mounts->exchange(0,0,imageA);
    if(firstByte(imageA)!=0x99)return 32;
    if(!fdc->beginTypeI(0,0,0x00) || !mounts->exchange(0,0,{}) ||
       fdc->seekBusy(0,0))return 33;
    mounts->exchange(0,0,imageA);
    if(!fdc->beginTrackWrite(0,0,0,0) ||
       !fdc->takeTrackByte(0,0x55) ||
       !mounts->exchange(0,0,{}) || fdc->trackBusy(0,0) ||
       firstByte(imageA)!=0x99)return 34;
    // Reopen media from disk after reset, rather than checking only
    // the controller's cached bytes. Exercise completed and aborted writes.
    mounts->exchange(0,0,imageA);
    fdc->resetRegisters();
    mounts->exchange(0,0,{});
    mounts->exchange(0,0,imageA);
    if(fdc->raw2d(0)[0]!=0x99 || fdc->raw2d(0)[256]!=0x11)return 35;
    if(!sync.shutdown())return 20;
    if(!containerRoundTrips(base))return 36;
    if(!sameSizeContainerRoundTrips(base))return 37;
    std::filesystem::remove_all(base);
    return 0;
}
