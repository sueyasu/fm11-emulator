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
    std::filesystem::remove_all(base);
    return 0;
}
