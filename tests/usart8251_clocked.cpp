#include "Usart8251.h"
#include "Fm11SerialClock.h"
#include <cstdint>

int main() {
    using namespace Fm11SerialClock;
    // Independent expectations from the reference switch table. The
    // unlisted x16 rate for DIP=5 follows from the fixed oscillator.
    struct Rate {unsigned dip,baud64,baud16,clock;};
    constexpr Rate rates[]={
        {8,75,300,4800}, {9,150,600,9600},
        {0,300,1200,19200}, {1,600,2400,38400},
        {2,1200,4800,76800}, {3,2400,9600,153600},
        {4,4800,19200,307200}, {5,9600,0,614400}
    };
    for(const auto& r:rates) {
        if(lookup(r.dip).baud64!=r.baud64 ||
           lookup(r.dip).baud16!=r.baud16 ||
           asyncClockHz(r.dip)!=r.clock ||
           asyncLineBaud(r.dip,0x4d)!=r.clock ||
           asyncLineBaud(r.dip,0x4e)!=(r.baud16?r.baud16:38400) ||
           asyncLineBaud(r.dip,0x4f)!=r.baud64 ||
           asyncLineBaud(r.dip,0x4c)!=0)return 1;
    }
    for(unsigned dip=0;dip<=32;++dip) {
        if(dip<=5 || dip==8 || dip==9)continue;
        if(asyncClockHz(dip)!=0 || asyncLineBaud(dip,0x4e)!=0)return 18;
    }
    // External oscillator stays fixed across internal resets / mode changes.
    Usart8251 oscillator;
    oscillator.reset();
    oscillator.setExternalClockHz(asyncClockHz(4));
    oscillator.writeCommand(0x4e);oscillator.writeCommand(0x05);
    if(oscillator.baudRate()!=19200)return 19;
    oscillator.writeData('1');
    oscillator.receive('A');
    oscillator.advanceNanoseconds(520833);
    BYTE paced=0;
    if(oscillator.takeOutput(paced) || oscillator.rxReady())return 20;
    oscillator.advanceNanoseconds(1);
    if(!oscillator.takeOutput(paced) || paced!='1' ||
       !oscillator.rxReady() || !(oscillator.publishedIrqSources()&4) ||
       oscillator.readData()!='A')return 35;
    oscillator.writeCommand(0x40);
    oscillator.writeCommand(0x4f);oscillator.writeCommand(0x05);
    if(oscillator.baudRate()!=4800 ||
       oscillator.externalClockHz()!=307200)return 21;
    oscillator.writeData('2');
    oscillator.receive('B');
    oscillator.advanceNanoseconds(2083333);
    if(oscillator.takeOutput(paced) || oscillator.rxReady())return 22;
    oscillator.advanceNanoseconds(1);
    if(!oscillator.takeOutput(paced) || paced!='2' ||
       !oscillator.rxReady() || !(oscillator.publishedIrqSources()&4) ||
       oscillator.readData()!='B')return 23;
    oscillator.writeCommand(0x40);
    oscillator.writeCommand(0x4d);oscillator.writeCommand(0x05);
    if(oscillator.baudRate()!=307200)return 24;
    // SW2 gating is also effective after the timed shift register fills.
    Usart8251 gated;
    gated.reset();gated.requireCarrierAndDsr(true);
    gated.setBaudRate(1000);
    gated.writeCommand(0x4e);gated.writeCommand(0x05);
    gated.receive('C');
    gated.setModemInputs(true,false,true);
    gated.advanceNanoseconds(10000000);
    if(gated.rxReady() || (gated.status()&0x82))return 15;
    gated.setModemInputs(true,true,false);
    if(gated.publishedIrqSources()!=0x02 || gated.rxReady())return 16;
    gated.setModemInputs(true,true,true);
    if(gated.publishedIrqSources()!=0x06)return 34;
    if(!gated.rxReady() || gated.readData()!='C')return 17;
    Usart8251 u;
    u.reset();
    u.setBaudRate(1000);
    u.writeCommand(0x4e); // asynchronous, x16, 8N1: 10 bits per frame
    u.writeCommand(0x05); // enable Tx and Rx
    if((u.status()&0x07)!=0x05)return 2;
    u.writeData('A');
    if((u.status()&0x07)!=0x01)return 3; // ready for second byte, shift busy
    u.writeData('B');
    if(u.publishedIrqSources()!=0)return 30;
    if((u.status()&0x07)!=0x00)return 4; // holding buffer full
    u.advanceNanoseconds(9999999);
    BYTE out=0;
    if(u.takeOutput(out) || (u.status()&0x01))return 5;
    u.advanceNanoseconds(1);
    if(u.publishedIrqSources()!=0x02)return 31;
    if(!u.takeOutput(out) || out!='A' ||
       (u.status()&0x07)!=0x01)return 6; // B shifted to wire
    u.advanceNanoseconds(10000000);
    if(!u.takeOutput(out) || out!='B' || u.takeOutput(out) ||
       (u.status()&0x07)!=0x05)return 7;
    u.receive('X');
    u.advanceNanoseconds(9999999);
    if(u.publishedIrqSources()!=0x02 || u.rxReady())return 8;
    u.advanceNanoseconds(1);
    if(u.publishedIrqSources()!=0x06)return 32;
    if(!u.rxReady() || u.readData()!='X' || u.rxReady())return 9;
    if(u.publishedIrqSources()!=0x02)return 33;
    // Overrun overwrites unread character, and ER clears the sticky flag.
    u.receive('Y');u.receive('Z');
    u.advanceNanoseconds(20000000);
    if(!u.rxReady() || !(u.status()&0x10) || u.readData()!='Z')return 10;
    u.writeCommand(0x15); // ER + TxEN/RxEN
    if(u.status()&0x38)return 11;
    u.writeCommand(0x40); // internal reset preserves external baud
    if(u.phase()!=Usart8251::ControlPhase::Mode || u.baudRate()!=1000 ||
       (u.status()&0x07)!=0x04)return 12;
    // Default remains byte-complete so PTY and OS startup do not regress.
    Usart8251 immediate;
    immediate.reset();
    immediate.writeCommand(0x4e);immediate.writeCommand(0x05);
    immediate.writeData('Q');
    if(!immediate.takeOutput(out) || out!='Q')return 13;
    immediate.receive('R');
    if(!immediate.rxReady() || immediate.readData()!='R')return 14;
    u.writeCommand(0x4e);u.writeCommand(0x05);
    u.receive('a');u.receive('b',0x20);u.receive('c');
    u.advanceNanoseconds(10000000);
    if(!u.rxReady() || (u.status()&0x38) || u.readData()!='a')return 36;
    u.advanceNanoseconds(10000000);
    if(!u.rxReady() || (u.status()&0x38)!=0x20 || u.readData()!='b')return 37;
    u.writeCommand(0x15);
    u.advanceNanoseconds(10000000);
    if(!u.rxReady() || (u.status()&0x38) || u.readData()!='c')return 38;
    // Physical mode: completed RX bytes are immediately available,
    // while guest TX cannot outrun the actual line rate.
    Usart8251 physical;
    physical.setExternalClockHz(asyncClockHz(4),true);
    physical.writeCommand(0x4e);physical.writeCommand(0x27);
    physical.receive(0x13);physical.receive('E',0x20);
    if(!physical.rxReady() || physical.readData()!=0x13 ||
       (physical.status()&0x38)!=0x20 || physical.readData()!='E')return 39;
    physical.writeCommand(0x37);
    physical.writeData('A');physical.writeData('B');
    if(physical.txReady() || physical.hostOutputReady())return 40;
    physical.advanceNanoseconds(520833);
    if(physical.txReady() || physical.hostOutputReady())return 41;
    physical.advanceNanoseconds(1);
    // Guest must wait until transport accepts the completed frame.
    if(physical.txReady() || !physical.hostOutputReady() ||
       !physical.takeOutput(out) || out!='A' || !physical.txReady())return 42;
    physical.writeData('C');
    physical.advanceNanoseconds(2*520834);
    if(physical.txReady() || (physical.status()&4) ||
       !physical.takeOutput(out) || out!='B' || physical.txReady() ||
       !physical.takeOutput(out) || out!='C' ||
       !physical.txReady() || !(physical.status()&4))return 43;
    // Changing mode to x64 (4800 bps) changes pacing but not RX semantics.
    physical.writeCommand(0x40);physical.writeCommand(0x4f);physical.writeCommand(0x27);
    physical.writeData('D');physical.advanceNanoseconds(2083333);
    if(physical.hostOutputReady())return 44;
    physical.advanceNanoseconds(1);
    if(!physical.takeOutput(out) || out!='D')return 45;
    return 0;
}
