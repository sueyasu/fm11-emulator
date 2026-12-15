#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "MainZ80Board.h"
#include <cstdint>
#include <iostream>
#include <memory>
#include <vector>
#include <cstdlib>

namespace {
struct Rng {
    std::uint32_t state;
    std::uint32_t next() {
        state^=state<<13;state^=state>>17;state^=state<<5;
        return state;
    }
    BYTE byte(){return BYTE(next());}
};
void run(CpuType type,bool sub6309,bool timed,std::uint32_t seed) {
    Rng rng{seed?seed:1};
    std::cerr<<"stress CPU="<<unsigned(type)<<" sub6309="<<sub6309
             <<" timed="<<timed<<" seed="<<seed<<std::endl;
    Machine m;
    Main6809Board* b9=nullptr;
    Main8088Board* bx=nullptr;
    if(type==CpuType::MC6809 || type==CpuType::HD6309) {
        auto b=std::make_unique<Main6809Board>(type);
        b9=b.get();
        Main6809Board::BootRomImage rom{};
        for(auto& v:rom)v=rng.byte();
        rom[0xffe]=0x50;rom[0xfff]=0;
        b->loadBootRom(rom);
        b->setCpuClockHz(2000000);
        m.addBoard(std::move(b));
    } else {
        auto b=std::make_unique<Main8088Board>(type);
        bx=b.get();
        Main8088Bus::Rom rom{};
        for(auto& v:rom)v=rng.byte();
        rom[0xff0]=0xea;rom[0xff1]=0;rom[0xff2]=0;
        rom[0xff3]=0;rom[0xff4]=0x10;
        b->bus().loadBootRom(rom);
        m.addBoard(std::move(b));
        m.set8088ClockHz(5000000);
    }
    auto z=std::make_unique<MainZ80Board>();
    auto* bz=z.get();
    m.addBoard(std::move(z));
    m.enableFd05Selection(true);
    m.setDisplayCpu6309Enabled(sub6309);
    m.setDisplayCpuClockHz(2000000);
    DisplaySubsystem::RomImage rom{};
    for(auto& v:rom)v=rng.byte();
    rom[rom.size()-2]=0xb0;rom.back()=0;
    m.loadDisplayRom(rom);
    auto& fdc=m.systemBoard().floppyRef();
    auto& hdd=m.systemBoard().hddRef();
    fdc.load2d(std::vector<BYTE>(327680,0xe5));
    fdc.load2hd(std::vector<BYTE>(FloppyDevice::padded2hdSize,0xe5));
    hdd.load(std::vector<BYTE>(256*128,0xe5));
    fdc.enableSeekTiming(timed);hdd.enableTiming(timed);
    for(unsigned round=0;round<8;++round) {
        std::cerr<<"  round="<<round<<" rng="<<rng.state<<std::endl;
        m.setRamKiB(round&1?128:1024);
        m.reset();
        auto ram=b9?b9->physicalMemory():bx->bus().physicalMemory();
        for(auto& v:*ram)v=rng.byte();
        // Use explicit board selection as well as random FD05 traffic.
        for(unsigned i=0;i<4096;++i) {
            if(i%512==0)m.setActiveBoard((i/512)&1);
            const WORD port=WORD(0xfd00|(rng.next()&255));
            const BYTE v=rng.byte();
            if(b9) {
                b9->writeCpu(port,v);
                (void)b9->readCpu(port);
            } else {
                bx->bus().writeIo(port,v);
                (void)bx->bus().readIo(port);
                const WORD dma=WORD(0x10+rng.next()%20);
                bx->bus().writeIo(dma,rng.byte());
                (void)bx->bus().readIo(dma);
            }
            if(i%4==0) {
                const WORD addr=WORD(0xa000|(rng.next()&0xfff));
                m.writeDisplayMemory(addr,rng.byte());
                (void)m.displayMemory(addr);
            }
            m.executeOne();
            if(i%32==0) {
                m.advanceTimeNanoseconds(100000);
                m.enqueueDisplayKeyCode(WORD(rng.next()&0x1ff));
            }
            if(i%512==0) {
                auto frame=m.captureDisplayFrame(bool(i&512));
                if(frame.argb.empty())std::abort();
            }
        }
        // Exercise worker construction/teardown with all devices parked.
        m.startRealtimePtm(true);
        m.startRealtimeSerial(true);
        if(timed)m.startRealtimeDisks(1,1,true);
        m.startDisplayCpu(true);
        m.reset();
        m.stopRealtimeDisks();
        m.stopDisplayCpu();
        m.stopRealtimePtm();
        m.stopRealtimeSerial();
        if(m.workerFailure())std::abort();
    }
    (void)bz;
}
}
int main(int argc,char** argv) {
    const auto seed=argc>1?std::uint32_t(std::strtoul(argv[1],nullptr,0)):0x11c0ffeeu;
    unsigned index=0;
    for(auto type:{CpuType::MC6809,CpuType::HD6309,CpuType::I8088,CpuType::NECV20})
        for(bool timed:{false,true})
            {run(type,bool(index&1),timed,seed+index*0x9e3779b9u);++index;}
    return 0;
}
