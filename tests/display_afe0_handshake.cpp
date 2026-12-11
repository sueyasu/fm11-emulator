#include "MainBoard.h"
#include <iostream>

int main() {
    MainBoard board;
    auto& sub=board.displaySubsystem();
    board.reset();
    // Original SubCpu.cpp: BUSY after reset; AFE0 bit 0 reads clear.
    if(sub.busyStatus()!=0x80 || (sub.readMemory(0xafe0)&1u) ||
       board.subCpuStatus()!=0x80)return 1;
    sub.writeMemory(0xafe0,0x85); // READY, other bits preserved
    if(sub.busyStatus()!=0 || sub.readMemory(0xafe0)!=0x85 ||
       board.subCpuStatus()!=0)return 2;
    sub.writeMemory(0xafe0,0x84); // BUSY
    if(sub.busyStatus()!=0x80 || sub.readMemory(0xafe0)!=0x84 ||
       board.subCpuStatus()!=0x80)return 3;
    sub.writeMemory(0xaff0,0x42); // SUB EVENT, not READY
    BYTE event=0;
    if(!board.readIo(0xfd20,event) || event!=0x42 ||
       sub.readMemory(0xaff0)!=0 || sub.busyStatus()!=0x80 ||
       sub.readMemory(0xafe0)!=0x84 || board.subCpuStatus()!=0x80)return 4;
    sub.writeMemory(0xafe0,0x01);
    if(sub.busyStatus()!=0 || sub.readMemory(0xafe0)!=1 ||
       board.subCpuStatus()!=0)return 5;
    board.reset();
    if(sub.busyStatus()!=0x80 || (sub.readMemory(0xafe0)&1u) ||
       board.subCpuStatus()!=0x80)return 6;
    // Exercise the stock-family READY wait using a synthetic program,
    // not proprietary ROM bytes. IRQ/FIRQ are masked at reset.
    for(bool stock:{false,true}) {
        DisplaySubsystem::RomImage rom{};
        const BYTE program[]={0x86,1,0xb7,0xaf,0xe0, // READY write
                              0x12,                    // NOP
                              0xb6,0xaf,0xe0,          // READY read
                              0x12,0x20,0xfe};
        for(unsigned i=0;i<sizeof(program);++i)rom[i]=program[i];
        if(stock) {
            const char sig[]="SUB40302841219";
            for(unsigned i=0;i<sizeof(sig)-1;++i)rom[0x4fe0+i]=BYTE(sig[i]);
        }
        rom[0x4ffe]=0xb0;rom[0x4fff]=0;
        sub.loadRom(rom);
        board.reset();
        auto& cpu=board.displayCpu();
        cpu.executeOne();cpu.executeOne();
        if(cpu.pc()!=0xb005 || board.subCpuStatus()!=0)return 7;
        if(stock) {
            if(cpu.executeOne() || cpu.pc()!=0xb005)return 8;
            // Raw masked IRQ releases READY wait, but not external HALT.
            board.writeIo(0xfd05,0xc0);
            if(cpu.executeOne() || cpu.pc()!=0xb005)return 9;
            board.writeIo(0xfd05,0x40);
            if(!cpu.executeOne() || cpu.pc()!=0xb006)return 10;
            board.writeIo(0xfd05,0);
            // HALT set FD05 BUSY. Publish READY again without HALT.
            cpu.write(0xafe0,1);
            sub.requestSubIrq();
            if(!cpu.executeOne() || cpu.pc()!=0xb009)return 11;
            sub.setSubIrq(false);
            if(cpu.executeOne() || cpu.pc()!=0xb009)return 12;
            sub.signalSubFirq(1);
            if(!cpu.executeOne() || cpu.pc()!=0xb00a)return 13;
        } else {
            if(!cpu.executeOne() || cpu.pc()!=0xb006)return 14;
            if(!cpu.executeOne() || cpu.pc()!=0xb009)return 15;
            if(!cpu.executeOne() || cpu.pc()!=0xb00a)return 16;
        }
    }
    std::cout<<"PASS: sub AFE0 BUSY/READY -> main FD05 status; separate AFF0 SUB EVENT\n";
    return 0;
}
