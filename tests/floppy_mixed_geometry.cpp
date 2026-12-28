// Mixed-geometry D88 media: per-track sector counts/sizes, sparse
// tracks, nonstandard IDs, capacity limits, and WRITE TRACK
// reformatting to a different geometry.
#include "FloppyDevice.h"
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
int main() {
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
    std::printf("PASS: mixed-geometry floppy media\n");
    return 0;
}
