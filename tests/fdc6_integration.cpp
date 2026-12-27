// Final MB8877A guest-port sweep. The per-command transfer/format tests
// remain the detailed data-path oracle; this test checks dispatch, flags,
// status, IRQ, cancellation and recovery across every command byte.
#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

namespace {
#define CHECK(expr) do { if(!(expr)) { \
    std::fprintf(stderr,"line %d: %s\n",__LINE__,#expr); return false; \
} } while(0)

struct Bus {
    Machine m;
    Main6809Board* c9=nullptr;
    Main8088Board* c8=nullptr;
    std::shared_ptr<FloppyDevice> f;
    bool timed;
    Bus(bool x86,bool t,bool strict):timed(t) {
        if(x86) {
            auto cpu=std::make_unique<Main8088Board>(CpuType::I8088);
            c8=cpu.get();m.addBoard(std::move(cpu));
        } else {
            auto cpu=std::make_unique<Main6809Board>(CpuType::MC6809);
            c9=cpu.get();m.addBoard(std::move(cpu));
        }
        f=m.systemBoard().floppyDevice();
        f->load2d(std::vector<BYTE>(40u*2*16*256,0x35));
        f->load2hd(std::vector<BYTE>(77u*2*26*256,0x68));
        m.reset();
        f->enableSeekTiming(t);
        f->enableHardwareControl(strict);
        for(unsigned ch=0;ch<2;++ch) {
            w(base(ch)+4,ch?0x41:1); // head 1, MFM
            w(base(ch)+5,ch?0:0x80);
            if(c8)w(0x1a,BYTE(4+ch));else w(0xfd50+ch,0);
        }
        tick(FloppyDevice::miniSpinupDelayNs);
    }
    static WORD base(unsigned ch){return ch?0xfd30:0xfd18;}
    void w(WORD p,BYTE v){if(c8)c8->bus().writeIo(p,v);else c9->writeCpu(p,v);}
    BYTE r(WORD p){return c8?c8->bus().readIo(p):c9->readCpu(p);}
    void tick(std::uint64_t ns){m.advanceTimeNanoseconds(ns);}
    bool irq(unsigned ch){return (r(base(ch)+7)&0x40)!=0;}
    bool drq(unsigned ch){return (r(base(ch)+7)&0x80)!=0;}
    bool event() {
        const auto next=f->nextDiskEventNanoseconds();
        if(next==UINT64_MAX)return false;
        tick(std::max<std::uint64_t>(1,next));
        return true;
    }
    bool waitIrq(unsigned ch) {
        for(unsigned i=0;i<1000 && !irq(ch);++i)if(!event())return false;
        return irq(ch);
    }
    // Every opcode starts on cylinder 1, head 1, with inward direction
    // and a matching track register; no dependency on the prior case.
    bool position(unsigned ch) {
        const WORD b=base(ch);
        w(b,0xd0);w(b,0x08);
        CHECK(waitIrq(ch));CHECK((r(b)&0x9d)==4);
        w(b+3,1);w(b,0x18);
        CHECK(waitIrq(ch));CHECK((r(b)&0x9d)==0);
        CHECK(f->headTrack(ch,0)==1 && r(b+1)==1);
        w(b+2,1);w(b+3,2);
        return true;
    }
};

bool typeI(Bus& a,unsigned ch,BYTE cmd) {
    const WORD b=a.base(ch);
    a.w(b,cmd);
    CHECK(a.f->commandLatch(ch)==cmd);
    const unsigned kind=cmd>>4;
    const unsigned head=kind==0 || kind>=6?0:2;
    const unsigned tr=kind<2 || (cmd&0x10)?head:1;
    if(a.timed) {
        // MB8877A step rates: 6/12/20/30 ms at 1 MHz, half
        // at 2 MHz. Verify all four rates on real guest ports.
        constexpr unsigned rates[]={6,12,20,30};
        const auto step=std::uint64_t(rates[cmd&3])*(ch?500000ULL:1000000ULL);
        a.tick(step-1);
        CHECK((a.r(b)&1) && a.f->headTrack(ch,0)==1 && !a.irq(ch));
        a.tick(1);
        CHECK(a.f->headTrack(ch,0)==head && a.r(b+1)==tr);
    }
    CHECK(a.waitIrq(ch));
    CHECK(a.f->typeIStatusMode(ch) && !a.f->controllerBusy(ch));
    CHECK(a.f->headTrack(ch,0)==head && a.r(b+1)==tr);
    const BYTE expected=BYTE((head==0?4:0) | ((cmd&0xc)?0x20:0) |
                              ((cmd&4) && tr!=head?0x10:0));
    CHECK((a.r(b)&0xfd)==expected && !a.irq(ch));
    return true;
}

bool transfer(Bus& a,unsigned ch,BYTE cmd) {
    const WORD b=a.base(ch);
    a.w(b,cmd);
    const bool sector=(cmd&0xe0)==0x80 || (cmd&0xe0)==0xa0;
    // S is bit 1, C is bit 3. The selected physical side is one.
    const bool mismatch=sector && (cmd&2) && !(cmd&8);
    for(unsigned i=0;i<1000 && !a.drq(ch) && !a.irq(ch);++i)
        if(!a.event())break;
    CHECK(!a.f->typeIStatusMode(ch));
    if(mismatch) {
        CHECK(a.irq(ch) && !a.drq(ch) && a.r(b)==0x10 && !a.irq(ch));
        return true;
    }
    // All Type II/III flag combinations must reach a data phase.
    CHECK(a.drq(ch) && !a.irq(ch) && a.f->controllerBusy(ch));
    CHECK((a.r(b)&3)==3);
    const BYTE track=a.r(b+1),sec=a.r(b+2);
    a.w(b+1,0x2a);a.w(b+2,0x2b);a.w(b,0x00);
    CHECK(a.r(b+1)==track && a.r(b+2)==sec && a.f->commandLatch(ch)==cmd);
    a.w(b,0xd0);
    CHECK(!a.f->controllerBusy(ch) && !a.drq(ch) && !a.irq(ch));
    CHECK(!a.f->typeIStatusMode(ch) && (a.r(b)&3)==0);
    // No stale completion or write from the aborted data phase.
    a.tick(2*FloppyDevice::revolutionNanoseconds(ch));
    CHECK(!a.drq(ch) && !a.irq(ch));
    return true;
}

bool force(Bus& a,unsigned ch,BYTE cmd) {
    const WORD b=a.base(ch);
    const BYTE select=ch?0:0x80;
    a.w(b,cmd);
    CHECK(a.f->commandLatch(ch)==cmd);
    const bool immediate=(cmd&8)!=0;
    CHECK(a.irq(ch)==immediate && a.f->typeIStatusMode(ch));
    (void)a.r(b);
    CHECK(a.irq(ch)==immediate);
    // INDEX condition must expose the actual INDEX pulse in Type I
    // status at the same edge as INTRQ, even in Fast mode.
    if(cmd&4) {
        const auto next=a.f->nextDiskEventNanoseconds();
        CHECK(next!=UINT64_MAX);
        a.tick(next);
        CHECK(a.irq(ch) && (a.r(b)&2) && a.irq(ch)==immediate);
        a.tick(2000000);
        CHECK(!(a.r(b)&2));
    }
    // READY transitions without advancing a full revolution.
    a.w(b+5,BYTE(select|0x40));
    CHECK(a.irq(ch)==(immediate || bool(cmd&2)));
    CHECK(a.r(b)&0x80);
    CHECK(a.irq(ch)==immediate);
    a.w(b+5,select);
    CHECK(a.irq(ch)==(immediate || bool(cmd&1)));
    CHECK(!(a.r(b)&0x80));
    CHECK(a.irq(ch)==immediate);
    a.w(b,0xd0);
    CHECK(!a.irq(ch) && !a.drq(ch) && !a.f->controllerBusy(ch));
    return true;
}

// Abort a partial guest PIO write while the other FDC is reading.
// Exercise mixed PIO/DMA and two PIO channels through both adapters.
bool concurrent(bool x86,bool timed,unsigned abortCh,bool dma) {
    Bus a(x86,timed,true);
    const unsigned readCh=1-abortCh;
    const WORD cancel=a.base(abortCh),read=a.base(readCh);
    CHECK(a.position(abortCh) && a.position(readCh));
    const auto original=abortCh?a.f->raw2hd():a.f->raw2d();
    const BYTE expected=readCh?0x68:0x35;
    auto put=[&](unsigned p,BYTE v) {
        if(a.c8)a.c8->bus().writeMemory(p,v);else a.c9->writePhysical(p,v);
    };
    auto get=[&](unsigned p) {
        return a.c8?a.c8->bus().readRam(p):a.c9->readPhysical(p);
    };
    if(dma) {
        for(unsigned p=0x3fff;p<=0x4100;++p)put(p,0xa7);
        if(x86) {
            const WORD p=WORD(0x10+2*readCh);
            a.w(0x1c,0);a.w(p,0);a.w(p,0x40);
            a.w(p+1,0xff);a.w(p+1,0);
            a.w(0x20+readCh,0);a.w(0x1b,BYTE(0x44+readCh));
            a.w(0x1a,BYTE(readCh));
        } else {
            const WORD p=WORD(0xfd40+4*readCh);
            a.w(p,0x40);a.w(p+1,0);a.w(p+2,1);a.w(p+3,0);
            a.w(0xfd94+readCh,0);a.w(0xfd50+readCh,4);
        }
    }
    a.w(cancel,0xa0);a.w(read,0x80);
    unsigned written=0,received=0;
    bool aborted=false;
    for(unsigned i=0;i<3000;++i) {
        bool progress=false;
        if(!aborted && a.drq(abortCh)) {
            a.w(cancel+3,0xa5);progress=true;
            if(++written==8) {
                a.w(cancel,0xd0);aborted=true;
                CHECK(!a.f->controllerBusy(abortCh) && !a.irq(abortCh) &&
                      !a.drq(abortCh));
            }
        }
        if(!dma && a.drq(readCh)) {
            CHECK(received<256 && a.r(read+3)==expected);
            ++received;progress=true;
        }
        if(aborted && a.irq(readCh))break;
        if(!progress && !a.event())break;
    }
    CHECK(aborted && a.irq(readCh) && a.r(read)==0 && !a.irq(readCh));
    if(dma) {
        CHECK(get(0x3fff)==0xa7 && get(0x4100)==0xa7);
        for(unsigned p=0x4000;p<0x4100;++p)CHECK(get(p)==expected);
        if(x86) {
            CHECK(a.c8->bus().dmaChannel(readCh).count==0xffff);
            CHECK((a.r(0x18)&3)==(1u<<readCh));
        } else {
            const WORD p=WORD(0xfd40+4*readCh);
            CHECK(a.r(p+2)==0 && a.r(p+3)==0 &&
                  (a.r(0xfd50+readCh)&0xc0)==0x80);
        }
    } else CHECK(received==256);
    CHECK((abortCh?a.f->raw2hd():a.f->raw2d())==original);
    a.tick(2*FloppyDevice::revolutionNanoseconds(abortCh));
    CHECK(!a.irq(abortCh) && !a.drq(abortCh) && !a.irq(readCh));
    // The cancelled controller remains usable; read back the untouched
    // sector using its normal PIO path.
    a.w(cancel,0x80);
    for(unsigned i=0;i<256;++i) {
        for(unsigned j=0;j<1000 && !a.drq(abortCh);++j)
            if(!a.event())break;
        CHECK(a.drq(abortCh) && a.r(cancel+3)==(abortCh?0x68:0x35));
    }
    CHECK(a.waitIrq(abortCh) && a.r(cancel)==0 && !a.irq(abortCh));
    return true;
}

bool sweep(bool x86,bool timed,bool strict) {
    Bus a(x86,timed,strict);
    for(unsigned ch=0;ch<2;++ch) {
        const auto initial=ch?a.f->raw2hd():a.f->raw2d();
        for(unsigned code=0;code<256;++code) {
            const BYTE cmd=BYTE(code);
            if(!a.position(ch) ||
               !(code<0x80?typeI(a,ch,cmd):
                 (code&0xf0)==0xd0?force(a,ch,cmd):transfer(a,ch,cmd))) {
                std::fprintf(stderr,"x86=%d timed=%d strict=%d ch=%u opcode=%02x\n",
                             x86,timed,strict,ch,code);
                return false;
            }
            CHECK(!a.f->controllerBusy(ch) && !a.f->controllerBusy(1-ch));
            CHECK(!a.irq(1-ch) && !a.drq(1-ch));
        }
        CHECK((ch?a.f->raw2hd():a.f->raw2d())==initial);
    }
    return true;
}
}

int main() {
    for(bool x86:{false,true})for(bool timed:{false,true})
        for(bool strict:{false,true})
            if(!sweep(x86,timed,strict))return 1;
    for(bool x86:{false,true})for(bool timed:{false,true})
        for(unsigned ch=0;ch<2;++ch)for(bool dma:{false,true})
            if(!concurrent(x86,timed,ch,dma)) {
                std::fprintf(stderr,"concurrent x86=%d timed=%d abort=%u dma=%d\n",
                             x86,timed,ch,dma);
                return 2;
            }
    std::puts("PASS: 4096 command/flag cases and 16 concurrent FDC cases");
    return 0;
}
