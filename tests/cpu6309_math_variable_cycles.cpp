// Signed operand-dependent HD6309 math timing regression.
// Hardware-derived rules: hoglet67/6809Decoder "Undocumented 6309 Behaviours".
// Tests use native/emulation, signs, magnitude and overflow, separately.
#include "Six09TestSupport.h"
#include <array>
#include <cstdint>
#include <cstdio>
struct Ram : Cpu6x09 {
    std::array<BYTE,65536> mem{};
    BYTE read(WORD a) override {return mem[a];}
    void write(WORD a,BYTE v) override {mem[a]=v;}
};
struct Case {
    const char *name;
    BYTE opcode;
    std::uint32_t dividend;
    std::uint16_t divisor;
    int deltaEmulation;
    int deltaNative;
};
int main() {
    const Case cases[] = {
        {"divd_normal",0x8d,100,5,0,0},
        {"divd_negative_dividend",0x8d,0xff9c,5,1,1},
        {"divd_negative_divisor",0x8d,100,0xfb,1,1},
        {"divd_both_negative",0x8d,0xff9c,0xfb,2,2},
        {"divd_soft_overflow",0x8d,200,1,-1,-1},
        {"divd_hard_overflow",0x8d,1000,1,-13,-13},
        {"divd_zero",0x8d,100,0,-2,0},
        {"divq_normal",0x8e,30000,2,0,0},
        {"divq_negative_dividend",0x8e,0xffff8ad0,2,1,1},
        {"divq_negative_divisor",0x8e,30000,0xfffe,1,1},
        {"divq_both_negative",0x8e,0xffff8ad0,0xfffe,2,2},
        {"divq_soft_overflow",0x8e,40000,1,0,0},
        {"divq_hard_overflow",0x8e,100000,1,-21,-21},
        {"divq_zero",0x8e,30000,0,-10,-8},
        {"muld_normal",0x8f,3,4,0,0},
        {"muld_negative_dividend",0x8f,0xffff,4,2,2},
        {"muld_negative_multiplicand",0x8f,3,0xfffc,2,2},
        {"muld_both_negative",0x8f,0xffff,0xfffc,2,2},
    };
    unsigned fails=0;
    for(const auto& c:cases) {
        for(int native=0;native<2;++native) {
            Ram cpu;
            cpu.selectModel(true);
    setReg(cpu,"cc",0);
            setReg(cpu,"pc",0x1000);
            setReg(cpu,"s",0x4000);
            setReg(cpu,"md",BYTE(native));
            if(c.opcode==0x8e)
                setReg(cpu,"q",c.dividend);
            else
                setReg(cpu,"d",WORD(c.dividend));
            cpu.mem[0x1000]=0x11;
            cpu.mem[0x1001]=c.opcode;
            cpu.mem[0x1002]=BYTE(c.divisor>>8);
            cpu.mem[0x1003]=BYTE(c.divisor);
            // DIVD takes an 8-bit operand, not a 16-bit operand.
            if(c.opcode==0x8d)cpu.mem[0x1002]=BYTE(c.divisor);
            cpu.mem[0xfff0]=0x12;cpu.mem[0xfff1]=0x00;
            cpu.stepEngine();
            const int base=c.opcode==0x8d?25:(c.opcode==0x8e?36:28);
            const int expected=base+(native?c.deltaNative:c.deltaEmulation);
            const int actual=int(cpu.lastCycles());
            if(actual!=expected) {
                std::fprintf(stderr,"FAIL %s mode=%d expected=%d got=%d\n",
                    c.name,native,expected,actual);
                ++fails;
            }
        }
    }
    std::printf("HD6309 variable math timing: %zu cases in both modes, %u mismatches\n",
                sizeof(cases)/sizeof(cases[0]),fails);
    return fails?1:0;
}
