#include "DisplaySubsystem.h"
#include "MainBoard.h"
#include <iostream>
int main() {
    DisplaySubsystem d;
    for(BYTE initial:{BYTE{0},BYTE{1},BYTE{0x85}}) {
        d.reset();
        if(!d.nmiMask())return 1;
        // Host input may already be queued before ROM initialization.
        d.enqueueKeyCode(0x0042);
        d.writeMemory(0xafe0,initial);
        if(d.nmiMask() || d.busyStatus()!=((initial&1)?0:0x80))return 2;
        d.processKeyCode();
        if(!d.subFirqPending() || d.readMemory(0xafec)!=0 ||
           d.readMemory(0xafed)!=0x50 || d.readMemory(0xafe4)!=1)return 3;
        d.processKeyCode();
        if(!d.subFirqPending() || d.readMemory(0xafed)!=0x42 ||
           d.readMemory(0xafe4)!=1)return 4;
        d.writeMemory(0xafe0,1);
        for(unsigned i=0;i<100;++i) {
            d.processKeyCode();
            if(d.subFirqPending() || d.readMemory(0xafec)!=0 ||
               d.readMemory(0xafed)!=0 || d.readMemory(0xafe4)!=0)return 5;
        }
        // A real P is still an ordinary key after recognition.
        d.enqueueKeyCode(0x0050);
        d.enqueueKeyCode(0x0041);
        d.processKeyCode();
        if(!d.subFirqPending() || d.readMemory(0xafec)!=0 ||
           d.readMemory(0xafed)!=0x50 || d.readMemory(0xafe4)!=1)return 6;
        d.processKeyCode();
        if(d.readMemory(0xafed)!=0x41 || d.readMemory(0xafe4)!=1)return 7;
    }
    d.reset();
    d.writeMemory(0xafe0,1);
    d.reset(); // discard an undelivered recognition on reset
    d.processKeyCode();
    if(!d.nmiMask() || d.subFirqPending() ||
       d.readMemory(0xafec)!=0 || d.readMemory(0xafed)!=0)return 8;
    // Direct input must be independent of sub-CPU instruction execution.
    MainBoard board;
    board.reset();
    auto& sub=board.displaySubsystem();
    auto& cpu=board.displayCpu();
    BYTE value=0;
    board.writeIo(0xfd02,0x80);
    sub.writeMemory(0xafe0,1);
    board.writeIo(0xfd05,0x80);
    board.advanceDisplayNmiTime(20000000);
    if(cpu.executeOne() || !board.keyboardIrqPending() ||
       !board.readIo(0xfd01,value) || value!=0x50 ||
       board.keyboardIrqPending())return 9;

    sub.enqueueKeyCode(0x0141);
    board.advanceDisplayNmiTime(20000000);
    if(cpu.executeOne() || !board.keyboardIrqPending() ||
       !(board.mainIrqStatus()&0x40) || !(board.irqLines()&0x02) ||
       sub.subFirqPending())return 10;
    if(!board.readIo(0xfd00,value) || value!=1 ||
       !board.keyboardIrqPending())return 11;

    // BREAK can be reported while the first key is still unread.
    sub.enqueueKeyCode(0x0201);
    board.advanceDisplayNmiTime(20000000);
    if(cpu.executeOne() || !(board.eventStatus()&2))return 12;
    if(!board.readIo(0xfd01,value) || value!=0x41 ||
       !board.keyboardIrqPending())return 13;
    if(!board.readIo(0xfd00,value) || value!=2 ||
       !board.readIo(0xfd01,value) || value!=1 ||
       board.keyboardIrqPending())return 14;

    // A later periodic scan still works while the NMI remains latched.
    sub.enqueueKeyCode(0x0042);
    board.advanceDisplayNmiTime(20000000);
    if(cpu.executeOne() || !board.readIo(0xfd01,value) ||
       value!=0x42 || board.keyboardIrqPending())return 15;

    board.writeIo(0xfd02,0);
    sub.enqueueKeyCode(0x0043);
    board.advanceDisplayNmiTime(20000000);
    if(cpu.executeOne() || board.keyboardIrqPending() ||
       !sub.subFirqPending() || sub.readMemory(0xafed)!=0x43)return 16;
    std::cout<<"PASS: one keyboard recognition response per reset; real keys preserved\n";
    return 0;
}
