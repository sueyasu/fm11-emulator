// Exhaustive HD6309 PSHS/PSHU/PULS/PULU byte-mask cycle regression.
// The cycle count depends on the set of 8-bit/16-bit registers in the mask.
#include "Six09TestSupport.h"
#include <array>
#include <cstdio>
struct Ram : Cpu6x09 {
    std::array<BYTE,65536> mem{};
    BYTE read(WORD a) override {return mem[a];}
    void write(WORD a,BYTE x) override {mem[a]=x;}
};
static unsigned transferredBytes(unsigned mask) {
    unsigned bytes=0;
    for(unsigned bit=0;bit<8;++bit)if(mask&(1u<<bit))
        bytes+=(bit>=4)?2:1;
    return bytes;
}
int main() {
    unsigned fail=0;
    for(unsigned mode=0;mode<2;++mode)
        for(unsigned op=0x34;op<=0x37;++op)
            for(unsigned mask=0;mask<256;++mask) {
                Ram cpu;
                cpu.selectModel(true);
    setReg(cpu,"cc",0);
                setReg(cpu,"md",BYTE(mode));
                setReg(cpu,"pc",0x1000);
                setReg(cpu,"s",0x4000);
                setReg(cpu,"u",0x5000);
                setReg(cpu,"x",0x2000);
                setReg(cpu,"y",0x2100);
                cpu.mem[0x1000]=BYTE(op);
                cpu.mem[0x1001]=BYTE(mask);
                cpu.stepEngine();
                const unsigned expected=(mode?4u:5u)+transferredBytes(mask);
                const unsigned actual=cpu.lastCycles();
                if(actual!=expected) {
                    if(fail<20)std::fprintf(stderr,
                       "HD6309 mode=%u opcode=%02X mask=%02X expected=%u actual=%u\n",
                       mode,op,mask,expected,actual);
                    ++fail;
                }
            }
    std::printf("HD6309 stack masks: 2 modes x 4 opcodes x 256 masks, mismatches=%u\n",fail);
    return fail?1:0;
}
