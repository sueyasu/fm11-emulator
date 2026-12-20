#include "Main6809Board.h"

static void load(Ptm6840& p,unsigned channel,WORD n) {
    p.write(0x3a+2*channel,n>>8);
    p.write(0x3b+2*channel,n&255);
}
static WORD read(Ptm6840& p,unsigned channel) {
    const WORD hi=p.read(0x3a+2*channel);
    return (hi<<8)|p.read(0x3b+2*channel);
}
int main() {
    Ptm6840 p;
    load(p,0,3);
    p.advance(100);
    if(!p.heldReset() || read(p,0)!=3 || p.status)return 1;
    p.write(0x39,1);p.write(0x38,0x40);
    p.advance(3);
    if(read(p,0)!=0 || p.irqRequest())return 2;
    p.advance(1);
    if(!p.irqRequest() || read(p,0)!=3)return 3; // MSB alone not ACK
    if(p.read(0x39)!=0x81 || !p.irqRequest())return 4;
    p.read(0x3b);
    if(!p.irqRequest())return 5;
    read(p,0);
    if(p.irqRequest() || p.status)return 6;
    p.advance(4);p.read(0x39);p.advance(4);read(p,0);
    if(!p.irqRequest())return 7; // newer expiry not acknowledged
    p.read(0x39);read(p,0);
    if(p.irqRequest())return 8;
    // A different channel's expiry does not invalidate T1's ACK.
    load(p,1,1);p.advance(4);p.read(0x39);p.advance(2);read(p,0);
    if(p.irqRequest() || (p.status&2)==0)return 9;
    // Common write/read buffer, independent channels.
    p.write(0x3a,0x12);p.write(0x3d,0x34);
    if(read(p,1)!=0x1234)return 10;
    p.read(0x3c);
    if(p.read(0x3b)!=0x34)return 11;
    p.reset();
    p.write(0x39,1);p.write(0x38,0x44);load(p,0,0x0102);
    p.advance(2);
    if(read(p,0)!=0x0100)return 12;
    p.advance(1);
    if(read(p,0)!=0x0002)return 13;
    p.advance(3);
    if(!p.irqRequest() || read(p,0)!=0x0102)return 14;
    p.reset();p.write(0x39,1);p.write(0x38,0x40);load(p,0,3);
    p.write(0x38,0x50);p.advance(1);load(p,0,7);
    if(read(p,0)!=2)return 15;
    p.advance(3);
    if(!p.irqRequest() || read(p,0)!=7)return 16;
    p.reset();p.write(0x39,1);p.write(0x38,0x60);load(p,0,0);
    p.advance(1);p.read(0x39);read(p,0);p.advance(1);
    if(!p.irqRequest())return 17; // one-shot output, recurring IRQ
    // Fujitsu OS-9 programming: timer 3, 192 clocks = 100 Hz.
    p.reset();p.write(0x39,0);p.write(0x38,0x40);
    p.write(0x39,1);p.write(0x38,0x80);
    load(p,0,9);load(p,1,0);load(p,2,191);
    if(p.nextIrqEventNanoseconds()!=10000000)return 18;
    p.advanceElapsed(9999999,1000000000);
    if(p.irqRequest())return 19;
    p.advanceElapsed(1,1000000000);
    if(!p.irqRequest() || (p.read(0x39)&0x84)!=0x84)return 20;
    read(p,2);
    if(p.irqRequest())return 21;
    p.write(0x39,0);p.write(0x38,0x41);load(p,2,2);
    if(p.nextIrqEventNanoseconds()!=1250000)return 22;
    p.reset();p.write(0x39,1);p.write(0x38,0x40);load(p,0,6);
    p.advance(3);p.advance(7000000);
    if(read(p,0)!=3)return 23;
    Main6809Board b;
    b.writeCpu(0xfd02,0x10);
    b.writeCpu(0xfd39,1);b.writeCpu(0xfd38,0x40);
    b.writeCpu(0xfd3a,0);b.writeCpu(0xfd3b,3);
    b.advancePtm(4);
    if(!b.irqPending() || b.ptmIrqAssertCount()!=1)return 24;
    for(int i=0;i<100;++i)b.syncPtmIrq();
    if(!b.irqPending() || b.ptmIrqAssertCount()!=1)return 25;
    if(b.readCpu(0xfd39)!=0x81 || !b.irqPending())return 26;
    b.readCpu(0xfd3a);
    for(int i=0;i<100;++i)b.syncPtmIrq();
    if(b.irqPending())return 27;
    b.advancePtm(4);
    if(!b.irqPending() || b.ptmIrqAssertCount()!=2)return 28;
    b.reset();
    return b.irqPending()?29:0;
}
