#include "Usart8251.h"
#include "Fm11SerialClock.h"
#include <cstdint>

int main() {
    using namespace Fm11SerialClock;
    if(lookup(0).asyncBaud!=300 || lookup(4).asyncBaud!=4800 ||
       lookup(5).asyncBaud!=9600 || lookup(4).fastBaud!=19200 ||
       lookup(8).asyncBaud!=75 || lookup(9).asyncBaud!=150 ||
       lookup(6).divider!=0 || lookup(31).asyncBaud!=0 ||
       lookup(32).divider!=0 || lookup(26).divider!=4096)return 1;
    if(asyncClockHz(4)!=76800 || asyncLineBaud(4,0x4d)!=76800 ||
       asyncLineBaud(4,0x4e)!=4800 || asyncLineBaud(4,0x4f)!=1200 ||
       asyncLineBaud(4,0x4c)!=0 || asyncClockHz(6)!=0)return 18;
    // External oscillator stays fixed across internal resets / mode changes.
    Usart8251 oscillator;
    oscillator.reset();
    oscillator.setExternalClockHz(asyncClockHz(4));
    oscillator.writeCommand(0x4e);oscillator.writeCommand(0x05);
    if(oscillator.baudRate()!=4800)return 19;
    oscillator.writeData('1');
    oscillator.advanceNanoseconds(2083334);
    BYTE paced=0;
    if(!oscillator.takeOutput(paced) || paced!='1')return 20;
    oscillator.writeCommand(0x40);
    oscillator.writeCommand(0x4f);oscillator.writeCommand(0x05);
    if(oscillator.baudRate()!=1200 ||
       oscillator.externalClockHz()!=76800)return 21;
    oscillator.writeData('2');
    oscillator.advanceNanoseconds(8333332);
    if(oscillator.takeOutput(paced))return 22;
    oscillator.advanceNanoseconds(2);
    if(!oscillator.takeOutput(paced) || paced!='2')return 23;
    oscillator.writeCommand(0x40);
    oscillator.writeCommand(0x4d);oscillator.writeCommand(0x05);
    if(oscillator.baudRate()!=76800)return 24;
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
    return 0;
}
