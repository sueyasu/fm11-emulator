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
#include <string>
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
void pointerCapture() {
    auto owner=std::make_unique<DisplaySubsystem>();
    auto& d=*owner;
    for(const unsigned cols:{40u,80u}) {
        const unsigned rows=cols==40?20:25,delay=cols==40?8:9;
        d.reset();
        reg(d,1,cols/2);reg(d,6,rows);
        reg(d,12,0x3f);reg(d,13,0xfe);
        for(const unsigned cell:{0u,1u,cols-delay-1,cols-delay,cols-1,cols*rows-1}) {
            require(d.setPointerLightPen(true,cell%cols,cell/cols),"pointer change");
            const unsigned captured=(cell+delay)%(cols*rows);
            require(penAddress(d)==((0x3ffe + captured/2)&0x3fff) &&
                    bool(d.readMemory(0xafe6)&2)==bool(captured&1) &&
                    d.readMemory(0xafe4)==0x80,"delayed pointer latch/wrap");
            require(!d.setPointerLightPen(true,cell%cols,cell/cols) &&
                    !d.subFirqPending(),"unchanged pointer needs no wake");
        }
        require(d.setPointerLightPen(false) && !d.setPointerLightPen(false) &&
                !d.subFirqPending(),"release only changes contact once");
    }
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
void firmwareRom(const char* path,bool compatible=false,bool native=false) {
    auto owner=std::make_unique<Machine>();
    auto& m=*owner;
    m.loadDisplayRomFile(path);
    m.setDisplayCpu6309Enabled(native);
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
    auto beginCommand=[&](BYTE cmd,std::initializer_list<BYTE> args) {
        wait();
        main->writeCpu(0xfd05,0x80);
        main->writeCpu(0xfc80,0); main->writeCpu(0xfc81,0);
        main->writeCpu(0xfc82,cmd);
        unsigned addr=0xfc83;
        for(BYTE arg:args)main->writeCpu(addr++,arg);
        main->writeCpu(0xfd05,0);
    };
    auto command=[&](BYTE cmd,std::initializer_list<BYTE> args) {
        beginCommand(cmd,args);
        wait();
    };
    auto run=[&](unsigned count) {
        for(unsigned i=0;i<count;++i)m.executeOne();
    };
    auto ack=[&] {
        (void)main->readCpu(0xfd04);
        main->writeCpu(0xfd04,0);
        run(1000);
    };
    auto expectEvent=[&](BYTE type,BYTE x,BYTE y) {
        for(unsigned i=0;i<300000;++i) {
            if(m.mainEventStatus()&1) {
                require((main->readCpu(0xfd20)&0x7f)==type &&
                        main->readCpu(0xfd21)==x && main->readCpu(0xfd22)==y,
                        "unexpected SUB EVENT or payload");
                return;
            }
            m.executeOne();
        }
        throw std::runtime_error("SUB EVENT timeout");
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
        // Optical target -> delayed cell -> ROM command -> F-BASIC's
        // documented-by-analysis inverse correction. Exercise both row
        // and whole-screen wrap, including the bottom-right corner.
        const unsigned delay=cols==40?8:9;
        for(const auto& xy:points) {
            m.setDisplayPointerLightPen(true,xy.first,xy.second);
            command(0x13,{0,0x55,0xaa});
            const unsigned captured=(xy.second*cols+xy.first+delay)%(cols*rows);
            require(m.displaySharedByte(3)==0xff &&
                    m.displaySharedByte(4)==captured%cols &&
                    m.displaySharedByte(5)==captured/cols,"pointer capture coordinates");
        }
        m.setDisplayLightPen(false);
        command(0x13,{0,0x55,0xaa});
        require(m.displaySharedByte(3)==0 && m.displaySharedByte(4)==0x55 &&
                m.displaySharedByte(5)==0xaa,"stock released pen");
    };
    checkGrid(80,25);
    command(0x0f,{11}); // console flag 11 enables light-pen events
    main->writeCpu(0xfd04,0x80);
    m.setDisplayPointerLightPen(true,8,4);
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
    if(!compatible) {
        std::cout<<"PASS: stock ROM command 13h and event 04h\n";
        return;
    }

    // Scroll enough to put the 80-column screen across the 2K-cell
    // ring boundary. Both queries and interrupt coordinates must use
    // the displayed origin, not the unadjusted physical latch.
    command(0x01,{7,80,25,0,25,0,1});
    command(0x0c,{0,0x43});
    command(0x12,{0x12}); command(0x12,{0}); command(0x12,{24});
    for(unsigned i=0;i<27;++i)command(0x12,{0x0a});
    require(m.displaySubsystem().textStartAddress()!=0,"scroll setup");
    checkGrid(80,25);
    require(!(m.mainEventStatus()&1),"disabled pen event");

    command(0x0f,{11});
    // Simultaneous keyboard and pen FIRQ: service both source bits
    // from one read-clear register sample, without losing the key.
    auto& display=m.systemBoard().displaySubsystem();
    display.enqueueKeyCode(0x0041);
    display.processKeyCode();
    m.setDisplayLightPen(true,79,24);
    expectEvent(4,79,24);
    // A second and third capture while the first is unacknowledged
    // coalesce into the newest pending position, never overwrite it.
    m.setDisplayLightPen(true,6,1);
    run(10000);
    m.setDisplayLightPen(true,7,2);
    run(10000);
    require(main->readCpu(0xfd20)==4 && main->readCpu(0xfd21)==79 &&
            main->readCpu(0xfd22)==24,"unacknowledged pen event overwritten");
    command(0x2d,{});
    require(m.displaySharedByte(3)==0 && m.displaySharedByte(4)=='A',
            "simultaneous keyboard event lost");
    ack();
    expectEvent(4,7,2);
    ack();
    run(10000);
    require(!(m.mainEventStatus()&1),"duplicate stationary pen event");

    // Disable with a pending event, then re-enable. Old queued events
    // must not reappear, but the hardware query continues working.
    m.setDisplayLightPen(true,8,3);
    expectEvent(4,8,3);
    m.setDisplayLightPen(true,9,4);
    run(10000);
    command(0x0e,{11});
    ack();
    command(0x0f,{11});
    run(10000);
    require(!(m.mainEventStatus()&1),"disabled pending pen event");
    command(0x13,{0,0,0});
    require(m.displaySharedByte(3)==0xff && m.displaySharedByte(4)==9 &&
            m.displaySharedByte(5)==4,"query after event disable");

    // A blocking cooked-key command must service pen notifications,
    // yet remain blocked until an actual keyboard character arrives.
    beginCommand(0x29,{1});
    run(10000);
    m.setDisplayLightPen(true,10,5);
    expectEvent(4,10,5);
    require(main->readCpu(0xfd05)!=0,"pen ended blocking keyboard read");
    ack();
    m.enqueueDisplayKeyCode(0x0042);
    wait();
    require(m.displaySharedByte(3)=='B' && m.displaySharedByte(4)==1,
            "key read after pen event");

    // The pen handler must restore AFEE's selected register. A guest
    // may be interrupted between its index and data transactions.
    m.setDisplayLightPen(false);
    display.writeMemory(0xafee,14);
    m.setDisplayLightPen(true,11,5);
    expectEvent(4,11,5);
    require(display.readMemory(0xafee)==14,"CRTC selector not restored");
    ack();
    std::cout<<"PASS: compatible ROM pen query, scroll, event ACK and keyboard coexistence\n";
}
}

int main(int argc,char** argv) {
    try {
        if(argc>3)return 2;
        const bool compatible=argc==3;
        const bool native=compatible && std::string(argv[2])=="6309";
        if(compatible && !native && std::string(argv[2])!="6809")return 2;
        registers();
        pointerCapture();
        for(bool native:{false,true})for(bool realtime:{false,true})
            cpuInterrupt(native,realtime);
        if(argc>=2)firmwareRom(argv[1],compatible,native);
        std::cout<<"PASS: light pen registers, contact, FIRQ and CPU wake\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
