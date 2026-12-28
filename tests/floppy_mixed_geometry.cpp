// Mixed-geometry D88 media: per-track sector counts/sizes, sparse
// tracks, nonstandard IDs, capacity limits, and WRITE TRACK
// reformatting to a different geometry.
#include "FloppyDevice.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <vector>

static void put32(std::vector<BYTE>& v,std::size_t off,std::uint32_t n) {
    for(unsigned i=0;i<4;++i)v[off+i]=BYTE(n>>(8*i));
}
struct Rec {BYTE c,h,r,n;bool mfm;BYTE fill;};
static std::vector<BYTE> makeD88(BYTE media,
    const std::vector<std::vector<Rec>>& tracks) {
    std::vector<BYTE> b(0x2b0,0);
    b[0x1b]=media;
    for(unsigned t=0;t<tracks.size();++t) {
        if(tracks[t].empty())continue;
        put32(b,0x20+t*4,std::uint32_t(b.size()));
        for(const auto& rec:tracks[t]) {
            const unsigned length=128u<<rec.n;
            const auto hdr=b.size();
            b.resize(hdr+16,0);
            b[hdr]=rec.c;b[hdr+1]=rec.h;b[hdr+2]=rec.r;b[hdr+3]=rec.n;
            b[hdr+4]=BYTE(tracks[t].size());
            b[hdr+6]=BYTE(rec.mfm?0:0x40);
            b[hdr+14]=BYTE(length);b[hdr+15]=BYTE(length>>8);
            b.insert(b.end(),length,rec.fill);
        }
    }
    put32(b,0x1c,std::uint32_t(b.size()));
    return b;
}
static std::vector<Rec> uniform(unsigned track,unsigned count,BYTE n,
                                bool mfm,BYTE fill) {
    std::vector<Rec> v;
    for(unsigned i=1;i<=count;++i)
        v.push_back({BYTE(track/2),BYTE(track&1),BYTE(i),n,mfm,fill});
    return v;
}
static std::uint32_t get32(const std::vector<BYTE>& v,std::size_t off) {
    return std::uint32_t(v[off])|(std::uint32_t(v[off+1])<<8)|
           (std::uint32_t(v[off+2])<<16)|(std::uint32_t(v[off+3])<<24);
}
static std::vector<BYTE> format(const std::vector<Rec>& records,bool deleted=false) {
    std::vector<BYTE> b;
    for(const auto& r:records) {
        b.insert(b.end(),{0xfe,r.c,r.h,r.r,r.n,0xf7,BYTE(deleted?0xf8:0xfb)});
        b.insert(b.end(),128u<<r.n,r.fill);
        b.push_back(0xf7);
    }
    return b;
}
#define CHECK_GEOM(expr) do {if(!(expr)) { \
    std::fprintf(stderr,"geometry check failed at line %d: %s\n",__LINE__,#expr); \
    return false;}} while(false)
static bool rawRoundTrips() {
    struct RawCase {unsigned ch,count,n,side;std::size_t size;bool fm;};
    const RawCase cases[]={
        {0,16,1,0,327680,false},
        {1,26,1,0,FloppyDevice::padded2hdSize,false},
        {1,26,0,0,FloppyDevice::compact2hdSize,true},
        {1,26,1,1,FloppyDevice::compact2hdSize,false},
        {1,8,3,0,77u*2*8*1024,false}
    };
    for(const auto& c:cases) {
        FloppyDevice f;
        const std::vector<BYTE> initial(c.size,0x11);
        auto load=[&](FloppyDevice& d,const std::vector<BYTE>& bytes) {
            if(c.ch)d.load2hd(bytes);else d.load2d(bytes);
        };
        auto image=[&](const FloppyDevice& d) {
            return c.ch?d.image2hd():d.image2d();
        };
        load(f,initial);
        // In strict mode the selected density must be the RAW track's
        // implicit density. For the mini card the motor is enabled.
        f.enableHardwareControl(true);
        if(c.ch)f.writeInterface(0x34,BYTE(c.side|(c.fm?0:0x40)));
        else f.writeInterface(0x1d,0x80);
        unsigned saves=0;
        std::vector<BYTE> saved;
        f.setImageWriter([&](unsigned,unsigned,const std::vector<BYTE>& b){
            ++saves;saved=b;return true;
        });
        auto records=uniform(c.side,c.count,BYTE(c.n),!c.fm,0x52);
        auto rejects=[&](const std::vector<BYTE>& bytes) {
            return !f.formatTrack(c.ch,0,c.side,0,bytes) && !saves &&
                   image(f)==initial && !(c.ch?f.dirty2hd():f.dirty2d());
        };
        auto bad=records;bad.pop_back();
        CHECK_GEOM(rejects(format(bad)));
        bad=records;bad[0].n=BYTE((c.n+1)%4);
        CHECK_GEOM(rejects(format(bad)));
        bad=records;bad[0].c=1;
        CHECK_GEOM(rejects(format(bad)));
        bad=records;bad[0].h^=1;
        CHECK_GEOM(rejects(format(bad)));
        bad=records;bad[0].r=BYTE(c.count+1);
        CHECK_GEOM(rejects(format(bad)));
        bad=records;bad[0].r=2;
        CHECK_GEOM(rejects(format(bad)));
        CHECK_GEOM(rejects(format(records,true)));
        std::size_t offset=0;
        CHECK_GEOM(f.sectorOffset(c.ch,0,c.side,1,0,offset));
        std::vector<BYTE> rejectedData(128u<<c.n,0x33);
        bool sectorSaved=false;
        f.setSectorWriter([&](unsigned,unsigned,std::size_t,const BYTE*,std::size_t){
            sectorSaved=true;return true;
        });
        CHECK_GEOM(!f.writeSector(c.ch,offset,rejectedData.data(),0,true) &&
                   f.transferStatus(c.ch)==0x20 && !sectorSaved &&
                   image(f)==initial && !f.sectorDeleted(c.ch,0,c.side,1));
        if(c.ch) {
            f.writeInterface(0x34,BYTE(c.side|(c.fm?0x40:0)));
            CHECK_GEOM(rejects(format(records)));
            f.writeInterface(0x34,BYTE(c.side|(c.fm?0:0x40)));
        }
        // RAW has no physical ordering metadata: normalize interleave
        // by ID, so the live data and remounted image match.
        for(auto& r:records)r.fill=BYTE(r.r);
        std::reverse(records.begin(),records.end());
        CHECK_GEOM(f.formatTrack(c.ch,0,c.side,0,format(records)));
        CHECK_GEOM(saves==1 && saved.size()==initial.size() && saved==image(f));
        FloppyDevice reloaded;load(reloaded,saved);
        for(unsigned r=1;r<=c.count;++r) {
            std::size_t a=0,b=0;
            CHECK_GEOM(f.sectorOffset(c.ch,0,c.side,r,0,a));
            CHECK_GEOM(reloaded.sectorOffset(c.ch,0,c.side,r,0,b));
            CHECK_GEOM(a==b && f.read(c.ch,a)==r && reloaded.read(c.ch,b)==r);
            CHECK_GEOM(f.sectorLength(c.ch,0,c.side,r)==(128u<<c.n));
        }
        CHECK_GEOM(f.trackSectorCount(c.ch,0,c.side,0)==c.count &&
                   reloaded.trackSectorCount(c.ch,0,c.side,0)==c.count);
        CHECK_GEOM(saved==image(reloaded));
    }
    return true;
}
static bool containerBoundaries() {
    for(unsigned ch=0;ch<2;++ch) {
        auto initial=makeD88(ch?0x20:0,{{{0,0,1,0,true,0x11}},
                                          {{0,1,1,0,true,0x22}}});
        FloppyDevice f;
        auto load=[&](const std::vector<BYTE>& bytes) {
            if(ch)f.loadD882hd(bytes);else f.loadD88(bytes);
        };
        auto image=[&]() {return ch?f.image2hd():f.image2d();};
        load(initial);
        auto rejects=[&](const std::vector<BYTE>& bytes) {
            try {load(bytes);}catch(const std::invalid_argument&) {
                return image()==initial;
            }
            return false;
        };
        auto bad=initial;put32(bad,0x24,get32(bad,0x20));
        CHECK_GEOM(rejects(bad)); // duplicate offset
        bad=initial;put32(bad,0x24,get32(bad,0x20)+8);
        CHECK_GEOM(rejects(bad)); // first sector header crosses boundary
        bad=initial;put32(bad,0x24,get32(bad,0x20)+16+64);
        CHECK_GEOM(rejects(bad)); // first sector payload crosses boundary
        bad=initial;bad[get32(bad,0x20)+4]=2;
        CHECK_GEOM(rejects(bad)); // second header belongs to next track
        bad=initial;put32(bad,0x20+4*(ch?154:80),get32(bad,0x24));
        CHECK_GEOM(rejects(bad)); // extra capture track must not alias a mounted track
        bad=initial;put32(bad,0x24,0x100);
        CHECK_GEOM(rejects(bad)); // points into disk header

        // Reverse physical track-table offsets; insert opaque padding
        // and reserve bytes. All unmodified bytes must survive a format.
        constexpr unsigned gap=7;
        const auto second=get32(initial,0x24);
        initial.insert(initial.begin()+second,gap,0xa5);
        put32(initial,0x20,second+gap);
        put32(initial,0x24,0x2b0);
        put32(initial,0x1c,std::uint32_t(initial.size()));
        initial[second+gap+9]=0xab;
        initial[second+gap+6]=0x01; // non-density header bits are opaque
        initial[second+gap+8]=0x10; // alternative deleted-mark encoding
        initial.insert(initial.end(),3,0xcc);
        const unsigned extraEntry=0x20+4*(ch?154:80);
        const auto extra=initial.size();
        put32(initial,extraEntry,std::uint32_t(extra));
        const auto capture=makeD88(ch?0x20:0,{{{81,0,3,0,true,0x55}}});
        initial.insert(initial.end(),capture.begin()+0x2b0,capture.end());
        // A captured extra track is retained but is not exposed to the FDC.
        initial[extra+9]=0x69;
        put32(initial,0x1c,std::uint32_t(initial.size()));
        load(initial);
        auto truncatedExtra=initial;
        truncatedExtra[extra+14]=0xff;
        truncatedExtra[extra+15]=0xff;
        CHECK_GEOM(rejects(truncatedExtra));
        std::vector<BYTE> saved;
        f.setImageWriter([&](unsigned,unsigned,const std::vector<BYTE>& b){
            saved=b;return true;
        });
        // Grow the physically first track (logical side 1), shifting
        // the other track. Then shrink it and format an absent track.
        // The target is now physical side 1; the other header must survive.
        const auto untouched=std::vector<BYTE>(initial.begin()+second+gap,initial.end());
        CHECK_GEOM(f.formatTrack(ch,0,1,0,format({{0,1,3,1,true,0x66},
                                                  {0,1,7,0,true,0x77}})));
        CHECK_GEOM(saved==image() && get32(saved,0x24)==0x2b0);
        CHECK_GEOM(get32(saved,0x20)==0x2b0+272+144+gap);
        CHECK_GEOM(get32(saved,extraEntry)==extra+272);
        CHECK_GEOM(std::equal(untouched.begin(),untouched.end(),
                   saved.begin()+get32(saved,0x20)));
        CHECK_GEOM(std::all_of(saved.begin()+0x2b0+272+144,
                              saved.begin()+get32(saved,0x20),
                              [](BYTE b){return b==0xa5;}));
        CHECK_GEOM(f.formatTrack(ch,0,1,0,format({{0,1,9,0,true,0x88}})));
        CHECK_GEOM(get32(saved,0x20)==0x2b0+144+gap);
        CHECK_GEOM(get32(saved,extraEntry)==extra);
        CHECK_GEOM(std::equal(untouched.begin(),untouched.end(),
                   saved.begin()+get32(saved,0x20)));
        const auto beforeAppend=saved;
        CHECK_GEOM(f.formatTrack(ch,1,0,0,format({{1,0,4,2,true,0x99}})));
        CHECK_GEOM(get32(saved,0x28)==beforeAppend.size());
        // The host sector callback must see the relocated backing offset,
        // not a stale pre-format slot. Verify a subsequent sector write.
        std::size_t offset=0;
        CHECK_GEOM(f.sectorOffset(ch,0,0,1,0,offset));
        CHECK_GEOM(f.hostImageOffset(ch,offset)==get32(saved,0x20)+16);
        f.setSectorWriter([&](unsigned c,unsigned d,std::size_t raw,const BYTE* bytes,std::size_t n) {
            const auto at=f.hostImageOffset(c,raw,d);
            std::copy_n(bytes,n,saved.begin()+at);return true;
        });
        std::vector<BYTE> data(128,0x44);
        CHECK_GEOM(f.writeSector(ch,offset,data.data(),0,true));
        CHECK_GEOM(saved==image());
        FloppyDevice reloaded;
        if(ch)reloaded.loadD882hd(saved);else reloaded.loadD88(saved);
        CHECK_GEOM(reloaded.sectorOffset(ch,0,0,1,0,offset) &&
                   reloaded.read(ch,offset)==0x44);
        CHECK_GEOM(reloaded.sectorPresent(ch,0,1,9,0) &&
                   reloaded.sectorLength(ch,1,0,4)==512);
        // Failed persistence must not publish new IDs or change bytes.
        const auto beforeFailure=image();
        f.setImageWriter([](unsigned,unsigned,const std::vector<BYTE>&){return false;});
        CHECK_GEOM(!f.formatTrack(ch,0,1,0,format({{0,1,5,0,true,0x55}})));
        CHECK_GEOM(image()==beforeFailure && f.sectorPresent(ch,0,1,9,0));
        // A padded, absent slot cannot map to offset zero of the image.
        CHECK_GEOM(!f.writeSector(ch,3*512,data.data()));
        CHECK_GEOM(image()==beforeFailure);
    }
    return true;
}
// Exercise physical slots, not the first record with the same R.
static bool controllerSearch() {
    auto image=makeD88(0x20,{{{0,0,7,0,false,0x11},
                              {3,0,7,1,true,0x22},
                              {3,1,7,2,true,0x33},
                              {3,1,7,0,true,0x44}}});
    FloppyDevice f;
    f.loadD882hd(image);
    f.enableHardwareControl(true);
    f.writeInterface(0x34,0x40);
    // Physical head C0, Track Register C3, recorded H1.
    CHECK_GEOM(f.beginSector(1,3,0,7,0,false,0x8a));
    CHECK_GEOM(f.transferLength(1)==512 && f.transferRead(1)==0x33);
    CHECK_GEOM(f.beginSector(1,3,0,7,0,false,0x82));
    CHECK_GEOM(f.transferLength(1)==256 && f.transferRead(1)==0x22);
    CHECK_GEOM(!f.beginSector(1,0,0,7,0,false,0x80));
    f.writeInterface(0x34,0);
    CHECK_GEOM(f.beginSector(1,0,0,7,0,false,0x80));
    CHECK_GEOM(f.transferLength(1)==128 && f.transferRead(1)==0x11);
    // READ ADDRESS walks duplicate IDs by position and reports recorded
    // C/H/N; the sector register receives the ID's C.
    f.writeInterface(0x34,0x40);
    for(unsigned n:{1u,2u,0u}) {
        CHECK_GEOM(f.beginReadAddress(1,0,0,0));
        CHECK_GEOM(f.transferRead(1)==3);
        CHECK_GEOM(f.transferRead(1)==(n==1?0:1));
        CHECK_GEOM(f.transferRead(1)==7 && f.transferRead(1)==n);
        f.transferRead(1);f.transferRead(1);
        CHECK_GEOM(f.registerValue(0x32)==3);
    }
    // READ TRACK uses each physical slot's length, density, payload and CRC.
    CHECK_GEOM(f.beginReadTrack(1,0,0,0));
    std::vector<BYTE> bytes;
    for(unsigned i=0;i<f.transferLength(1);++i)bytes.push_back(f.transferRead(1));
    for(BYTE n:{1,2,0}) {
        const BYTE id[]={0xfe,3,BYTE(n==1?0:1),7,n};
        CHECK_GEOM(std::search(bytes.begin(),bytes.end(),std::begin(id),std::end(id))!=bytes.end());
    }
    CHECK_GEOM(std::count(bytes.begin(),bytes.end(),0x33)>=512);
    // Rotational search must latch the selected physical slot for FIFO
    // setup; the first duplicate may already have passed the head.
    f.enableSeekTiming(true);
    f.advanceSeekNanoseconds(FloppyDevice::revolutionNanoseconds(1)*5/8);
    CHECK_GEOM(f.beginTypeII(1,0,3,0,7,0x8a));
    f.advanceSeekNanoseconds(f.nextTypeIIEventNanoseconds());
    BYTE cmd=0;bool complete=false;
    CHECK_GEOM(f.takeTypeIIEvent(1,cmd,complete) && !complete);
    CHECK_GEOM(f.beginSector(1,3,0,7,0,false,cmd));
    CHECK_GEOM(f.transferLength(1)==128 && f.transferRead(1)==0x44);
    f.cancelTypeII(1);f.finishTransfer(1);
    // A wrong-density CRC error must not leak into a search.
    image[0x2b0+8]=0xa0;
    f.loadD882hd(image);
    CHECK_GEOM(f.typeIIFailureStatus(1,0,3,0,99)==0x10);
    f.writeInterface(0x34,0);
    CHECK_GEOM(f.typeIIFailureStatus(1,0,3,0,99)==0x18);
    // A bad ID CRC in an otherwise eligible duplicate is skipped.
    image[0x2b0+16+128+16+256+8]=0xa0;
    f.loadD882hd(image);
    f.enableSeekTiming(false);
    f.writeInterface(0x34,0x40);
    CHECK_GEOM(f.beginSector(1,3,0,7,0,false,0x8a) &&
               f.transferLength(1)==128 && f.transferRead(1)==0x44);
    // SEEK with no step and verify: an ID C=3 on physical C0
    // satisfies a Track Register of 3, but not a Track Register of 0.
    f.finishTransfer(1);
    f.writeRegister(0x31,3);f.writeRegister(0x33,3);
    CHECK_GEOM(f.beginTypeI(1,0,0x14) && !(f.typeIStatus(1,0)&0x18));
    f.writeRegister(0x31,0);f.writeRegister(0x33,0);
    CHECK_GEOM(f.beginTypeI(1,0,0x14) && (f.typeIStatus(1,0)&0x10));
    // Mixed density consumes time at two different bitrates:
    // 8x1024 MFM and 8x128 FM exceed one 2HD revolution.
    auto records=uniform(0,8,3,true,0);
    auto fm=uniform(0,8,0,false,0);
    records.insert(records.end(),fm.begin(),fm.end());
    bool rejected=false;
    try {f.loadD882hd(makeD88(0x20,{records}));}
    catch(const std::invalid_argument&) {rejected=true;}
    CHECK_GEOM(rejected);
    // A dense valid MFM track needs shorter synthesized gap bytes;
    // the last address and all 128 data bytes must still be present.
    FloppyDevice dense;
    dense.loadD88(makeD88(0,{uniform(0,32,0,true,0x5a)}));
    CHECK_GEOM(dense.beginReadTrack(0,0,0,0));
    bytes.clear();
    for(unsigned i=0;i<dense.transferLength(0);++i)bytes.push_back(dense.transferRead(0));
    const BYTE last[]={0xfe,0,0,32,0};
    auto pos=std::search(bytes.begin(),bytes.end(),std::begin(last),std::end(last));
    CHECK_GEOM(pos!=bytes.end() && std::count(pos,bytes.end(),0x5a)>=128);
    return true;
}
int main() {
    if(!controllerSearch())return 90;
    // Standard FM-11 2HD: FM 26x128 boot track, MFM 8x1024 elsewhere,
    // one sparse track and one 512-byte track.
    std::vector<std::vector<Rec>> tracks(154);
    tracks[0]=uniform(0,26,0,false,0x11);
    for(unsigned t=1;t<154;++t)tracks[t]=uniform(t,8,3,true,BYTE(t));
    tracks[5]={};                       // unformatted
    tracks[6]=uniform(6,16,2,true,0x66); // 16x512
    tracks[7]={{9,1,42,1,true,0x77}};    // nonstandard C/H/R
    FloppyDevice f;
    f.loadD882hd(makeD88(0x20,tracks),0);
    if(!f.sectorPresent(1,0,0,26,0) || f.sectorLength(1,0,0,26,0)!=128 ||
       f.sectorMfm(1,0,0,26,0))return 1;
    if(!f.sectorPresent(1,0,1,8,0) || f.sectorLength(1,0,1,8,0)!=1024 ||
       !f.sectorMfm(1,0,1,8,0) || f.sectorPresent(1,0,1,9,0))return 2;
    if(f.trackSectorCount(1,2,1,0)!=0 || f.sectorPresent(1,2,1,1,0))
        return 3;
    if(f.sectorLength(1,3,0,16,0)!=512 || f.sectorPresent(1,3,0,17,0))
        return 4;
    if(!f.sectorPresent(1,3,1,42,0) || f.sectorLength(1,3,1,42,0)!=256)
        return 5;
    // READ ADDRESS reports the recorded ID fields.
    if(!f.beginReadAddress(1,3,1,0,42))return 6;
    if(f.transferRead(1)!=9 || f.transferRead(1)!=1 ||
       f.transferRead(1)!=42 || f.transferRead(1)!=1)return 7;
    // Absent sector does not begin a transfer.
    if(f.beginSector(1,2,1,1,0,false))return 8;
    // Capacity: 16x1024 cannot fit a 2HD track.
    {
        std::vector<std::vector<Rec>> bad(154);
        bad[0]=uniform(0,16,3,true,0);
        bool rejected=false;
        try { FloppyDevice g;g.loadD882hd(makeD88(0x20,bad),0); }
        catch(const std::invalid_argument&) { rejected=true; }
        if(!rejected)return 9;
    }
    // N=4 (2048-byte sectors) is rejected for now.
    {
        std::vector<std::vector<Rec>> bad(154);
        bad[0]={{0,0,1,4,true,0}};
        bool rejected=false;
        try { FloppyDevice g;g.loadD882hd(makeD88(0x20,bad),0); }
        catch(const std::invalid_argument&) { rejected=true; }
        if(!rejected)return 10;
    }
    // WRITE TRACK reformats one track to a different geometry and
    // the persisted D88 reloads with it.
    std::vector<BYTE> persisted;
    f.setImageWriter([&](unsigned,unsigned,const std::vector<BYTE>& img) {
        persisted=img;return true;
    });
    std::vector<BYTE> stream;
    for(unsigned id=1;id<=10;++id) {
        stream.insert(stream.end(),12,0);
        stream.insert(stream.end(),{0xf5,0xf5,0xf5,0xfe,
                                    4,0,BYTE(id),2,0xf7});
        stream.insert(stream.end(),12,0);
        stream.insert(stream.end(),{0xf5,0xf5,0xf5,0xfb});
        stream.insert(stream.end(),512,BYTE(0x40+id));
        stream.push_back(0xf7);
        stream.insert(stream.end(),8,0x4e);
    }
    if(!f.formatTrack(1,4,0,0,stream))return 11;
    if(f.trackSectorCount(1,4,0,0)!=10 ||
       f.sectorLength(1,4,0,10,0)!=512 ||
       f.sectorPresent(1,4,0,11,0))return 12;
    if(persisted.empty())return 13;
    FloppyDevice g;
    g.loadD882hd(persisted,0);
    if(g.trackSectorCount(1,4,0,0)!=10 ||
       g.sectorLength(1,4,0,1,0)!=512 ||
       !g.sectorPresent(1,0,0,26,0) ||
       g.sectorLength(1,0,1,8,0)!=1024)return 14;
    if(!rawRoundTrips())return 15;
    if(!containerBoundaries())return 16;
    std::printf("PASS: mixed-geometry floppy media, RAW and D88 persistence\n");
    return 0;
}
