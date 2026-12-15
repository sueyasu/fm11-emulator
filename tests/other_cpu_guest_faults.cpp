#include "Six09Core.h"
#include "Z80Core.h"
#include <array>
#include <cstdint>
#include <stdexcept>

struct Bus final : fm11::Six09Bus {
    std::array<std::uint8_t,65536> ram{};
    bool fail=false;
    std::uint8_t read(std::uint16_t a) override {
        if(fail)throw std::runtime_error("host bus failure");
        return ram[a];
    }
    void write(std::uint16_t a,std::uint8_t v) override {ram[a]=v;}
};
int main() {
    Bus bus;
    for(auto model:{fm11::Six09Model::MC6809,fm11::Six09Model::HD6309}) {
        fm11::Six09Core cpu(bus,model);
        // All opcode pages and all second bytes, in both 6309 modes.
        for(unsigned md=0;md<(model==fm11::Six09Model::HD6309?2u:1u);++md)
            for(unsigned page:{0u,0x10u,0x11u})
                for(unsigned op=0;op<256;++op)
                    for(unsigned arg=0;arg<256;++arg) {
                        cpu.reset();
                        fm11::Six09Registers r{};
                        r.pc=0x1000;r.s=0x8000;r.u=0x9000;
                        r.x=0x4000;r.y=0x5000;r.a=0x80;r.b=0xff;
                        r.e=0xff;r.f=0xff;r.md=md;
                        cpu.setRegisters(r);
                        unsigned p=0x1000;
                        if(page)bus.ram[p++]=page;
                        bus.ram[p++]=op;bus.ram[p++]=arg;
                        for(unsigned j=0;j<8;++j)bus.ram[p+j]=0;
                        // Bounded cycle slices also cover suspended TFM.
                        for(unsigned j=0;j<2;++j) {
                            auto s=cpu.step(64);
                            if(s.wait==fm11::Six09Wait::Fault) {
                                cpu.setNmi(true);cpu.setInterruptLines(true,true);
                                if(cpu.step(64).cycles || cpu.interruptPending())return 1;
                                break;
                            }
                            if(s.boundary || s.wait!=fm11::Six09Wait::Running)break;
                        }
                    }
        cpu.reset();
        bus.fail=true;
        bool caught=false;
        try {cpu.step(64);}catch(const std::runtime_error&) {caught=true;}
        bus.fail=false;
        if(!caught)return 2;
    }
    Z80Core z;
    std::array<BYTE,65536> ram{};
    z.memory=ram.data();
    for(BYTE prefix:{BYTE{0xdd},BYTE{0xfd}}) {
        ram.fill(prefix);
        z.resetCpu();z.executeInstruction();
        if(!z.faulted() || !z.halted())return 3;
        const auto pc=z.instructionPC();
        z.requestNmi();z.requestIrq();z.executeInstruction();
        if(z.instructionPC()!=pc || z.lastCycles()!=0)return 4;
        z.resetCpu();ram.fill(0);z.executeInstruction();
        if(z.faulted() || z.halted() || z.instructionPC()!=1)return 5;
    }
    // A long but terminating prefix chain is not a fault.
    ram.fill(0xdd);ram[1024]=0;z.resetCpu();z.executeInstruction();
    if(z.faulted() || z.instructionPC()!=1025)return 6;
    return 0;
}
