#include "X86Core.h"
#include <array>
#include <algorithm>
#include <initializer_list>
#include <cstdint>
#include <iostream>
#include <vector>

class TestBus final : public X86Bus {
public:
    std::vector<BYTE> ram=std::vector<BYTE>(1u<<20);
    bool pending=false;
    BYTE readMemory(std::uint32_t a) const override {return ram.at(a);}
    void writeMemory(std::uint32_t a,BYTE v) override {ram.at(a)=v;}
    BYTE readIo(WORD) const override {return 0xff;}
    void writeIo(WORD,BYTE) override {}
    void requestIrq(unsigned) override {pending=true;}
    bool interruptPending() const override {return pending;}
    BYTE acknowledgeInterrupt() override {pending=false;return 0x20;}
};
int main() {
    TestBus bus;
    for(auto type:{CpuType::I8088,CpuType::NECV20}) {
        X86Core cpu(bus,type);
        auto setup=[&] {
            bus.pending=false;
            cpu.setConformanceState({}, {0,0x1000,0x8000,0},0,0x202);
        };
        auto expectFault=[&](std::initializer_list<BYTE> bytes) {
            setup();
            std::copy(bytes.begin(),bytes.end(),bus.ram.begin()+0x10000);
            cpu.executeOne();
            if(!cpu.faultReason() || !cpu.halted() || !cpu.waitingForInterrupt())return false;
            auto pc=cpu.pc();
            cpu.irq();cpu.executeOne();cpu.nmi();cpu.executeOne();
            if(cpu.pc()!=pc || !cpu.faultReason())return false;
            cpu.reset();
            return !cpu.faultReason() && !cpu.halted();
        };
        if(!expectFault({0x8d,0xc0}) || !expectFault({0xfe,0xd0}) ||
           !expectFault({0xf3,0x90}) ||
           !expectFault({0x26,0x26,0x26,0x26,0x26,0x26,0x26,0x26,
                         0x26,0x26,0x26,0x26,0x26,0x26,0x26}))return 1;
        if(type==CpuType::NECV20 && !expectFault({0x0f,0x31,0x00}))return 2;
        // Recursive INT: vector and code are outside the wrapping stack.
        setup();
        bus.ram[0x80]=0;bus.ram[0x81]=0;
        bus.ram[0x82]=0;bus.ram[0x83]=0x10;
        bus.ram[0x10000]=0xcd;bus.ram[0x10001]=0x20;
        for(unsigned i=0;i<100000;++i)cpu.executeOne();
        if(type==CpuType::NECV20) {
            if(!cpu.faultReason() || !cpu.halted())return 3;
        } else if(cpu.faultReason() || cpu.pc()!=0x10000)return 4;
        // Reset after fault and execute a normal instruction.
        setup();bus.ram[0x10000]=0xb0;bus.ram[0x10001]=0x42;
        cpu.executeOne();
        if(cpu.faultReason() || (cpu.reg(0)&255)!=0x42)return 5;
        // Exhaustively exercise primary opcodes and ModR/M bytes with
        // deterministic operands; no decoder error may escape as an exception.
        for(unsigned op=0;op<256;++op)
            for(unsigned mod=0;mod<256;++mod) {
                setup();
                std::fill_n(bus.ram.begin()+0x10000,16,BYTE{0});
                bus.ram[0x10000]=BYTE(op);bus.ram[0x10001]=BYTE(mod);
                cpu.executeOne();
            }
    }
    return 0;
}
