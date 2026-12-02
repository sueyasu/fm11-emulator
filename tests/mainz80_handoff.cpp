#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "Z80Core.h"
#include <cstdio>
#include "MainZ80Board.h"
#include <memory>

int main()
{
    Machine machine;
    auto main=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto* cpu09=main.get();
    Main6809Board::BootRomImage rom{};
    rom[0xffe]=0x12;rom[0xfff]=0x34;
    main->loadBootRom(rom);
    const BYTE m6809[]={0x86,0x01,0xb7,0xfd,0x05,0x12};
    for(unsigned i=0;i<sizeof(m6809);++i)
        main->writePhysical(0x1234+i,m6809[i]);
    auto z80=std::make_unique<MainZ80Board>();
    auto* cpuZ80=z80.get();
    machine.addBoard(std::move(main));
    machine.addBoard(std::move(z80));
    // LD A,0 ; LD (FD05),A ; NOP
    const BYTE code[]={0x3e,0x00,0x32,0x05,0xfd,0x00};
    for(unsigned i=0;i<sizeof(code);++i)cpuZ80->writeMemory(i,code[i]);
    machine.enableFd05Selection(true);
    machine.reset();
    if(machine.activeBoard()!=cpu09 || machine.activeCpuType()!=CpuType::MC6809)return 1;
    machine.executeOne();
    machine.executeOne();
    if(machine.activeBoard()!=cpuZ80 || machine.activeCpuType()!=CpuType::Z80 || cpu09->cpu().pc()!=0x1239)return 2;
    machine.executeOne();
    machine.executeOne();
    if(machine.activeBoard()!=cpu09 || machine.activeCpuType()!=CpuType::MC6809 || cpuZ80->cpu().pc()!=5)return 3;
    machine.executeOne();
    if(cpu09->cpu().pc()!=0x123a || cpuZ80->cpu().pc()!=5)return 4;

    // Both CPUs must see the same physical bank-0 and banked RAM.
    cpu09->writePhysical(0x0123,0x5a);
    if(cpuZ80->readMemory(0x0123)!=0x5a)return 5;
    cpuZ80->writeMemory(0x2345,0xa5);
    if(cpu09->readPhysical(0x2345)!=0xa5)return 6;
    cpuZ80->writeMemory(0xfd2f,2);
    cpuZ80->writeMemory(0x4567,0x77);
    if(cpu09->readPhysical(0x24567)!=0x77)return 7;
    cpu09->writePhysical(0x24567,0x33);
    if(cpuZ80->readMemory(0x4567)!=0x33)return 8;
    cpuZ80->writeMemory(0xc123,0x42);
    if(cpu09->readPhysical(0xc123)!=0x42)return 9;
    if(cpuZ80->readMemory(0xfd2f)!=2)return 10;
    machine.reset();
    if(cpuZ80->bank()!=0 || machine.activeBoard()!=cpu09)return 11;

    // Reversed board insertion must also share RAM and arbitrate FD05.
    Machine reversed;
    auto opt=std::make_unique<MainZ80Board>();
    auto* optPtr=opt.get();
    reversed.addBoard(std::move(opt));
    auto primary=std::make_unique<Main6809Board>();
    auto* primaryPtr=primary.get();
    reversed.addBoard(std::move(primary));
    primaryPtr->writePhysical(0x1111,0x6b);
    if(optPtr->readMemory(0x1111)!=0x6b)return 12;
    reversed.enableFd05Selection(true);
    if(reversed.activeBoard()!=primaryPtr)return 13;
    primaryPtr->writeCpu(0xfd05,1);
    // Selection must change on the write itself: no extra enable call.
    if(reversed.activeBoard()!=optPtr)return 14;

    // A diagnostic observer must coexist with CPU selection notification.
    BYTE observed=0;
    reversed.setFd05WriteObserver([&](BYTE value){observed=value;});
    optPtr->writeMemory(0xfd05,0);
    if(reversed.activeBoard()!=primaryPtr || observed!=0)return 15;
    optPtr->writeMemory(0xfd05,1);
    if(reversed.activeBoard()!=optPtr || observed!=1)return 16;

    // Manual CPU selection disables FD05 arbitration until re-enabled.
    reversed.setActiveBoard(1);
    if(reversed.activeBoard()!=primaryPtr)return 17;
    primaryPtr->writeCpu(0xfd05,1);
    if(reversed.activeBoard()!=primaryPtr)return 18;
    reversed.enableFd05Selection(true);
    if(reversed.activeBoard()!=optPtr)return 19;

    reversed.reset();
    if(reversed.activeBoard()!=primaryPtr)return 20;
    // A suspended Z80 must not have fetched its next opcode. Modify it
    // through the primary CPU's physical RAM before giving the bus back.
    Machine resumed;
    auto primary09=std::make_unique<Main6809Board>();
    auto* p09=primary09.get();
    auto optional=std::make_unique<MainZ80Board>();
    auto* z=optional.get();
    resumed.addBoard(std::move(primary09));
    resumed.addBoard(std::move(optional));
    resumed.enableFd05Selection(true);
    const BYTE suspend[]={0x3e,0x00,0x32,0x05,0xfd,0x00,0x00};
    for(unsigned i=0;i<sizeof(suspend);++i)z->writeMemory(WORD(i),suspend[i]);
    unsigned premature=0;
    z->setMemoryAccessObserver([&](WORD addr,bool write,BYTE){
        if(!write && addr==5)++premature;
    });
    p09->writeCpu(0xfd05,1);
    if(resumed.activeBoard()!=z)return 21;
    resumed.executeOne();
    resumed.executeOne();
    if(resumed.activeBoard()!=p09 || z->cpu().pc()!=5 || premature!=0)return 22;
    p09->writePhysical(5,0x3e); // LD A,5A replaces the old NOP
    p09->writePhysical(6,0x5a);
    p09->writeCpu(0xfd05,1);
    resumed.executeOne();
    const auto& zstate=dynamic_cast<const Z80Core&>(z->cpu()).state();
    if(zstate.a!=0x5a || z->cpu().pc()!=7 || premature!=1)return 23;

    // The 8088 and V20 master share the same physical addressing scheme:
    // fixed low/high regions in bank 1, middle window controlled by FD2F.
    for(auto type:{CpuType::I8088,CpuType::NECV20}) {
        Machine m;
        auto primary86=std::make_unique<Main8088Board>(type);
        auto* p86=primary86.get();
        auto card=std::make_unique<MainZ80Board>();
        auto* z86=card.get();
        m.addBoard(std::move(primary86));
        m.addBoard(std::move(card));
        m.enableFd05Selection(true);
        auto shared=p86->bus().physicalMemory();
        if(shared!=z86->physicalMemory() || m.activeBoard()!=p86)return 24;
        (*shared)[0x00123]=0x11;
        (*shared)[0x10123]=0x22;
        (*shared)[0x04567]=0x33;
        (*shared)[0x24567]=0x44;
        (*shared)[0x1c123]=0x55;
        if(z86->readMemory(0x0123)!=0x22 ||
           z86->readMemory(0x4567)!=0x33 ||
           z86->readMemory(0xc123)!=0x55)return 25;
        z86->writeMemory(0xfd2f,2);
        if(z86->readMemory(0x4567)!=0x44)return 26;
        z86->writeMemory(0xc123,0x66);
        z86->writeMemory(0x4567,0x77);
        if((*shared)[0x1c123]!=0x66 || (*shared)[0x24567]!=0x77)return 27;
        // Execute code fetched from the fixed bank through the actual card.
        (*shared)[0x10000]=0x3e; (*shared)[0x10001]=0x00;
        (*shared)[0x10002]=0x32; (*shared)[0x10003]=0x05;
        (*shared)[0x10004]=0xfd;
        z86->writeMemory(0xfd05,1);
        if(m.activeBoard()!=z86)return 28;
        m.executeOne(); m.executeOne();
        if(m.activeBoard()!=p86 || z86->cpu().pc()!=5)return 29;
        m.reset();
        if(z86->bank()!=0 || z86->readMemory(0x0123)!=0x22)return 30;
    }
    std::puts("Z80 handoff, deferred fetch and 8088/V20 mapping: PASS");
    return 0;
}
