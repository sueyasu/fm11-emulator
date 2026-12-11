#include "MainBoard.h"
#include "MainZ80Board.h"

int main() {
    // Z80 shared RAM writes must notify the same wake observer as 6809/8088,
    // even when the byte value has not changed.
    auto sys=std::make_shared<MainBoard>();
    MainZ80Board z80;
    z80.setMainBoard(sys);
    unsigned wakes=0;
    sys->setDisplayWakeObserver([&]{++wakes;});
    z80.writeMemory(0xfc82,0x55);
    z80.writeMemory(0xfc82,0x55);
    if(wakes!=2 || sys->readDisplayShared(2)!=0x55)return 11;
    sys->setDisplayWakeObserver({});
    return 0;
}
