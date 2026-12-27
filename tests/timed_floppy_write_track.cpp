#include "FloppyDevice.h"
#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <cstdint>
#include <chrono>
#include <thread>
#include <iostream>
#include "RealtimeCpuPacer.h"
#include <memory>
#include <vector>

using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;

// All guest/bus inspection is serialized against the real disk worker.
// Poll with a generous wall deadline rather than assuming a host sleep
// expires exactly at the nominal disk deadline.
template<class Predicate>
static bool waitFor(Machine& machine,Predicate pred) {
    const auto deadline=Clock::now()+3s;
    do {
        {
            auto lock=machine.lockMainBus();
            if(pred())return true;
        }
        std::this_thread::sleep_for(1ms);
    } while(Clock::now()<deadline);
    return false;
}

static std::vector<BYTE> formatStream(unsigned track,unsigned side,
                                      unsigned sectors,unsigned length) {
    std::vector<BYTE> bytes;
    for(unsigned id=1;id<=sectors;++id) {
        bytes.insert(bytes.end(),5,0);
        bytes.insert(bytes.end(),{0xfe,BYTE(track),BYTE(side),BYTE(id),1,0xf7});
        bytes.insert(bytes.end(),5,0);
        bytes.push_back(0xfb);
        bytes.insert(bytes.end(),256,BYTE(id));
        bytes.push_back(0xf7);
    }
    bytes.resize(length,0x4e);
    return bytes;
}

static int check6809(unsigned ch) {
    Machine machine;
    auto card=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto* cpu=card.get();
    machine.addBoard(std::move(card));
    auto fdc=machine.systemBoard().floppyDevice();
    if(ch)fdc->load2hd(std::vector<BYTE>(77u*2*26*256,0xe5));
    else fdc->load2d(std::vector<BYTE>(40u*2*16*256,0xe5));
    machine.reset();
    fdc->enableSeekTiming(true);
    // A completed RESTORE must not leave the Type-I TRACK 0 bit in
    // the following WRITE TRACK command's Type-III status.
    const WORD cmd=WORD(ch?0xfd30:0xfd18);
    cpu->writeCpu(cmd,0x0b);
    machine.advanceTimeNanoseconds(100000000ULL);
    if(!fdc->seekComplete(ch,0) || !(cpu->readCpu(cmd)&0x04))return 4;
    machine.startRealtimeDisks(1.0,1.0,true);
    auto lock=machine.lockMainBus();
    const unsigned length=ch?10900:6400;
    const WORD addr=0x2000;
    const unsigned side=ch?1:0;
    const auto bytes=formatStream(0,side,ch?26:16,length);
    for(unsigned i=0;i<length;++i)cpu->writePhysical(addr+i,bytes[i]);
    cpu->writeCpu(WORD(ch?0xfd44:0xfd40),BYTE(addr>>8));
    cpu->writeCpu(WORD(ch?0xfd45:0xfd41),BYTE(addr));
    cpu->writeCpu(WORD(ch?0xfd46:0xfd42),BYTE(length>>8));
    cpu->writeCpu(WORD(ch?0xfd47:0xfd43),BYTE(length));
    cpu->writeCpu(WORD(ch?0xfd95:0xfd94),0);
    cpu->writeCpu(WORD(ch?0xfd51:0xfd50),0x05);
    cpu->writeCpu(WORD(ch?0xfd31:0xfd19),0);
    cpu->writeCpu(WORD(ch?0xfd34:0xfd1c),BYTE(side));
    cpu->writeCpu(WORD(ch?0xfd35:0xfd1d),0);
    cpu->writeCpu(WORD(ch?0xfd30:0xfd18),0xf0);
    if((cpu->readCpu(cmd)&1)==0 || fdc->seekComplete(ch,0))return 1;
    // Start with the command armed while paused; the first observation
    // must not depend on host scheduling between I/O instructions.
    lock.unlock();
    machine.resumeRealtimeDisks();
    if(!waitFor(machine,[&]{
        const unsigned n=(unsigned(cpu->readCpu(WORD(ch?0xfd46:0xfd42))<<8))|
                          cpu->readCpu(WORD(ch?0xfd47:0xfd43));
        return n>0 && n<length &&
            !(cpu->readCpu(WORD(ch?0xfd51:0xfd50))&0xc0) &&
            (cpu->readCpu(WORD(ch?0xfd30:0xfd18))&1) &&
            (ch?fdc->raw2hd()[side*26*256]:fdc->raw2d()[0])==0xe5;
    }))return 2;
    if(!waitFor(machine,[&]{return !fdc->trackBusy(ch,0);}))return 3;
    lock.lock();
    if(cpu->readCpu(WORD(ch?0xfd30:0xfd18))!=0 ||
       (cpu->readCpu(WORD(ch?0xfd51:0xfd50))&0x80)==0 ||
       cpu->readCpu(WORD(ch?0xfd46:0xfd42))!=0 ||
       cpu->readCpu(WORD(ch?0xfd47:0xfd43))!=0 ||
       (ch?fdc->raw2hd()[side*26*256]:fdc->raw2d()[0])!=1)
        return 3;
    return 0;
}

static int check8088(unsigned ch,bool masked) {
    Machine machine;
    auto card=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* cpu=card.get();
    machine.addBoard(std::move(card));
    auto fdc=machine.systemBoard().floppyDevice();
    if(ch)fdc->load2hd(std::vector<BYTE>(77u*2*26*256,0xe5));
    else fdc->load2d(std::vector<BYTE>(40u*2*16*256,0xe5));
    machine.reset();
    fdc->enableSeekTiming(true);
    machine.startRealtimeDisks(1.0,1.0,true);
    auto lock=machine.lockMainBus();
    auto& bus=cpu->bus();
    const unsigned length=ch?10900:6400;
    const unsigned side=ch?1:0;
    const auto bytes=formatStream(0,side,ch?26:16,length);
    const WORD addr=0x2000;
    for(unsigned i=0;i<length;++i)bus.writeMemory(addr+i,bytes[i]);
    bus.writeIo(0x1c,0);
    bus.writeIo(WORD(0x10+ch*2),BYTE(addr));
    bus.writeIo(WORD(0x10+ch*2),BYTE(addr>>8));
    bus.writeIo(WORD(0x11+ch*2),BYTE(length-1));
    bus.writeIo(WORD(0x11+ch*2),BYTE((length-1)>>8));
    bus.writeIo(WORD(0x20+ch),0);
    bus.writeIo(0x1b,BYTE(0x48+ch));
    bus.writeIo(0x1a,BYTE(masked?4+ch:ch));
    bus.writeIo(WORD(ch?0xfd31:0xfd19),0);
    bus.writeIo(WORD(ch?0xfd34:0xfd1c),BYTE(side));
    bus.writeIo(WORD(ch?0xfd35:0xfd1d),0);
    bus.writeIo(WORD(ch?0xfd30:0xfd18),0xf0);
    if((bus.readIo(WORD(ch?0xfd30:0xfd18))&1)==0)return 4;
    lock.unlock();
    machine.resumeRealtimeDisks();
    if(!masked && !waitFor(machine,[&]{
        const auto count=bus.dmaChannel(ch).count;
        return count!=WORD(length-1) && count!=0xffff &&
               (bus.readIo(WORD(ch?0xfd30:0xfd18))&1) &&
               (ch?fdc->raw2hd()[side*26*256]:fdc->raw2d()[0])==0xe5;
    }))return 6;
    if(!waitFor(machine,[&]{return !fdc->trackBusy(ch,0);}))return 7;
    lock.lock();
    if((bus.readIo(WORD(ch?0xfd37:0xfd1f))&0x40)==0 ||
       (bus.readIo(WORD(ch?0xfd30:0xfd18))&1)!=0)
        return 7;
    if(masked) {
        if((bus.readIo(WORD(ch?0xfd30:0xfd18))&0x04)==0 ||
           bus.dmaChannel(ch).count!=WORD(length-1) ||
           (ch?fdc->raw2hd()[side*26*256]:fdc->raw2d()[0])!=0xe5)
            return 8;
    } else {
        if(bus.dmaChannel(ch).count!=0xffff ||
           (ch?fdc->raw2hd()[side*26*256]:fdc->raw2d()[0])!=1)
            return 9;
    }
    return 0;
}

static int check8088RejectedTrack(unsigned ch,bool seekPending) {
    Machine machine;
    auto card=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* cpu=card.get();
    machine.addBoard(std::move(card));
    auto fdc=machine.systemBoard().floppyDevice();
    if(ch)fdc->load2hd(std::vector<BYTE>(77u*2*26*256,0xe5));
    else fdc->load2d(std::vector<BYTE>(40u*2*16*256,0xe5));
    machine.reset();
    fdc->enableSeekTiming(true);
    machine.startRealtimeDisks(1.0,1.0,true);
    auto lock=machine.lockMainBus();
    auto& bus=cpu->bus();
    const unsigned length=ch?10900:6400;
    const WORD addr=0x2000;
    const WORD cmd=WORD(ch?0xfd30:0xfd18);
    const WORD track=WORD(ch?0xfd31:0xfd19);
    bus.writeIo(0x1c,0);
    bus.writeIo(WORD(0x10+ch*2),BYTE(addr));
    bus.writeIo(WORD(0x10+ch*2),BYTE(addr>>8));
    bus.writeIo(WORD(0x11+ch*2),BYTE(length-1));
    bus.writeIo(WORD(0x11+ch*2),BYTE((length-1)>>8));
    bus.writeIo(WORD(0x20+ch),0);
    bus.writeIo(0x1b,BYTE(0x48+ch));
    bus.writeIo(0x1a,BYTE(ch));
    bus.writeIo(WORD(ch?0xfd34:0xfd1c),0);
    bus.writeIo(WORD(ch?0xfd35:0xfd1d),0);
    if(seekPending) {
        // Start physical SEEK while the logical track register remains 0.
        fdc->writeRegister(ch?0x33:0x1b,1);
        if(!fdc->beginTypeI(ch,0,0x1b) || !fdc->seekBusy(ch,0))
            return 1;
    } else {
        // Changing the track register does not move the physical head.
        bus.writeIo(track,1);
    }
    const WORD before=bus.dmaChannel(ch).count;
    bus.writeIo(cmd,0xf0);
    // The MB8877A command register must not be loaded while BUSY,
    // except for FORCE INTERRUPT. An illegal WRITE TRACK during SEEK
    // is ignored; an idle WRITE TRACK with a head mismatch still fails.
    if((bus.readIo(cmd)&(seekPending?0x39:0xff))!=(seekPending?0x21:0x20) || fdc->trackBusy(ch,0) ||
       bus.dmaChannel(ch).count!=before || fdc->seekBusy(ch,0)!=seekPending)
        return 2;
    lock.unlock();
    machine.resumeRealtimeDisks();
    std::this_thread::sleep_for(250ms);
    lock.lock();
    const BYTE status=bus.readIo(cmd);
    if((seekPending?(!fdc->seekComplete(ch,0) || fdc->headTrack(ch,0)!=1 || (status&0x11)):
                    status!=0x20) || bus.dmaChannel(ch).count!=before ||
       (ch?fdc->raw2hd()[0]:fdc->raw2d()[0])!=0xe5)
        return 3;
    return 0;
}


static int check8088SeekThenTrack(unsigned ch,unsigned speed) {
    Machine machine;
    auto card=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* cpu=card.get();
    machine.addBoard(std::move(card));
    auto fdc=machine.systemBoard().floppyDevice();
    if(ch)fdc->load2hd(std::vector<BYTE>(77u*2*26*256,0xe5));
    else fdc->load2d(std::vector<BYTE>(40u*2*16*256,0xe5));
    machine.reset();
    fdc->enableSeekTiming(true);
    machine.startRealtimeDisks(1.0,1.0,true);
    auto lock=machine.lockMainBus();
    auto& bus=cpu->bus();
    const WORD cmd=WORD(ch?0xfd30:0xfd18);
    const WORD track=WORD(ch?0xfd31:0xfd19);
    const WORD data=WORD(ch?0xfd33:0xfd1b);
    const WORD irq=WORD(ch?0xfd37:0xfd1f);
    const unsigned length=ch?10900:6400;
    const unsigned sectors=ch?26:16;
    const WORD addr=0x2000;

    // Exercise the CP/M BIOS sequence rather than starting with an
    // already-positioned head: RESTORE, SEEK, then WRITE TRACK.
    bus.writeIo(WORD(ch?0xfd35:0xfd1d),0);
    bus.writeIo(cmd,0x0b);
    if((bus.readIo(cmd)&1)==0)return 1;
    lock.unlock();
    machine.resumeRealtimeDisks();
    if(!waitFor(machine,[&]{return fdc->seekComplete(ch,0);}))return 2;
    lock.lock();
    if(fdc->seekBusy(ch,0) || !fdc->seekComplete(ch,0))return 2;
    bus.writeIo(track,0);
    bus.writeIo(data,1);
    bus.writeIo(cmd,0x1b);
    lock.unlock();
    if(!waitFor(machine,[&]{return fdc->seekComplete(ch,0);}))return 3;
    lock.lock();
    if(fdc->seekBusy(ch,0) || !fdc->seekComplete(ch,0) ||
       fdc->headTrack(ch,0)!=1 || (bus.readIo(cmd)&0x99)!=0)return 3;

    const auto bytes=formatStream(1,0,sectors,length);
    for(unsigned j=0;j<length;++j)bus.writeMemory(addr+j,bytes[j]);
    bus.writeIo(0x1c,0);
    bus.writeIo(WORD(0x10+ch*2),BYTE(addr));
    bus.writeIo(WORD(0x10+ch*2),BYTE(addr>>8));
    bus.writeIo(WORD(0x11+ch*2),BYTE(length-1));
    bus.writeIo(WORD(0x11+ch*2),BYTE((length-1)>>8));
    bus.writeIo(WORD(0x20+ch),0);
    bus.writeIo(0x1b,BYTE(0x48+ch));
    bus.writeIo(0x1a,BYTE(ch));
    bus.writeIo(WORD(ch?0xfd34:0xfd1c),0);
    bus.writeIo(track,1);
    bus.writeIo(cmd,0xf0);
    if(!fdc->trackBusy(ch,0) || fdc->seekComplete(ch,0) ||
       bus.readIo(cmd)!=0x01)return 4;
    // Execute the same status polling and read-to-clear TC sequence as
    // the guest formatter, through the SDL runtime instruction path.
    machine.set8088ClockHz(4000000);
    auto& core=static_cast<Main8088Board::Core&>(cpu->cpu());
    std::array<WORD,8> regs{};
    regs[2]=cmd; // DX
    regs[4]=0x8000;
    core.setConformanceState(regs,{0,0x1000,0,0},0,2);
    const BYTE code[]={0xec,0xa8,3,0x75,0xfb,0xa2,0,2,
                       0xe4,0x18,0xa2,1,2,0xc6,0x06,2,2,1,0xf4};
    for(unsigned k=0;k<sizeof(code);++k)bus.writeMemory(0x10000+k,code[k]);
    bus.writeMemory(0x200,0xff);
    bus.writeMemory(0x201,0);
    bus.writeMemory(0x202,0);
    lock.unlock();
    RealtimeCpuPacer pacer(speed);
    auto last=Clock::now();
    const auto deadline=last+3s;
    bool completed=false;
    while(Clock::now()<deadline) {
        const auto now=Clock::now();
        pacer.addElapsed(std::chrono::duration_cast<std::chrono::nanoseconds>(now-last));
        last=now;
        while(pacer.ready()) {
            auto busLock=machine.lockMainBus();
            if(bus.readMemory(0x202)==1) {completed=true;break;}
            if(!machine.executeRealtimeOneLocked())break;
            pacer.consume(machine.lastExecutionCycles(),machine.activeCpuClockHz());
        }
        if(completed)break;
        std::this_thread::sleep_for(50us);
    }
    lock.lock();
    if(!completed || bus.readMemory(0x200)!=0 ||
       !(bus.readMemory(0x201)&(1u<<ch))) {
        std::cerr<<"guest WRITE TRACK polling: ch="<<ch<<" speed="<<speed
                 <<" completed="<<completed<<" FDC="<<unsigned(bus.readMemory(0x200))
                 <<" TC="<<unsigned(bus.readMemory(0x201))
                 <<" remaining="<<bus.dmaChannel(ch).count<<'\n';
        return 5;
    }
    const auto& medium=ch?fdc->raw2hd():fdc->raw2d();
    const unsigned offset=2*sectors*256; // C1/H0/S1
    if((bus.readIo(irq)&0x40)!=0 || bus.readIo(cmd)!=0 ||
       bus.dmaChannel(ch).count!=0xffff ||
       medium[offset]!=1)return 5;
    return 0;
}

int main() {
    for(unsigned ch=0;ch<2;++ch) {
        if(int r=check6809(ch))return 10+ch*10+r;
        if(int r=check8088(ch,false))return 30+ch*10+r;
        if(int r=check8088(ch,true))return 50+ch*10+r;
        if(int r=check8088RejectedTrack(ch,false))return 70+ch*10+r;
        if(int r=check8088RejectedTrack(ch,true))return 90+ch*10+r;
        for(unsigned speed:{1u,2u})
            if(int r=check8088SeekThenTrack(ch,speed)) {
                std::cerr<<"seek/write track: ch="<<ch<<" speed="<<speed<<" check="<<r<<'\n';
                return 110+ch*10+r;
            }
    }
    return 0;
}
