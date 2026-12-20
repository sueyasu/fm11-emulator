#include "MainBoard.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "DisplayBitmap.h"
#include <memory>
#include <iostream>
int main() {
    auto bus=std::make_shared<MainBoard>();
    Main6809Board cpu(CpuType::MC6809);
    cpu.setMainBoard(bus);
    bus->reset();
    if(bus->displayControl()!=0 ||
       bus->displayPalette(2)!=2)return 1;
    cpu.writeCpu(0xfda0,0x0d);
    if(bus->displayControl()!=0x0d)return 2;
    cpu.writeCpu(0xfd9a,0x0f);
    if(bus->displayPalette(2)!=15)return 3;
    cpu.writeCpu(0xfd9a,0x12);
    if(bus->displayPalette(2)!=2)return 4;
    if(DisplayBitmap::referenceColor(0)!=0xff000000u ||
       DisplayBitmap::referenceColor(2)!=0xffc00000u ||
       DisplayBitmap::referenceColor(15)!=0xffffffffu)return 5;
    bus->reset();
    if(bus->displayControl()!=0 || bus->displayPalette(2)!=2)return 6;
    // DEMO palette animation: all eight registers, including index
    // zero (background), four-bit palette values, repeat and restore.
    // The guest's existing pixels must not change when recolored.
    auto& display=bus->displaySubsystem();
    display.writeMemory(0xafe1,7);
    display.writeMemory(0,0xa5);
    for(unsigned phase=0;phase<16;++phase) {
        for(unsigned i=0;i<8;++i)
            cpu.writeCpu(0xfd98 + i,static_cast<BYTE>(0x80|(i+phase)));
        for(unsigned i=0;i<8;++i)
            if(bus->displayPalette(i)!=((i+phase)&15))return 7;
        if(display.readPhysicalVram(0)!=0xa5 ||
           display.readPhysicalVram(0x10000)!=0xa5 ||
           display.readPhysicalVram(0x20000)!=0xa5)return 8;
    }
    Main8088Board x86(CpuType::I8088);
    x86.bus().setMainBoard(bus);
    for(unsigned i=0;i<8;++i)
        x86.bus().writeIo(0xfd98 + i,static_cast<BYTE>(7-i));
    for(unsigned i=0;i<8;++i)
        if(bus->displayPalette(i)!=7-i)return 9;
    for(unsigned i=0;i<8;++i)
        cpu.writeCpu(0xfd98 + i,static_cast<BYTE>(i));
    for(unsigned i=0;i<8;++i)
        if(bus->displayPalette(i)!=i)return 10;
    // Palette writes must not silence or retune an active voice.
    auto sound=bus->beeperDevice();
    cpu.writeCpu(0xfd39,1);cpu.writeCpu(0xfd38,0x82);
    cpu.writeCpu(0xfd3a,4);
    cpu.writeCpu(0xfd3b,0);
    cpu.writeCpu(0xfd03,0x80);
    const auto hz=sound->frequency(0);
    x86.bus().writeIo(0xfd99,15);
    if(!sound->active(0) || bus->displayPalette(1)!=15)return 11;
    if(sound->frequency(0)!=hz || sound->active(1))return 12;
    cpu.writeCpu(0xfd03,0);
    if(sound->active())return 13;
    bus->reset();
    for(unsigned i=0;i<8;++i)
        if(bus->displayPalette(i)!=i)return 14;
    std::cout<<"PASS: FD A0, FD98-9F, palette animation and beeper independence\n";
    return 0;
}
