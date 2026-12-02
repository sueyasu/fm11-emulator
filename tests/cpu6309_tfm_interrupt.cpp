// Resumable TFM with an interrupt between source read and destination write.
// HD6309 behavior: interrupted source read is repeated after RTI.
// Reference: hoglet67/6809Decoder, "Undocumented 6309 Behaviours".
#include "Six09TestSupport.h"
#include <array>
#include <cstdio>
struct Cpu : Cpu6x09 {
    std::array<BYTE,65536> mem{};
    unsigned readCount=0;
    BYTE read(WORD a) override {
        if(a==0x2000)++readCount;
        return mem[a];
    }
    void write(WORD a,BYTE v) override {mem[a]=v;}
};
static bool run(unsigned kind,bool native,bool interruptAfterWrite) {
    Cpu c;
    c.selectModel(true);
    setReg(c,"cc",0);
    setReg(c,"pc",0x1000);
    setReg(c,"s",0x4000);
    setReg(c,"x",0x2000);
    setReg(c,"y",0x2100);
    setReg(c,"w",2);
    setReg(c,"md",native?1:0);
    c.mem[0x1000]=0x11; c.mem[0x1001]=0x38; c.mem[0x1002]=0x12; // TFM X+,Y+
    c.mem[0x1003]=0x12; // next NOP
    c.mem[0x2000]=0x52; c.mem[0x2001]=0x64;
    c.mem[0x1100]=0x3b; // RTI
    for(WORD vec: {WORD(0xfff6),WORD(0xfff8),WORD(0xfffc)}) {
        c.mem[vec]=0x11; c.mem[WORD(vec+1)]=0x00;
    }
    c.stepEngine(); // first TFM source read
    if(c.programCounter()!=c.registers().pc || c.conditionCode()!=c.registers().cc)return false;
    if(c.registers().pc!=0x1000 || c.readCount!=1 ||
       c.mem[0x2100]!=0 || c.registers().w()!=2 ||
       c.lastCycles()!=7) return false;
    if(interruptAfterWrite) {
        c.stepEngine(); // first write
        if(c.registers().pc!=0x1000 || c.mem[0x2100]!=0x52 ||
           c.registers().w()!=1 || c.lastCycles()!=2) return false;
    }
    const WORD vector=kind==0?0xfff8:kind==1?0xfff6:0xfffc;
    const auto entry=c.pulseInterrupt(vector);
    const unsigned frame=kind==1?3:(native?14:12);
    const unsigned expectedCycles=kind==1?10:(native?21:19);
    const auto r=c.registers();
    if(r.pc!=0x1100 || r.s!=0x4000-frame || entry.interrupt!=vector ||
       !entry.boundary || entry.cycles!=expectedCycles ||
       c.mem[0x3ffe]!=0x10 || c.mem[0x3fff]!=0x00) {
        std::fprintf(stderr,"TFM entry: PC=%04X SP=%04X W=%04X cycles=%u vector=%04X boundary=%d savedPC=%02X%02X\n",
            r.pc,r.s,r.w(),entry.cycles,entry.interrupt,int(entry.boundary),
            c.mem[0x3ffe],c.mem[0x3fff]);
        return false;
    }
    if(c.programCounter()!=r.pc || c.conditionCode()!=r.cc)return false;
    c.stepEngine(); // RTI
    if(c.registers().pc!=0x1000)return false;
    c.stepEngine(); // repeat read if interrupted before write, otherwise read next
    const unsigned expectedReads=interruptAfterWrite?1:2;
    if(c.readCount!=expectedReads || c.registers().pc!=0x1000 ||
       c.lastCycles()!=7) return false;
    c.stepEngine(); // next write
    if(interruptAfterWrite) {
        if(c.registers().pc!=0x1003 || c.registers().w()!=0 ||
           c.mem[0x2101]!=0x64) return false;
    } else {
        if(c.registers().pc!=0x1000 || c.registers().w()!=1 ||
           c.mem[0x2100]!=0x52) return false;
        c.stepEngine(); // second read
        if(c.lastCycles()!=1)return false;
        c.stepEngine(); // second write
        if(c.lastCycles()!=2 || c.registers().w()!=0 ||
           c.registers().pc!=0x1003 || c.mem[0x2101]!=0x64)return false;
    }
    return c.registers().x==0x2002 && c.registers().y==0x2102;
}
static bool sameRegisterAndZ(bool native) {
    Cpu c;
    c.selectModel(true);
    setReg(c,"cc",0);
    setReg(c,"pc",0x1000);
    setReg(c,"s",0x4000);
    setReg(c,"x",0x2000);
    setReg(c,"w",2);
    setReg(c,"md",native?1:0);
    c.mem[0x1000]=0x11;c.mem[0x1001]=0x38;
    c.mem[0x1002]=0x11; // TFM X+,X+
    c.mem[0x2000]=0x52;c.mem[0x2002]=0x64;
    unsigned total=0;
    for(int i=0;i<4;++i) {
        c.stepEngine();
        total+=c.lastCycles();
    }
    return total==12 && c.registers().w()==0 &&
           c.registers().x==0x2004 && c.registers().pc==0x1003 &&
           c.mem[0x2001]==0x52 && c.mem[0x2003]==0x64 &&
           (c.registers().cc&0x04)!=0;
}
static bool maskedInterruptKeepsLatch(bool native) {
    Cpu c;
    c.selectModel(true);
    setReg(c,"cc",0);
    setReg(c,"pc",0x1000);
    setReg(c,"s",0x4000);
    setReg(c,"x",0x2000);
    setReg(c,"y",0x2100);
    setReg(c,"w",1);
    setReg(c,"md",native?1:0);
    setReg(c,"cc",0x10); // IRQ masked
    c.mem[0x1000]=0x11;c.mem[0x1001]=0x38;c.mem[0x1002]=0x12;
    c.mem[0x2000]=0x52;
    c.stepEngine();
    c.pulseInterrupt(0xfff8);
    c.mem[0x2000]=0x64; // do NOT repeat the read for masked IRQ
    c.stepEngine();
    return c.readCount==1 && c.mem[0x2100]==0x52 &&
           c.lastCycles()==2 && c.registers().pc==0x1003;
}

static bool illegalRegisterTrap(bool native) {
    Cpu c;
    c.selectModel(true);
    setReg(c,"cc",0);
    setReg(c,"pc",0x1000);
    setReg(c,"s",0x4000);
    setReg(c,"w",1);
    setReg(c,"cc",0x04); // Z set: abnormal completion must clear it
    setReg(c,"md",native?1:0);
    c.mem[0x1000]=0x11;c.mem[0x1001]=0x38;
    c.mem[0x1002]=0x55; // TFM illegal register indices
    c.mem[0xfff0]=0x12;c.mem[0xfff1]=0x00;
    c.stepEngine();
    return c.registers().pc==0x1200 &&
           (c.registers().md&0x40)!=0 && (c.registers().cc&0x04)==0 &&
           c.registers().w()==1;
}

int main() {
    unsigned failures=0;
    for(unsigned kind=0;kind<3;++kind)
        for(unsigned native=0;native<2;++native)
            for(unsigned after=0;after<2;++after) {
                if(!run(kind,native!=0,after!=0)) {
                    ++failures;
                    std::fprintf(stderr,"TFM interrupt test failed kind=%u native=%u afterWrite=%u\n",
                                 kind,native,after);
                }
            }
    for(unsigned native=0;native<2;++native) {
        if(!sameRegisterAndZ(native!=0)) { ++failures; std::fprintf(stderr,"TFM same-register/Z failed native=%u\n",native); }
        if(!maskedInterruptKeepsLatch(native!=0)) { ++failures; std::fprintf(stderr,"TFM masked IRQ failed native=%u\n",native); }
        if(!illegalRegisterTrap(native!=0)) { ++failures; std::fprintf(stderr,"TFM illegal register failed native=%u\n",native); }
    }
    std::printf("HD6309 TFM IRQ/FIRQ/NMI read/write restart: %u failures\n",failures);
    return failures?1:0;
}
