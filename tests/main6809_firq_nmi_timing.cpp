#include "Main6809Board.h"

// Verify that a masked FIRQ does not charge cycles, a serviced FIRQ does,
// and distinct NMI edges can nest even before the first RTI.
int main()
{
    Main6809Board b(CpuType::MC6809);
    Main6809Board::BootRomImage rom{};
    rom[0xffe] = 0x10;
    b.loadBootRom(rom);
    b.reset();
    b.writeCpu(0x1000, 0x10); b.writeCpu(0x1001, 0xce);
    b.writeCpu(0x1002, 0xf0); b.writeCpu(0x1003, 0x00); // LDS #$f000
    b.writeCpu(0xfff6, 0x12); b.writeCpu(0xfff7, 0x00);
    b.writeCpu(0xfffc, 0x13); b.writeCpu(0xfffd, 0x00);
    b.writeCpu(0x1200, 0x3b); // RTI after FIRQ
    b.writeCpu(0x1300, 0x3b); // RTI after NMI
    b.setCpuClockHz(19200);
    b.writeCpu(0xfd39, 1); b.writeCpu(0xfd38, 0x40);
    b.writeCpu(0xfd3a, 0); b.writeCpu(0xfd3b, 100);
    b.cpu().executeOne(); // LDS adds 4 cycles
    auto& cpu=dynamic_cast<Cpu6x09&>(b.cpu());
    auto r=cpu.registers();
    if((r.cc&0x50)!=0x50)return 8; // reset masks both sources
    b.cpu().firq(); // still masked
    if(b.cpu().pc()!=0x1004 || b.cpu().lastExecutionCycles()!=0)return 9;
    r.cc &= ~0x40;cpu.setRegisters(r);
    b.cpu().firq();
    if (b.cpu().pc() != 0x1200 || b.cpu().lastExecutionCycles()!=10) return 1;
    b.cpu().firq(); // CC.F masks re-entry
    if (b.cpu().pc() != 0x1200) return 2;
    b.cpu().executeOne(); // short RTI, 6 cycles
    if (b.cpu().pc() != 0x1004) return 3;
    b.cpu().nmi(); // full NMI entry, 19 cycles
    if (b.cpu().pc() != 0x1300) return 4;
    const auto outerSp=cpu.registers().s;
    b.cpu().nmi(); // another falling edge must create a second frame
    if(b.cpu().pc()!=0x1300 || cpu.registers().s!=outerSp-12 ||
       b.cpu().lastExecutionCycles()!=19)return 5;
    b.cpu().executeOne(); // nested RTI
    if(b.cpu().pc()!=0x1300 || cpu.registers().s!=outerSp)return 10;
    b.cpu().executeOne(); // outer RTI
    if (b.cpu().pc() != 0x1004) return 6;
    // 4 + 10 + 6 + 2*(19+15) = 88 cycles.
    if (b.readCpu(0xfd3a) != 0 || b.readCpu(0xfd3b) != 12) return 7;
    return 0;
}
