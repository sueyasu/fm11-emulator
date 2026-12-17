#include "Machine.h"
#include "Main6809Board.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <initializer_list>
#include <utility>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>

namespace {
void require(bool condition,const char* message) {
    if(!condition)throw std::runtime_error(message);
}
void reg(DisplaySubsystem& d,BYTE index,BYTE value) {
    d.writeMemory(0xafee,index);
    d.writeMemory(0xafef,value);
}
unsigned penAddress(DisplaySubsystem& d) {
    d.writeMemory(0xafee,16);
    const unsigned high=d.readMemory(0xafef);
    d.writeMemory(0xafee,17);
    const unsigned low=d.readMemory(0xafef);
    return (high<<8)|low;
}
void registers() {
    auto owner=std::make_unique<DisplaySubsystem>();
    auto& d=*owner;
    d.reset();
    d.writeMemory(0xafe6,0x43);
    require((d.readMemory(0xafe6)&3)==0 && d.videoFlags()==0x43,
            "video output flags must not drive light-pen input");
    d.setLightPen(true,0,0);
    require(!d.subFirqPending(),"unprogrammed CRTC");
    reg(d,1,40); reg(d,6,25);
    reg(d,12,0); reg(d,13,0);
    d.signalSubFirq(1);
    const auto revision=d.videoRevision();
    d.setLightPen(true,13,2);
    require(d.videoRevision()==revision,"pen must not dirty video");
    require(penAddress(d)==86 && (d.readMemory(0xafe6)&3)==3,"odd cell");
    require(d.readMemory(0xafe4)==0x81 && !d.subFirqPending(),"combined FIRQ");
    require((d.readMemory(0xafe6)&3)==3,"ack does not release contact");
    d.setLightPen(true,13,2);
    require(!d.subFirqPending(),"stationary hold");
    d.setLightPen(true,12,2);
    require(penAddress(d)==86 && (d.readMemory(0xafe6)&3)==1 &&
            d.readMemory(0xafe4)==0x80,"even cell in same CRTC MA");
    reg(d,16,0xff); reg(d,17,0xff);
    require(penAddress(d)==86,"read-only pen address");
    d.setLightPen(false);
    require((d.readMemory(0xafe6)&3)==0 && penAddress(d)==86 &&
            !d.subFirqPending(),"release preserves latch");
    d.setLightPen(true,12,2);
    require(d.readMemory(0xafe4)==0x80,"second press");
    d.setLightPen(true,80,2);
    require((d.readMemory(0xafe6)&1)==0 && !d.subFirqPending(),"outside width");
    d.setLightPen(true,0,25);
    require(!d.subFirqPending(),"outside height");
    reg(d,1,20); reg(d,6,20);
    reg(d,12,0x3f); reg(d,13,0xff);
    d.setLightPen(true,3,0);
    require(penAddress(d)==0 && (d.readMemory(0xafe6)&3)==3 &&
            d.readMemory(0xafe4)==0x80,"40 columns and CRTC wrap");
    reg(d,12,1); // high-byte selection alone does not change active origin
    d.setLightPen(true,2,1);
    require(penAddress(d)==20 && d.readMemory(0xafe4)==0x80,"latched origin");
    reg(d,13,0xff);
    d.setLightPen(true,2,1);
    require(penAddress(d)==0x214 && d.readMemory(0xafe4)==0x80,"new scroll origin");
    d.setLightPen(true,3,1);
    d.reset();
    require(penAddress(d)==0 && (d.readMemory(0xafe6)&3)==0 &&
            !d.subFirqPending(),"reset clears pen");
}
void cpuInterrupt(bool native,bool realtime) {
    auto owner=std::make_unique<Machine>();
    auto& m=*owner;
    DisplaySubsystem::RomImage rom{};
    // LDS #$9f00; ANDCC #$bf; SYNC; BRA back to SYNC
    const BYTE program[]={0x10,0xce,0x9f,0x00,0x1c,0xbf,0x13,0x20,0xfd};
    // LDA $AFE4; STA $9000; RTI
    const BYTE handler[]={0xb6,0xaf,0xe4,0xb7,0x90,0x00,0x3b};
    std::copy(std::begin(program),std::end(program),rom.begin());
    std::copy(std::begin(handler),std::end(handler),rom.begin()+0x100);
    rom[0x4ff6]=0xb1; rom[0x4ff7]=0;
    rom[0x4ffe]=0xb0; rom[0x4fff]=0;
    m.loadDisplayRom(rom);
    m.setDisplayCpu6309Enabled(native);
    m.setDisplayCpuClockHz(2000000);
    auto main=std::make_unique<Main6809Board>(CpuType::MC6809);
    Main6809Board::BootRomImage idle{};
    idle[0]=0x20; idle[1]=0xfe; idle[0xffe]=0x50;
    main->loadBootRom(idle);
    main->setCpuClockHz(2000000);
    m.addBoard(std::move(main));
    m.reset();
    auto& d=m.systemBoard().displaySubsystem();
    reg(d,1,40); reg(d,6,25);
    for(int i=0;i<30;++i)m.executeOne();
    if(realtime)m.startDisplayCpu();
    m.setDisplayLightPen(true,1,0);
    bool received=false;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    for(unsigned i=0;i<10000 && std::chrono::steady_clock::now()<deadline;++i) {
        {
            auto lock=m.lockDisplay();
            received=d.peekMemory(0x9000)==0x80 && !d.subFirqPending();
        }
        if(received)break;
        if(realtime)std::this_thread::sleep_for(std::chrono::milliseconds(1));
        else m.executeOne();
    }
    if(realtime)m.stopDisplayCpu();
    require(received,"guest FIRQ handler did not run");
}
// Optional check using a user-supplied standard display ROM. No
// proprietary ROM is needed by the normal CTest target.
void stockRom(const char* path) {
    auto owner=std::make_unique<Machine>();
    auto& m=*owner;
    m.loadDisplayRomFile(path);
    auto cpu=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto* main=cpu.get();
    cpu->setCpuClockHz(2000000);
    Main6809Board::BootRomImage idle{};
    idle[0]=0x20; idle[1]=0xfe; idle[0xffe]=0x50;
    cpu->loadBootRom(idle);
    m.addBoard(std::move(cpu));
    m.setDisplayCpuClockHz(2000000);
    m.reset();
    auto wait=[&] {
        for(unsigned i=0;i<5000000;++i) {
            if(main->readCpu(0xfd05)==0)return;
            m.executeOne();
        }
        throw std::runtime_error("stock ROM READY timeout");
    };
    auto command=[&](BYTE cmd,std::initializer_list<BYTE> args) {
        wait();
        main->writeCpu(0xfd05,0x80);
        main->writeCpu(0xfc80,0); main->writeCpu(0xfc81,0);
        main->writeCpu(0xfc82,cmd);
        unsigned addr=0xfc83;
        for(BYTE arg:args)main->writeCpu(addr++,arg);
        main->writeCpu(0xfd05,0);
        wait();
    };
    wait();
    auto checkGrid=[&](unsigned cols,unsigned rows) {
        const auto& d=m.displaySubsystem();
        require(unsigned(d.crtcRegister(1))*2==cols && d.crtcRegister(6)==rows,
                "stock grid geometry");
        const std::array<std::pair<unsigned,unsigned>,4> points{{
            {0,0},{1,0},{13,2},{cols-1,rows-1}
        }};
        for(const auto& xy:points) {
            m.setDisplayLightPen(true,xy.first,xy.second);
            command(0x13,{0,0x55,0xaa});
            require(m.displaySharedByte(3)==0xff &&
                    m.displaySharedByte(4)==xy.first &&
                    m.displaySharedByte(5)==xy.second,"stock pen coordinates");
        }
        m.setDisplayLightPen(false);
        command(0x13,{0,0x55,0xaa});
        require(m.displaySharedByte(3)==0 && m.displaySharedByte(4)==0x55 &&
                m.displaySharedByte(5)==0xaa,"stock released pen");
    };
    checkGrid(80,25);
    command(0x0f,{11}); // console flag 11 enables light-pen events
    main->writeCpu(0xfd04,0x80);
    m.setDisplayLightPen(true,17,4);
    bool event=false;
    for(unsigned i=0;i<300000;++i) {
        if((m.mainEventStatus()&1) && (main->readCpu(0xfd20)&0x7f)==4 &&
           main->readCpu(0xfd21)==17 && main->readCpu(0xfd22)==4) {
            event=true;
            break;
        }
        m.executeOne();
    }
    require(event,"stock light-pen event");
    main->writeCpu(0xfd04,0x80);
    command(0x0e,{11});
    m.setDisplayLightPen(false);
    command(0x01,{7,40,20,0,19,1,1});
    checkGrid(40,20);
    std::cout<<"PASS: stock ROM command 13h and event 04h\n";
}
}

int main(int argc,char** argv) {
    try {
        if(argc>2)return 2;
        registers();
        for(bool native:{false,true})for(bool realtime:{false,true})
            cpuInterrupt(native,realtime);
        if(argc==2)stockRom(argv[1]);
        std::cout<<"PASS: light pen registers, contact, FIRQ and CPU wake\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
