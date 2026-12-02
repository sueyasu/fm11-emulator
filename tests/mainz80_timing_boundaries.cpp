// Stage 1-D: NMOS Z80 cycle-accurate instruction boundaries and interrupts.
// Expected times from Zilog Z80 CPU User Manual, Instruction Set and
// Interrupt Response timing tables. All values are T-states.
#include "Z80Core.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
struct Cpu : Z80Core {
    std::array<BYTE,65536> ram{};
    BYTE readMemory(WORD a) override {return ram[a];}
    void writeMemory(WORD a,BYTE b) override {ram[a]=b;}
};
static bool instruction(const char* name,Cpu& cpu,unsigned expected,
                        unsigned expectedPC) {
    cpu.executeInstruction();
    if(cpu.lastCycles()!=expected || cpu.instructionPC()!=expectedPC) {
        std::fprintf(stderr,"%s: clocks=%llu expected=%u pc=%04X expected=%04X\n",
            name,static_cast<unsigned long long>(cpu.lastCycles()),
            expected,cpu.instructionPC(),expectedPC);
        return false;
    }
    return true;
}
int main() {
    int failure=0;
    {
        Cpu c;
        c.state().hl=0x1234;c.state().a=0x56;
        c.ram[0]=0x22;c.ram[1]=0x00;c.ram[2]=0x20;
        c.ram[3]=0x2a;c.ram[4]=0x00;c.ram[5]=0x20;
        c.ram[6]=0x32;c.ram[7]=0x02;c.ram[8]=0x20;
        c.ram[9]=0x3a;c.ram[10]=0x02;c.ram[11]=0x20;
        if(!instruction("LD (nn),HL",c,16,3))++failure;
        if(!instruction("LD HL,(nn)",c,16,6))++failure;
        if(!instruction("LD (nn),A",c,13,9))++failure;
        if(!instruction("LD A,(nn)",c,13,12))++failure;
        if(c.state().a!=0x56 || c.state().hl!=0x1234)++failure;
    }
    {
        Cpu c;
        c.ram[0]=0xdd;c.ram[1]=0x00; // prefix ignored by NOP
        c.ram[2]=0xfd;c.ram[3]=0xdd;c.ram[4]=0x21;
        c.ram[5]=0x34;c.ram[6]=0x12; // last DD takes effect (IX)
        c.ram[7]=0xdd;c.ram[8]=0xed;c.ram[9]=0x44; // prefix ignored by NEG
        if(!instruction("DD NOP",c,8,2))++failure;
        if(!instruction("FD DD LD IX",c,18,7))++failure;
        if(c.state().ix!=0x1234)++failure;
        if(!instruction("DD ED NEG",c,12,10))++failure;
        if((c.state().r&0x7f)!=8)++failure; // DD+NOP (2), FD+DD+LD (3), DD+ED+NEG (3)
    }
    {
        Cpu c;
        c.state().hl=0x2000;c.state().de=0x2100;c.state().bc=3;
        c.ram[0]=0xed;c.ram[1]=0xb0; // LDIR
        c.ram[0x2000]=0x12;c.ram[0x2001]=0x23;c.ram[0x2002]=0x34;
        if(!instruction("LDIR first",c,21,0))++failure;
        if(c.ram[0x2100]!=0x12||c.state().bc!=2)++failure;
        if(!instruction("LDIR second",c,21,0))++failure;
        if(!instruction("LDIR last",c,16,2))++failure;
        if(c.ram[0x2102]!=0x34 || (c.state().r&0x7f)!=6)++failure;
    }
    {
        Cpu c;
        c.ram[0]=0xfb;c.ram[1]=0x00;c.ram[2]=0x76;
        c.state().sp=0x4000;
        if(!instruction("EI",c,4,1))++failure;
        c.requestIrq(); // suppressed immediately after EI
        if(c.instructionPC()!=1||c.state().sp!=0x4000)++failure;
        if(!instruction("instruction after EI",c,4,2))++failure;
        c.requestIrq(); // IM0, FFh data bus => RST 38h
        if(c.instructionPC()!=0x0038 || c.lastCycles()!=13 ||
           c.state().sp!=0x3ffe || c.readWord(0x3ffe)!=2)++failure;
    }
    {
        Cpu c;
        c.ram[0]=0xed;c.ram[1]=0x5e; // IM 2
        c.ram[2]=0xfb; c.ram[3]=0x00;
        c.ram[0x12ff]=0x56;c.ram[0x1300]=0x34;
        c.state().i=0x12;c.state().sp=0x4000;
        if(!instruction("IM2",c,8,2))++failure;
        if(!instruction("EI for IM2",c,4,3))++failure;
        if(!instruction("NOP before IM2",c,4,4))++failure;
        c.requestIrq();
        if(c.instructionPC()!=0x3456 || c.lastCycles()!=19 ||
           c.readWord(0x3ffe)!=4)++failure;
    }
    {
        Cpu c;
        c.ram[0]=0x76; // HALT
        c.state().sp=0x4000;
        c.state().iff1=1;c.state().iff2=1;
        if(!instruction("HALT",c,4,0))++failure;
        if(!instruction("HALT repeat",c,4,0))++failure;
        c.requestIrq();
        if(c.instructionPC()!=0x38 || c.readWord(0x3ffe)!=1 ||
           c.lastCycles()!=13)++failure;
    }
    {
        Cpu c;
        c.state().sp=0x4000;c.setPC(0x2000);
        c.state().iff1=1;c.state().iff2=1;
        c.ram[0x66]=0xed;c.ram[0x67]=0x45; // RETN
        c.requestNmi();
        if(c.instructionPC()!=0x66||c.lastCycles()!=11 ||
           c.state().iff1!=0||c.state().iff2!=1)++failure;
        if(!instruction("RETN",c,14,0x2000))++failure;
        if(c.state().iff1!=1)++failure;
    }
    // Interrupt between LDIR iterations: stack must contain the rewound PC,
    // and RETI/RETN must resume the remaining bytes without duplicating one.
    for(bool nmi:{false,true}) {
        Cpu c;
        c.setPC(0x2800);
        c.state().hl=0x2000;c.state().de=0x2100;c.state().bc=3;
        c.state().sp=0x4000;c.state().im=1;
        c.state().iff1=true;c.state().iff2=true;
        c.ram[0x2800]=0xed;c.ram[0x2801]=0xb0;
        c.ram[0x2000]=0x12;c.ram[0x2001]=0x34;c.ram[0x2002]=0x56;
        const WORD vector=nmi?0x66:0x38;
        c.ram[vector]=0xed;c.ram[vector+1]=nmi?0x45:0x4d;
        if(!instruction("LDIR before interrupt",c,21,0x2800))++failure;
        if(c.state().bc!=2 || c.ram[0x2100]!=0x12 ||
           (c.state().f&0x28)!=0x28)++failure;
        if(nmi)c.requestNmi();else c.requestIrq();
        if(c.instructionPC()!=vector || c.lastCycles()!=(nmi?11u:13u) ||
           c.state().sp!=0x3ffe || c.readWord(0x3ffe)!=0x2800)++failure;
        if(!instruction("return to LDIR",c,14,0x2800))++failure;
        if(c.state().sp!=0x4000 || c.state().bc!=2)++failure;
        if(!instruction("LDIR resumed",c,21,0x2800))++failure;
        if(!instruction("LDIR completed",c,16,0x2802))++failure;
        if(c.state().bc!=0 || c.state().hl!=0x2003 || c.state().de!=0x2103 ||
           c.ram[0x2100]!=0x12 || c.ram[0x2101]!=0x34 ||
           c.ram[0x2102]!=0x56 || c.ram[0x2103]!=0)++failure;
    }
    {
        // CP B (A=0, B=28h) sets both XY flags from B.
        // A flag-writing predecessor suppresses F's XY contribution to SCF.
        // A non-flag-writing NOP clears Q, allowing F to contribute instead.
        Cpu c;
        c.state().a=0;c.state().b=0x28;
        const BYTE code[]={0xb8,0x37,0xb8,0x00,0x37,0xb8,0xdd,0x37,
                           0xb8,0xf5,0xf1,0x37};
        for(unsigned i=0;i<sizeof(code);++i)c.ram[i]=code[i];
        c.state().sp=0x4000;
        if(!instruction("CP B",c,4,1) || c.state().q!=c.state().f ||
           (c.state().f&0x28)!=0x28)++failure;
        if(!instruction("SCF after CP",c,4,2) ||
           (c.state().f&0x28)!=0 || c.state().q!=c.state().f)++failure;
        if(!instruction("CP B again",c,4,3))++failure;
        if(!instruction("NOP clears Q",c,4,4) || c.state().q!=0)++failure;
        if(!instruction("SCF after NOP",c,4,5) ||
           (c.state().f&0x28)!=0x28)++failure;
        if(!instruction("CP before DD",c,4,6))++failure;
        if(!instruction("DD SCF",c,8,8) ||
           (c.state().f&0x28)!=0x28)++failure;
        if(!instruction("CP before AF transfer",c,4,9))++failure;
        if(!instruction("PUSH AF",c,11,10) || c.state().q!=0)++failure;
        if(!instruction("POP AF",c,10,11) || c.state().q!=0)++failure;
        if(!instruction("SCF after POP",c,4,12) ||
           (c.state().f&0x28)!=0x28)++failure;
        c.resetCpu();
        if(c.state().q!=0 || c.halted() || c.instructionPC()!=0)++failure;
    }
    std::printf("Z80 timing boundaries: %d failure(s)\n",failure);
    return failure?1:0;
}
