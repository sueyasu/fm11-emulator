#include "DisplaySubsystem.h"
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
    std::cout<<"PASS: one keyboard recognition response per reset; real keys preserved\n";
    return 0;
}
