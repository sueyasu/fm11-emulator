#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <cstdio>
#include <memory>
#include <vector>

#define CHECK(expr) do {if(!(expr)) {std::fprintf(stderr,"line %d: %s\n",__LINE__,#expr);return false;}} while(0)

static bool adapter(bool x86,bool timed,unsigned ch) {
    Machine m;
    auto a=std::make_unique<Main6809Board>();
    auto b=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* p=a.get();auto* q=b.get();
    if(x86)m.addBoard(std::move(b));else m.addBoard(std::move(a));
    auto f=m.systemBoard().floppyDevice();
    for(unsigned d=0;d<2;++d) {
        if(ch)f->load2hd(std::vector<BYTE>(77u*2*26*256,0),d);
        else f->load2d(std::vector<BYTE>(40u*2*16*256,0),d);
    }
    m.reset();f->enableHardwareControl(true);f->enableSeekTiming(timed);
    const WORD base=ch?0xfd30:0xfd18, select=ch?0xfd35:0xfd1d;
    const WORD irq=ch?0xfd37:0xfd1f;
    auto w=[&](WORD addr,BYTE val){if(x86)q->bus().writeIo(addr,val);else p->writeCpu(addr,val);};
    auto r=[&](WORD addr){return x86?q->bus().readIo(addr):p->readCpu(addr);};
    auto tick=[&](std::uint64_t ns){if(timed)m.advanceTimeNanoseconds(ns);};
    auto cmd=[&](BYTE c){w(base,c);tick(2000000000ULL);};
    const BYTE motor=ch?0:0x80;
    w(select,motor);w(base+4,ch?0x40:0);
    tick(FloppyDevice::miniSpinupDelayNs);
    cmd(0x08);CHECK(r(base+1)==0 && f->headTrack(ch,0)==0);
    CHECK((r(irq)&0x40) && (r(base)&0xfd)==0x24 && !(r(irq)&0x40));
    tick(1000000);CHECK(!(r(irq)&0x40)); // no reassertion
    w(base+1,5);w(base+3,7);w(base,0x10);
    if(timed) {
        const auto step=FloppyDevice::stepPeriodNs(ch,0x10);
        tick(step-1);CHECK((r(base)&1) && f->headTrack(ch,0)==0);
        tick(1);CHECK((r(base)&1) && f->headTrack(ch,0)==1 && r(base+1)==6);
        tick(step);
    }
    CHECK(f->headTrack(ch,0)==2 && r(base+1)==7);
    CHECK((r(base)&0x05)==0);
    std::size_t off=0;
    CHECK(!f->sectorOffset(ch,7,0,1,0,off)); // logical counter != physical cylinder
    cmd(0x40);CHECK(f->headTrack(ch,0)==3 && r(base+1)==7); // U=0
    cmd(0x70);CHECK(f->headTrack(ch,0)==2 && r(base+1)==6); // U=1
    cmd(0x20);CHECK(f->headTrack(ch,0)==1 && r(base+1)==6); // retain OUT
    w(select,BYTE(motor|1));cmd(0x30);
    CHECK(f->headTrack(ch,1)==0 && f->headTrack(ch,0)==1 && r(base+1)==0);
    w(select,motor);cmd(0x04);CHECK((r(base)&0x9d)==4 && r(base+1)==0);
    w(base+1,1);w(base+3,1);cmd(0x14);CHECK((r(base)&0x10) && (r(base)&4));
    w(base+1,0);w(base+3,0);cmd(0x14);CHECK((r(base)&0x9d)==4);
    if(timed){tick(16*FloppyDevice::revolutionNanoseconds(ch));CHECK(!(r(base)&0x20));}
    else {for(unsigned i=0;i<4096;++i)(void)r(base);CHECK(!(r(base)&0x20));}
    // A diskless drive can execute STEP; READY is nevertheless low.
    w(select,BYTE(motor|2));cmd(0x50);CHECK((r(base)&0x99)==0x80 && f->headTrack(ch,2)==1);
    cmd(0x04);CHECK((r(base)&0x90)==0x90);
    return true;
}

static std::vector<BYTE> badIds(unsigned badCount) {
    std::vector<BYTE> d(0x2b0);
    d[0x1a]=0x10; // write protect is a live Type-I input
    auto put32=[&](unsigned a,unsigned n){for(unsigned i=0;i<4;++i)d[a+i]=BYTE(n>>(8*i));};
    for(unsigned t=0;t<80;++t) {
        put32(0x20+4*t,unsigned(d.size()));
        for(unsigned sec=1;sec<=16;++sec) {
            auto a=d.size();d.resize(a+16+256,0);
            d[a]=BYTE(t/2);d[a+1]=BYTE(t%2);d[a+2]=BYTE(sec);d[a+3]=1;
            d[a+4]=16;d[a+15]=1;
            if(t==0 && sec<=badCount)d[a+8]=0xa0;
        }
    }
    put32(0x1c,unsigned(d.size()));return d;
}
static bool verifyIds(bool timed) {
    FloppyDevice f;f.enableHardwareControl(true);f.enableSeekTiming(timed);
    f.loadD88(badIds(16));f.writeInterface(0x1d,0x80);
    if(timed)f.advanceSeekNanoseconds(FloppyDevice::miniSpinupDelayNs);
    CHECK(f.beginTypeI(0,0,0x04));
    if(timed) {
        f.advanceSeekNanoseconds(36000000);
        f.advanceSeekNanoseconds(4*FloppyDevice::revolutionNanoseconds(0));
        CHECK(f.seekBusy(0,0));
        f.advanceSeekNanoseconds(FloppyDevice::revolutionNanoseconds(0));
    }
    CHECK((f.typeIStatus(0,0)&0xfd)==0x7c && f.irqLevel(0));
    f.loadD88(badIds(15));
    CHECK(f.beginTypeI(0,0,0x04));
    if(timed)f.advanceSeekNanoseconds(300000000);
    CHECK((f.typeIStatus(0,0)&0xfd)==0x64);
    return true;
}
static bool spinupTypeI() {
    // Regression: boot firmware turns the mini motor on and immediately
    // issues RESTORE, then rejects a completion status with NOT READY.
    // Stepping overlaps the modeled 300 ms startup, but BUSY/INTRQ
    // completion (and VERIFY's ID search) wait for READY.
    FloppyDevice f;f.enableHardwareControl(true);f.enableSeekTiming(true);
    f.load2d(std::vector<BYTE>(40u*2*16*256,0));
    const std::uint64_t spinup=FloppyDevice::miniSpinupDelayNs;
    const std::uint64_t step=FloppyDevice::stepPeriodNs(0,0x0b);
    f.writeInterface(0x1d,0x80);
    CHECK(f.beginTypeI(0,0,0x0b)); // RESTORE, head load, no verify
    f.advanceSeekNanoseconds(step);
    CHECK(f.seekBusy(0,0) && !f.irqLevel(0));
    CHECK((f.typeIStatus(0,0)&0x91)==0x81); // BUSY + NOT READY, no seek error
    f.advanceSeekNanoseconds(spinup-step-1);
    CHECK(f.seekBusy(0,0));
    f.advanceSeekNanoseconds(1);
    CHECK(!f.seekBusy(0,0) && f.irqLevel(0));
    CHECK((f.typeIStatus(0,0)&0x91)==0 && f.registerValue(0x19)==0);
    // Physical steps still happen during startup, not after it.
    f.writeRegister(0x1b,2);
    CHECK(f.beginTypeI(0,0,0x1b)); // SEEK to cylinder 2
    f.advanceSeekNanoseconds(2*step);
    CHECK(!f.seekBusy(0,0) && f.headTrack(0,0)==2);
    f.writeInterface(0x1d,0);f.writeInterface(0x1d,0x80);
    CHECK(f.beginTypeI(0,0,0x0b));
    f.advanceSeekNanoseconds(step);
    CHECK(f.headTrack(0,0)==1 && f.seekBusy(0,0));
    f.advanceSeekNanoseconds(step);
    CHECK(f.headTrack(0,0)==0 && f.seekBusy(0,0));
    CHECK((f.typeIStatus(0,0)&0x91)==0x81);
    f.advanceSeekNanoseconds(spinup-2*step);
    CHECK(!f.seekBusy(0,0) && (f.typeIStatus(0,0)&0x91)==0);
    // VERIFY must not evaluate IDs before READY, even when one advance
    // interval crosses both the step and head-settling deadlines.
    f.writeInterface(0x1d,0);f.writeInterface(0x1d,0x80);
    CHECK(f.beginTypeI(0,0,0x0f)); // RESTORE + VERIFY
    f.advanceSeekNanoseconds(100000000);
    CHECK(f.seekBusy(0,0) && (f.typeIStatus(0,0)&0x10)==0);
    f.advanceSeekNanoseconds(spinup-100000000);
    CHECK(f.seekBusy(0,0) && (f.typeIStatus(0,0)&0x90)==0);
    f.advanceSeekNanoseconds(FloppyDevice::revolutionNanoseconds(0));
    CHECK(!f.seekBusy(0,0) && f.irqLevel(0));
    CHECK((f.typeIStatus(0,0)&0x90)==0);
    // Stopping the motor ends the startup wait; completion then reports
    // the live NOT READY input instead of waiting out a dead deadline.
    f.writeInterface(0x1d,0);f.writeInterface(0x1d,0x80);
    CHECK(f.beginTypeI(0,0,0x0b));
    f.advanceSeekNanoseconds(step);
    CHECK(f.seekBusy(0,0));
    f.writeInterface(0x1d,0);
    f.advanceSeekNanoseconds(1);
    CHECK(!f.seekBusy(0,0) && (f.typeIStatus(0,0)&0x91)==0x80);
    return true;
}
int main() {
    for(bool timed:{false,true}) {
        for(bool x86:{false,true})for(unsigned ch=0;ch<2;++ch)
            if(!adapter(x86,timed,ch)){std::fprintf(stderr,"timed=%d x86=%d ch=%u\n",timed,x86,ch);return 1;}
        if(!verifyIds(timed))return 2;
    }
    if(!spinupTypeI())return 3;
    return 0;
}
