// Hitachi HD6309 extended indexed addressing and timing checks.
// Reference: Atkinson 6809/6309 Programming Reference, indexed table p.150.
#include "Six09TestSupport.h"
#include <array>
#include <cstdio>

struct Ram6309 : Cpu6x09 {
    std::array<BYTE,65536> mem{};
    BYTE read(WORD a) override {return mem[a];}
    void write(WORD a,BYTE b) override {mem[a]=b;}
};
struct Case {const char *name;BYTE pb;unsigned emul;unsigned native;};
struct Result {unsigned cycles; WORD pc,sp; BYTE md,a;};
static Result run(BYTE pb,bool native) {
    Ram6309 cpu;
    cpu.selectModel(true);
    setReg(cpu,"cc",0);
    setReg(cpu,"pc",0x1000);
    setReg(cpu,"s",0x4000);
    setReg(cpu,"x",0x2000);
    setReg(cpu,"y",0x2100);
    setReg(cpu,"u",0x2200);
    setReg(cpu,"w",0x2300);
    setReg(cpu,"md",native?1:0);
    cpu.mem[0x1000]=0xa6; // LDA indexed; base 4 cycles
    cpu.mem[0x1001]=pb;
    cpu.mem[0xfff0]=0x12;cpu.mem[0xfff1]=0x00;
    // Extended-indirect aliases point to a nonzero test value.
    cpu.mem[0x1002]=0x30;cpu.mem[0x1003]=0x00;
    cpu.mem[0x3000]=0x31;cpu.mem[0x3001]=0x00;cpu.mem[0x3100]=0x5a;
    cpu.stepEngine();
    const auto r=cpu.registers();
    return {cpu.lastCycles(),r.pc,r.s,r.md,r.a};
}
int main() {
    const Case cases[]={
        {",X+",0x80,6,5}, {",X++",0x81,7,6},
        {"[,X++]",0x91,10,9},
        {"E,X",0x87,5,5}, {"[E,X]",0x97,8,8},
        {"F,X",0x8a,5,5}, {"[F,X]",0x9a,8,8},
        {"W,X",0x8e,5,5}, {"[W,X]",0x9e,8,8},
        {",W",0x8f,4,4}, {"[,W]",0x90,7,7},
        {"16,W",0xaf,6,6}, {"[16,W]",0xb0,9,9},
        {",W++",0xcf,5,5}, {"[,W++]",0xd0,8,8},
        {",--W",0xef,5,5}, {"[,--W]",0xf0,8,8},
        {"16,X",0x89,8,7}, {"[16,X]",0x99,11,10},
        {"D,X",0x8b,8,6}, {"[D,X]",0x9b,11,9},
        {"16,PCR",0x8d,9,7}, {"[16,PCR]",0x9d,12,10},
        {"[nn]",0x9f,9,8},
        {"invalid_92",0x92,20,22},
        {"alias_BF",0xbf,9,8},
        {"alias_DF",0xdf,9,8},
        {"alias_FF",0xff,9,8},
    };
    unsigned bad=0;
    for(const auto& c:cases) {
        for(unsigned mode=0;mode<2;++mode) {
            const unsigned expected=mode?c.native:c.emul;
            const auto result=run(c.pb,mode!=0);
            const unsigned got=result.cycles;
            if(got!=expected) {
                ++bad;
                std::fprintf(stderr,"%s pb=%02X native=%u expected=%u got=%u\n",
                             c.name,c.pb,mode,expected,got);
            }
        }
    }
    // The four indirect single-decrement encodings trap in the pinned
    // decoder. BF/DF/FF are undocumented aliases of extended indirect;
    // check their effective address as well as PC and cycle count.
    for(unsigned postbyte=0;postbyte<256;++postbyte) {
        const bool invalid=postbyte==0x92 || postbyte==0xb2 ||
                           postbyte==0xd2 || postbyte==0xf2;
        const bool alias=postbyte==0x9f || postbyte==0xbf ||
                         postbyte==0xdf || postbyte==0xff;
        for(unsigned mode=0;mode<2;++mode) {
            const auto r=run(BYTE(postbyte),mode!=0);
            const bool trap=r.pc==0x1200 && (r.md&0x40) &&
                            r.sp==0x4000-(mode?14:12);
            if(!r.cycles || trap!=invalid || bool(r.md&0x40)!=invalid ||
               (alias && (r.pc!=0x1004 || r.a!=0x5a))) {
                ++bad;
                std::fprintf(stderr,"HD6309 postbyte=%02X native=%u cycles=%u PC=%04X MD=%02X SP=%04X A=%02X\n",
                    postbyte,mode,r.cycles,r.pc,r.md,r.sp,r.a);
            }
        }
    }
    std::printf("HD6309 indexed timing: %zu postbytes x 2 modes, mismatches=%u\n",
                sizeof(cases)/sizeof(cases[0]),bad);
    return bad?1:0;
}
