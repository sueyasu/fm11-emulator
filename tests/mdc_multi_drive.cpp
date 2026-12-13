#include "MdcHddDevice.h"
#include <array>
#include <cstdio>
#include <initializer_list>

static void issue(MdcHddDevice& d,unsigned unit,BYTE op,
                  std::initializer_list<BYTE> args) {
    d.write(0xc2,BYTE(0x20|(unit>>1)));
    d.write(0xc0,op);
    for(BYTE v:args)d.write(0xc1,v);
}
static std::array<BYTE,10> result(MdcHddDevice& d) {
    if(d.busy())d.advanceNanoseconds(1000000000);
    std::array<BYTE,10> r{};
    for(auto& v:r)v=d.read(0xc1);
    return r;
}
static int exercise(bool timed) {
    MdcHddDevice d;
    const std::array<unsigned,4> records{{128,20100,30200,40300}};
    std::array<unsigned,4> writes{};
    for(unsigned u=0;u<4;++u) {
        d.load(std::vector<BYTE>(records[u]*256u,BYTE(0x30+u)),u);
        d.setHostWriter([&,u](std::size_t off,const BYTE* data,std::size_t n){
            if(off!=256 || n!=256 || data[0]!=BYTE(0xa0+u))return false;
            ++writes[u];return true;
        },u);
    }
    d.enableTiming(timed);
    for(unsigned u=0;u<4;++u) {
        const BYTE ad=BYTE(u&1);
        issue(d,u,0x14,{ad,0});
        const auto r=result(d);
        if(r[0]!=BYTE(0x10|ad) || r[4]!=d.geometry(u).type)return 1;
        issue(d,u,0x11,{BYTE((u%2?0x70:0x60)|ad),0});
        if(result(d)[0]!=BYTE(0x10|ad))return 2;
    }
    for(unsigned u=0;u<4;++u) {
        const BYTE ad=BYTE(u&1);
        issue(d,u,0x14,{ad,0});
        if(result(d)[7]!=BYTE(4|(u%2?0x80:0)))return 3;
        d.setDmaTransfer([u](unsigned ch,bool writing,std::vector<BYTE>& bytes){
            if(ch!=2 || bytes.size()!=256)return false;
            if(writing)std::fill(bytes.begin(),bytes.end(),BYTE(0xa0+u));
            else if(!std::all_of(bytes.begin(),bytes.end(),[u](BYTE b){return b==0x30+u;}))return false;
            return true;
        });
        issue(d,u,0x22,{ad,0,0,0,0,0,1,0});
        if(result(d)[0]!=BYTE(0x10|ad))return 4;
        issue(d,u,0x23,{ad,0,0,0,0,1,1,0});
        if(timed) {
            if(!d.busy())return 5;
            // Change both controller selection and DMA channel while busy.
            d.write(0xc2,BYTE(0x30|((u>>1)^1)));
        }
        if(result(d)[0]!=BYTE(0x10|ad))return 6;
        for(unsigned v=0;v<4;++v) {
            if(d.image(v)[256]!=BYTE(v<=u?0xa0+v:0x30+v) ||
               writes[v]!=(v<=u?1u:0u))return 7;
        }
    }
    // LBA 32 is valid on drive 1, but CHR record 32 is invalid on drive 0.
    d.setDmaTransfer([](unsigned,bool,std::vector<BYTE>&){return true;});
    issue(d,1,0x22,{1,0,0,0,0,32,1,0});
    if(result(d)[0]!=0x11)return 8;
    issue(d,0,0x22,{0,0,0,0,0,32,1,0});
    if(result(d)[2]!=0x80)return 9;
    // A failed DMA on an odd unit must retain the AD bit in the result.
    d.setDmaTransfer([](unsigned,bool,std::vector<BYTE>&){return false;});
    issue(d,3,0x23,{1,0,0,0,0,1,1,0});
    if(result(d)[0]!=0x91 || writes[3]!=1)return 10;
    d.eject(2);
    for(unsigned u:{2u,4u,5u,6u,7u}) {
        issue(d,u,0x14,{BYTE(u&1),0});
        if((result(d)[0]&0x80)==0)return 11;
        issue(d,u,0x22,{BYTE(u&1),0,0,0,0,0,1,0});
        if((result(d)[0]&0x80)==0)return 12;
    }
    if(!d.present(0)||!d.present(1)||d.present(2)||!d.present(3)||d.present(4))return 13;
    if(timed) {
        // Seek positions are per drive; drive 0 stays at cylinder zero.
        issue(d,1,0x11,{0x61,0});result(d);
        issue(d,1,0x20,{1,0,0,10,0,0,0,0});
        if(d.nextEventNanoseconds()!=6000000)return 14;
        result(d);
        issue(d,0,0x10,{0,0});
        if(d.nextEventNanoseconds()!=2000000)return 15;
        result(d);
        issue(d,1,0x10,{1,0});
        if(d.nextEventNanoseconds()!=6000000)return 16;
        result(d);
        // Eject/replace cancels pending DMA, never writes into new media.
        issue(d,3,0x23,{1,0,0,0,0,1,1,0});
        if(!d.busy())return 17;
        d.load(std::vector<BYTE>(256,0x55),3);
        d.advanceNanoseconds(1000000000);
        if(d.busy()||d.irqPending()||d.image(3)[0]!=0x55||writes[3]!=1)return 18;
    }
    return 0;
}
int main() {
    for(bool timed:{false,true}) {
        const int rc=exercise(timed);
        if(rc) {
            std::fprintf(stderr,"MDC multi-drive %s: check %d failed\n",timed?"timed":"fast",rc);
            return rc;
        }
    }
    std::puts("PASS: four MDC drives, geometry, modes, DMA and write isolation");
    return 0;
}
