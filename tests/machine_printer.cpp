#include "Machine.h"
#include "MachineConfig.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "MainZ80Board.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <unistd.h>

namespace {
struct TempDir {
    std::string path;
    TempDir(){char name[]="/tmp/fm11-printer-XXXXXX";auto* p=mkdtemp(name);if(!p)throw std::runtime_error("mkdtemp");path=p;}
    ~TempDir(){std::error_code ec;std::filesystem::remove_all(path,ec);}
};
void check(bool result,const char* what){if(!result)throw std::runtime_error(what);}
std::string bytes(const std::string& path){
    std::ifstream f(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};
}
void guest6809(const std::string& path,CpuType type) {
    auto m=std::make_unique<Machine>();
    auto cpu=std::make_unique<Main6809Board>(type);
    Main6809Board::BootRomImage boot{};
    // Enable IRQ, latch 'A', raise and lower STROBE, read FD03 to RAM.
    const BYTE program[]={0x86,1,0xb7,0xfd,2,0x86,'A',0xb7,0xfd,1,
        0x86,0x40,0xb7,0xfd,0,0x4f,0xb7,0xfd,0,0xb6,0xfd,3,
        0xb7,6,0,0x20,0xfe};
    std::copy(std::begin(program),std::end(program),boot.begin());
    boot[0xffe]=0x50;boot[0xfff]=0;
    cpu->loadBootRom(boot);auto& card=*cpu;
    m->addBoard(std::move(cpu));m->reset();
    m->systemBoard().attachPrinter(path);
    for(unsigned i=0;i<15;++i)m->executeOne();
    check(bytes(path)=="A" && (card.peekCpu(0x600)&2),"6809/6309 guest");
}
void guest8088(const std::string& path,CpuType type) {
    auto m=std::make_unique<Machine>();
    auto cpu=std::make_unique<Main8088Board>(type);
    auto& bus=cpu->bus();
    Main8088Bus::Rom boot{};
    const BYTE program[]={0x31,0xc0,0x8e,0xd8,0xba,2,0xfd,0xb0,1,0xee,
        0xba,1,0xfd,0xb0,'B',0xee,0xba,0,0xfd,0xb0,0x40,0xee,
        0x30,0xc0,0xee,0xba,3,0xfd,0xec,0xa2,0,6,0xeb,0xfe};
    const BYTE reset[]={0xea,0,0,0,0xff};
    std::copy(std::begin(program),std::end(program),boot.begin());
    std::copy(std::begin(reset),std::end(reset),boot.begin()+0xff0);
    bus.loadBootRom(boot);m->addBoard(std::move(cpu));m->reset();
    m->systemBoard().attachPrinter(path);
    for(unsigned i=0;i<25;++i)m->executeOne();
    check(bytes(path)=="B" && (bus.readRam(0x600)&2),"8088/V20 guest");
}
}
int main() try {
    TempDir dir;
    guest6809(dir.path+"/6809",CpuType::MC6809);
    guest6809(dir.path+"/6309",CpuType::HD6309);
    guest8088(dir.path+"/8088",CpuType::I8088);
    guest8088(dir.path+"/v20",CpuType::NECV20);
    const auto path=dir.path+"/out.raw";
    auto m=std::make_unique<Machine>();
    auto card=std::make_unique<Main6809Board>();auto& b=*card;
    m->addBoard(std::move(card));
    auto x86=std::make_unique<Main8088Board>();auto& bus=x86->bus();
    m->addBoard(std::move(x86));
    auto z80=std::make_unique<MainZ80Board>();auto& z=*z80;
    m->addBoard(std::move(z80));m->reset();
    auto& s=m->systemBoard();
    check(!(b.readCpu(0xfd02)&6) && !(bus.readIo(0xfd02)&6) && !(z.readMemory(0xfd02)&6),"disconnected");
    b.writeCpu(0xfd01,'X');b.writeCpu(0xfd00,0x40);b.writeCpu(0xfd00,0);
    check(!s.printerIrqPending(),"offline IRQ");
    s.attachPrinter(path);
    check((b.readCpu(0xfd02)&6)==6 && (bus.readIo(0xfd02)&6)==6 && (z.readMemory(0xfd02)&6)==6,"connected status");
    b.writeCpu(0xfd02,0x80);
    m->enqueueDisplayKeyCode(0x0041);m->displaySubsystem().processKeyCode();
    b.writeCpu(0xfd01,0);
    check(s.keyboardIrqPending() && bus.readIo(0xfd01)==0x41 && !s.keyboardIrqPending(),"keyboard independent");
    bus.writeIo(0xfd00,0x42);bus.writeIo(0xfd00,0x43);
    check(bytes(path).empty() && s.cassetteMotor(),"no transfer until falling edge");
    z.writeMemory(0xfd00,3);z.writeMemory(0xfd00,2);
    check(bytes(path)==std::string(1,'\0') && s.cassetteMotor(),"shared strobe and CMT");
    check(!(b.readCpu(0xfd03)&2),"masked IRQ");
    b.writeCpu(0xfd02,1);
    check((b.readCpu(0xfd03)&2) && (bus.readIo(0xfd03)&2) && (z.readMemory(0xfd03)&2) && b.irqPending(),"latched IRQ");
    check((bus.readIo(0)&0x80)!=0,"PIC IRQ7");
    const auto dip=b.readCpu(0xfd23);
    bus.writeIo(0xfd23,2);
    check(s.printerIrqPending(),"unrelated ACK");
    b.writeCpu(0xfd23,1);
    check(!(b.readCpu(0xfd03)&2) && b.readCpu(0xfd23)==dip && !s.printerIrqPending(),"ACK and DIP");
    bus.writeIo(0xfd01,0x1b);bus.writeIo(0xfd00,0x40);bus.writeIo(0xfd00,0);
    z.writeMemory(0xfd01,0xff);z.writeMemory(0xfd00,0x40);z.writeMemory(0xfd00,0);
    check(bytes(path)==std::string("\0\x1b\xff",3),"binary output");
    b.writeCpu(0xfd00,0x40);m->reset();
    b.writeCpu(0xfd00,0);
    check(bytes(path).size()==3 && !s.printerIrqPending(),"reset preserves file but clears strobe");
    s.attachPrinter(path);
    try{s.attachPrinter(dir.path+"/no-such-dir/out");throw std::logic_error("accepted invalid path");}
    catch(const std::system_error&){}
    b.writeCpu(0xfd01,'Q');b.writeCpu(0xfd00,0x40);b.writeCpu(0xfd00,0);
    check(bytes(path)==std::string("\0\x1b\xffQ",4),"append after reopen and failed attach");
    check(s.printerStatus().connected && !s.printerStatus().failed &&
          s.printerStatus().bytes==4,"append length");
    // A live exchange is not a system reset. Keep the pending completion
    // and the partially issued next byte across the host operation.
    b.writeCpu(0xfd02,1);
    check(s.printerIrqPending(),"IRQ before exchange");
    b.writeCpu(0xfd01,'R');b.writeCpu(0xfd00,0x40);
    const auto newPath=dir.path+"/new.raw";
    {
        auto lock=m->lockMainBus();
        s.attachPrinter(newPath,PrinterDevice::OpenMode::CreateNew);
    }
    check(s.printerStatus().connected && s.printerStatus().bytes==0 &&
          s.printerIrqPending() && bytes(newPath).empty(),"new capture and pending IRQ");
    b.writeCpu(0xfd23,1);
    bus.writeIo(0xfd00,0);
    check(bytes(path).size()==4 && bytes(newPath)=="R" &&
          s.printerStatus().bytes==1 && s.printerIrqPending(),"falling edge across exchange");
    // New means exclusive creation, never truncation. Failure retains
    // the currently active destination and its length/guest state.
    try {
        s.attachPrinter(path,PrinterDevice::OpenMode::CreateNew);
        throw std::logic_error("accepted existing path in CreateNew mode");
    } catch(const std::system_error&){}
    check(s.printerStatus().bytes==1 && s.printerIrqPending(),"failed new capture preserves status");
    z.writeMemory(0xfd01,'S');z.writeMemory(0xfd00,0x40);z.writeMemory(0xfd00,0);
    check(bytes(newPath)=="RS" && bytes(path).size()==4 &&
          s.printerStatus().bytes==2,"failed exchange preserves sink");
    s.attachPrinter(path,PrinterDevice::OpenMode::Append);
    check(s.printerStatus().bytes==4,"reopen existing count");
    m->reset();
    check(s.printerStatus().connected && s.printerStatus().bytes==4 &&
          !s.printerIrqPending(),"guest reset preserves capture length");
    b.writeCpu(0xfd02,1);
    b.writeCpu(0xfd01,'T');b.writeCpu(0xfd00,0x40);b.writeCpu(0xfd00,0);
    s.attachPrinter("");
    check(!s.printerStatus().connected && !s.printerStatus().failed &&
          s.printerStatus().bytes==0 && s.printerIrqPending(),"detach preserves completion");
    b.writeCpu(0xfd23,1);
    b.writeCpu(0xfd00,0x40);b.writeCpu(0xfd00,0);
    check(bytes(path)==std::string("\0\x1b\xffQT",5) && !(b.readCpu(0xfd02)&6) &&
          !s.printerIrqPending(),"detached output discarded");
    s.attachPrinter(path);
    check(s.printerStatus().bytes==5,"capture length across reconnect");
    MachineConfig config;
    config.printerOutput=path;
    const auto cfgPath=dir.path+"/config";
    {std::ofstream f(cfgPath);f<<serializeMachineConfig(config);}
    check(parseMachineConfigFile(cfgPath).printerOutput==path,"config roundtrip");
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
