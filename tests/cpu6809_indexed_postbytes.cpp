// Exhaustive MC6809 indexed postbyte timing/legality regression.
// Reference: Motorola M6809PM/AD Appendix F, Table F-2.
// Documented modes retain the Motorola timing oracle. Undocumented modes
// are counted separately; Appendix F does not specify their timing.
#include "Six09TestSupport.h"
#include <array>
#include <cstdint>
#include <cstdio>

namespace {
struct RamCpu : Cpu6x09 {
    std::array<BYTE,65536> memory{};
    BYTE read(WORD address) override { return memory[address]; }
    void write(WORD address,BYTE value) override { memory[address]=value; }
};

int extraCycles(unsigned pb) {
    if(pb<0x80)return 1; // all 128 five-bit signed displacements
    const unsigned mode=pb&15;
    const bool indirect=(pb&0x10)!=0;
    switch(mode) {
    case 0x00: case 0x02: return indirect?-1:2;
    case 0x01: case 0x03: return indirect?6:3;
    case 0x04: return indirect?3:0;
    case 0x05: case 0x06: case 0x08: case 0x0c:
        return indirect?4:1;
    case 0x09: case 0x0b:
        return indirect?7:4;
    case 0x0d: return indirect?8:5;
    case 0x0f: return pb==0x9f?5:-1;
    default: return -1; // E/F/W offsets are 6309-only
    }
}

struct Op {
    unsigned opcode;
    unsigned base;
};

unsigned execute(const Op& test,BYTE postbyte) {
    RamCpu cpu;
    cpu.selectModel(false);
    setReg(cpu,"cc",0);
    cpu.memory[0xfffe]=0x10;
    cpu.memory[0xffff]=0x00;
    cpu.resetEngine();setReg(cpu,"cc",0);
    setReg(cpu,"x",0x2000);
    setReg(cpu,"y",0x2000);
    setReg(cpu,"u",0x2000);
    setReg(cpu,"s",0x4000);
    unsigned pos=0x1000;
    if(test.opcode>0xff)cpu.memory[pos++]=BYTE(test.opcode>>8);
    cpu.memory[pos++]=BYTE(test.opcode);
    cpu.memory[pos++]=postbyte;
    // Extra 8/16-bit displacement and [nn] operands default to zero.
    // A fresh CPU is used for each trial to avoid autoincrement state.
    cpu.stepEngine();
    return cpu.lastCycles();
}
}

int main() {
    // Representative instructions from all indexed opcode families,
    // including the MC6809 prefixed instruction pages.
    constexpr Op ops[] = {
        {0x30,4},    // LEAX
        {0x60,6},    // NEG memory RMW
        {0x6e,3},    // JMP
        {0xa6,4},    // LDA
        {0xa7,4},    // STA
        {0xe7,4},    // STB
        {0x10ae,6},  // LDY
        {0x11a3,7},  // CMPU
    };
    unsigned legal=0,undocumented=0,failed=0;
    for(unsigned pb=0;pb<256;++pb) {
        const int extra=extraCycles(pb);
        if(extra<0){++undocumented;continue;} ++legal;
        for(const auto& test:ops) {
            const unsigned got=execute(test,BYTE(pb));
            const unsigned expected=test.base+unsigned(extra);
            if(got!=expected) {
                if(failed<30)
                    std::fprintf(stderr,
                      "FAIL opcode=%04X postbyte=%02X expected=%u got=%u\n",
                      test.opcode,pb,expected,got);
                ++failed;
            }
        }
    }
    std::printf("MC6809 indexed postbytes: %u documented, %u undocumented (not timing-graded), "
                "%zu opcode families, %u discrepancies\n",
                legal,undocumented,sizeof(ops)/sizeof(ops[0]),failed);
    return legal==217 && undocumented==39 && failed==0 ? 0 : 1;
}
