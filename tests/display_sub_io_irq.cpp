#include "DisplaySubsystem.h"
#include "MainBoard.h"
#include <iostream>

int main() {
    DisplaySubsystem d;
    d.reset();
    // Reference SubCpu::GetMemByte / SetMemByte maps sub RAM in A000-AFFF
    // except the explicit AFE* / AFF* device registers.
    if(d.readMemory(0xa100)!=0 || d.readMemory(0xaff1)!=0)return 1;
    d.writeMemory(0xa100,0x3c);
    d.writeMemory(0xaff1,0x59);
    // AFF1 writes the main-side event latch, not local sub RAM.
    if(d.readMemory(0xa100)!=0x3c || d.readMemory(0xaff1)!=0 ||
       d.subEvent(1)!=0x59)return 2;
    d.requestSubIrq();
    if(!d.subIrqPending())return 3;
    if(d.readMemory(0xafe5)!=0 || d.subIrqPending())return 4;
    d.requestSubIrq();
    d.reset();
    if(d.subIrqPending() || d.readMemory(0xa100)!=0 ||
       d.readMemory(0xaff1)!=0 || d.subEvent(1)!=0 ||
       !d.nmiMask())return 5;
    // Main-side FD05 bit 6 is the original CANCEL interrupt source.
    // Either lowering CANCEL at FD05 or reading AFE5 releases IRQ.
    MainBoard board;
    board.reset();
    if(board.displaySubsystem().subIrqPending())return 6;
    board.writeIo(0xfd05,0x40);
    if(!board.displaySubsystem().subIrqPending())return 7;
    board.writeIo(0xfd05,0x00);
    if(board.displaySubsystem().subIrqPending())return 8;
    board.writeIo(0xfd05,0x40);
    if(!board.displaySubsystem().subIrqPending() ||
       board.displaySubsystem().readMemory(0xafe5)!=0 ||
       board.displaySubsystem().subIrqPending())return 9;
    board.writeIo(0xfd05,0x00);
    if(board.displaySubsystem().subIrqPending())return 10;
    board.writeIo(0xfd05,0xc0);
    if(!board.displaySubsystem().subIrqPending() ||
       !board.displaySubsystem().haltRequested())return 11;
    board.writeIo(0xfd05,0x80);
    if(board.displaySubsystem().subIrqPending() ||
       !board.displaySubsystem().haltRequested())return 16;
    board.writeIo(0xfd05,0x40);
    if(!board.displaySubsystem().subIrqPending() ||
       board.displaySubsystem().haltRequested())return 17;
    board.reset();
    if(board.displaySubsystem().subIrqPending())return 12;
    // The main keyboard destination has no sub FIRQ; the common
    // IRQ1 signal is available to the 8088 card as well.
    board.writeIo(0xfd02,0x80);
    auto& display=board.displaySubsystem();
    display.enqueueKeyCode(0x0058);
    display.processKeyCode();
    BYTE value=0;
    if(!(board.irqLines()&2) || display.subFirqPending() ||
       !(board.mainIrqStatus()&0x40))return 13;
    if(!board.readIo(0xfd00,value) || value!=0 || !(board.irqLines()&2))return 14;
    if(!board.readIo(0xfd01,value) || value!=0x58 || (board.irqLines()&2))return 15;
    // AFE7 starts an event, FD04 claims it, AFF3 retries without ACK.
    board.reset();
    unsigned wakes=0;
    board.setMainWakeObserver([&]{++wakes;});
    (void)display.readMemory(0xafe7);
    if(board.eventStatus()!=1 || wakes!=1 ||
       !board.readIo(0xfd04,value) || value!=1 ||
       board.eventStatus()!=0)return 18;
    if(display.readMemory(0xaff3)!=0 || board.eventStatus()!=1 ||
       wakes!=2 || !(board.irqLines()&8) || (board.picIrqLines()&8))return 19;
    if(display.readMemory(0xaff3)!=0 || wakes!=2)return 20;
    // ACK clears only ATTENTION; BREAK remains independently readable.
    board.signalBreak();
    board.writeIo(0xfd04,0);
    if(board.eventStatus()!=2 || display.readMemory(0xaff3)!=0x80 ||
       board.eventStatus()!=2)return 21;
    if(display.readMemory(0xaff3)!=0 || board.eventStatus()!=3 ||
       !(board.picIrqLines()&8))return 22;
    if(!board.readIo(0xfd04,value) || value!=3 || board.eventStatus()!=0)return 23;
    // Explicit AFE7 starts a fresh notification, even before an ACK.
    (void)display.readMemory(0xafe7);
    if(board.eventStatus()!=1 || !(board.picIrqLines()&8))return 24;
    board.setMainWakeObserver({});
    std::cout<<"PASS: sub RAM, AFE5 acknowledgment, FD05 CANCEL IRQ, keyboard routing\\n";
    return 0;
}
