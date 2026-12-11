#include "Main8088Bus.h"
#include "MainBoard.h"
#include <memory>

int main()
{
    Main8088Bus bus;
    bus.reset();
    bus.requestIrq(3);
    if(!bus.interruptPending() || bus.acknowledgeInterrupt()!=11)return 1;
    // Same and lower priorities must wait while IRQ3 is in service.
    bus.requestIrq(3);
    bus.requestIrq(5);
    if(bus.interruptPending())return 2;
    // IRQ1 may preempt IRQ3.
    bus.requestIrq(1);
    if(!bus.interruptPending() || bus.acknowledgeInterrupt()!=9)return 3;
    // IRQ2 is blocked by IRQ1 until an EOI.
    bus.requestIrq(2);
    if(bus.interruptPending())return 4;
    bus.writeIo(0x00,0x61); // Specific EOI for IRQ1
    if(!bus.interruptPending() || bus.acknowledgeInterrupt()!=10)return 5;
    bus.writeIo(0x00,0x62); // Specific EOI for IRQ2
    if(bus.interruptPending())return 6; // IRQ3 still in service
    bus.writeIo(0x00,0x63); // Specific EOI for IRQ3
    if(!bus.interruptPending() || bus.acknowledgeInterrupt()!=11)return 7;
    bus.writeIo(0x00,0x63);
    if(!bus.interruptPending() || bus.acknowledgeInterrupt()!=13)return 8;
    bus.writeIo(0x00,0x65);
    if(bus.interruptPending())return 9;
    // Exercise actual shared-board event latches, not synthetic PIC requests.
    auto board=std::make_shared<MainBoard>();
    Main8088Bus eventBus;
    eventBus.setMainBoard(board);
    eventBus.reset();
    board->resetEvents();
    board->signalAttention();
    eventBus.refreshSystemIrq();
    if(!eventBus.interruptPending() || eventBus.acknowledgeInterrupt()!=11)return 10;
    if(eventBus.readIo(0xfd04)!=1)return 11;
    eventBus.refreshSystemIrq();
    eventBus.writeIo(0,0x63);
    if(eventBus.interruptPending())return 12;
    board->signalAttention();
    eventBus.refreshSystemIrq();
    if(!eventBus.interruptPending() || eventBus.acknowledgeInterrupt()!=11)return 13;
    if(eventBus.readIo(0xfd04)!=1)return 14;
    eventBus.refreshSystemIrq();
    eventBus.writeIo(0,0x63);
    board->signalBreak();
    eventBus.refreshSystemIrq();
    if(!eventBus.interruptPending() || eventBus.acknowledgeInterrupt()!=9)return 15;
    if(eventBus.readIo(0xfd04)!=2)return 16;
    eventBus.refreshSystemIrq();
    eventBus.writeIo(0,0x61);
    if(eventBus.interruptPending())return 17;
    auto& sub=board->displaySubsystem();
    sub.writeMemory(0xaff0,8);
    sub.writeMemory(0xaff1,0);
    sub.writeMemory(0xaff2,0x41);
    if(eventBus.readIo(0xfd20)!=8 || eventBus.readIo(0xfd21)!=0 ||
       eventBus.readIo(0xfd22)!=0x41)return 18;
    eventBus.writeIo(0xfd22,0xff);
    if(eventBus.readIo(0xfd22)!=0x41)return 19;
    sub.readMemory(0xafe7);
    eventBus.refreshSystemIrq();
    if(!eventBus.interruptPending() || eventBus.acknowledgeInterrupt()!=11)return 20;
    if(eventBus.readIo(0xfd04)!=1)return 21;
    // AFF3 retries between FD04 read and ACK reassert the hardware
    // ATTENTION latch, but must not queue another IRQ3 in the 8088 PIC.
    eventBus.refreshSystemIrq();
    for(unsigned i=0;i<4;++i) {
        if(sub.readMemory(0xaff3)!=0 || board->eventStatus()!=1)return 36;
        eventBus.refreshSystemIrq();
        if(eventBus.readIo(0x00)&0x08)return 41; // PIC IRR, even during ISR
    }
    if(eventBus.readIo(0xfd22)!=0x41)return 37;
    eventBus.writeIo(0xfd04,0);
    eventBus.writeIo(0,0x63);
    if(eventBus.interruptPending())return 38;
    if(sub.readMemory(0xaff3)!=0x80 || board->eventStatus()!=0)return 22;
    // A genuinely new event may arrive before EOI and must not be lost.
    sub.writeMemory(0xaff2,0x42);
    sub.readMemory(0xafe7);
    eventBus.refreshSystemIrq();
    if(!eventBus.interruptPending() || eventBus.acknowledgeInterrupt()!=11 ||
       eventBus.readIo(0xfd04)!=1 || eventBus.readIo(0xfd22)!=0x42)return 39;
    eventBus.writeIo(0xfd04,0);
    eventBus.writeIo(0,0x63);
    if(sub.readMemory(0xaff3)!=0x80)return 40;
    if(sub.readMemory(0xaff3)!=0 || board->eventStatus()!=1)return 23;
    // Pure receive IRQ, as used by Japanese CP/M-86 startup (FD02=54h).
    board->reset();
    eventBus.reset();
    eventBus.writeIo(0xfd07,0x4e);
    eventBus.writeIo(0xfd07,0x27); // transmitter and receiver enabled
    if(!(eventBus.readIo(0xfd07)&1) || eventBus.interruptPending())return 24;
    eventBus.writeIo(0xfd02,0x54);
    if((eventBus.readIo(0xfd03)&0x80) || eventBus.interruptPending())return 25;
    board->usartDevice()->receive('R');
    eventBus.refreshSystemIrq();
    if(!(eventBus.readIo(0xfd03)&0x80) || !eventBus.interruptPending() ||
       eventBus.acknowledgeInterrupt()!=12)return 26;
    if(eventBus.readIo(0xfd06)!='R' || (eventBus.readIo(0xfd03)&0x80))return 27;
    eventBus.writeIo(0,0x64);
    if(eventBus.interruptPending())return 28; // TxRDY is still masked
    eventBus.writeIo(0xfd02,0x02);
    if(!(eventBus.readIo(0xfd03)&0x80) || !eventBus.interruptPending() ||
       eventBus.acknowledgeInterrupt()!=12)return 29;
    eventBus.writeIo(0xfd02,0);
    eventBus.writeIo(0,0x64);
    if((eventBus.readIo(0xfd03)&0x80) || eventBus.interruptPending())return 30;
    board->usartDevice()->receive('S');
    eventBus.refreshSystemIrq();
    if(eventBus.interruptPending())return 31;
    eventBus.writeIo(0xfd02,0x02); // only TX, not RX
    if(!eventBus.interruptPending() || eventBus.acknowledgeInterrupt()!=12)return 32;
    eventBus.writeIo(0xfd07,0x04); // disable TX while RX remains ready
    eventBus.writeIo(0,0x64);
    if((eventBus.readIo(0xfd03)&0x80) || eventBus.interruptPending())return 33;
    eventBus.writeIo(0xfd02,0x04);
    if(!eventBus.interruptPending() || eventBus.acknowledgeInterrupt()!=12 ||
       eventBus.readIo(0xfd06)!='S')return 34;
    eventBus.writeIo(0,0x64);
    if(eventBus.interruptPending())return 35;
    return 0;
}
