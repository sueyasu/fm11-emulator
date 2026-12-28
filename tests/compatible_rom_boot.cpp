#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "RomFiles.h"
#include <algorithm>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {
enum class Image {Absent, Invalid, Valid};
enum class Result {Wait, Rom, Hdd, Fdd2hd, Fdd2d};

struct DisplayFixture {
    bool wasHalted=false;
    bool handoff=false;
    std::string text;
    void update(Machine& machine) {
        const bool halted=machine.displayHalted();
        if(wasHalted && !halted) {
            if(machine.displaySharedByte(2)==0x12)
                text+=char(machine.displaySharedByte(3));
            else if(machine.displaySharedByte(0)==0x80 &&
                    machine.displaySharedByte(2)==0) {
                handoff=true;
                for(unsigned i=3;i<0x33;++i)
                    if(machine.displaySharedByte(i)!=0)handoff=false;
            }
            machine.writeDisplayMemory(0xafe0,1);
        }
        wasHalted=halted;
    }
    bool romAttempted() const {return text.find("Booting from ROM... ")!=std::string::npos;}
    bool failed() const {return text.find("No bootable media.")!=std::string::npos;}
};

bool timerRestored(Machine& machine) {
    const auto& timer=machine.systemBoard().ptmDevice()->channels[2];
    return !machine.systemBoard().ptmDevice()->heldReset() && timer.control==0 && timer.latch==0xffff;
}

std::vector<BYTE> rom9(Image kind) {
    std::vector<BYTE> image(513);
    for(unsigned i=0;i<512;++i)image[i]=BYTE(i^(i>>8)^0xa5);
    // BRA over ROM9; read the next stream byte and save it in RAM.
    const BYTE code[]={0x20,0x05,0x12,'R','O','M','9',
        0xb6,0xfd,0x1f,0xb7,0x06,0x00,0x20,0xfe};
    std::copy(std::begin(code),std::end(code),image.begin());
    if(kind==Image::Invalid)image[6]='8';
    image[512]=0x7b;
    return image;
}
std::vector<BYTE> rom8(Image kind) {
    std::vector<BYTE> image(512,0xa5);
    // JMP over ROM8; preserve AX in BX, copy it into RAM, and set marker.
    const BYTE code[]={0xeb,0x05,0x90,'R','O','M','8',0x89,0xc3,0x31,0xc0,
        0x8e,0xd8,0x89,0x1e,0x02,0x06,0xc6,0x06,0x00,0x06,0x5a,0xeb,0xfe};
    std::copy(std::begin(code),std::end(code),image.begin());
    if(kind==Image::Invalid)image[6]='9';
    return image;
}
std::vector<BYTE> disk(bool x86,std::size_t size) {
    std::vector<BYTE> image(size,0x5c);
    image[0]=x86?0xeb:0x20;
    image[1]=0xfe;
    return image;
}

bool run6809(const Main6809Board::BootRomImage& rom,CpuType cpu,Image kind,
             BYTE dip,Result expected,bool diskPresent=false) {
    auto machine=std::make_unique<Machine>();
    auto board=std::make_unique<Main6809Board>(cpu);
    auto* card=board.get();
    card->loadBootRom(rom);
    card->setBootDip(dip);
    machine->addBoard(std::move(board));
    auto& system=machine->systemBoard();
    system.setBootDip(dip);
    if(kind!=Image::Absent)system.romBootCard().install(rom9(kind));
    if(diskPresent) {
        if(expected==Result::Hdd)system.hddDevice()->load(disk(false,256*64),(~dip)&3);
        else system.floppyDevice()->load2hd(disk(false,FloppyDevice::compact2hdSize),(~dip)&3);
    }
    machine->reset();
    // ROM floppy deadlines are PTM-based; executeOne must advance time.
    card->setCpuClockHz(2000000);
    machine->writeDisplayMemory(0xafe0,1);
    DisplayFixture display;
    for(unsigned n=0;n<2000000;++n) {
        machine->executeOne();
        display.update(*machine);
        auto pc=card->cpu().pc();
        if(pc==0x0400) {
            if(!display.handoff || !timerRestored(*machine) || system.displayControl()!=0xf3)return false;
            if(expected==Result::Hdd || expected==Result::Fdd2hd)
                return !display.romAttempted() &&
                    card->peekCpu(0xffea)==BYTE((expected==Result::Hdd?0x80:0x40)|((~dip)&3)) &&
                    card->peekCpu(0x0402)==0x5c;
            if(expected!=Result::Rom || !display.romAttempted() || card->peekCpu(0xffea)!=8)return false;
            auto img=rom9(kind);
            for(unsigned i=0;i<512;++i)
                if(card->peekCpu(0x0400+i)!=img[i])return false;
            for(unsigned i=0;i<8;++i)machine->executeOne();
            return card->peekCpu(0x0600)==0x7b;
        }
        if(card->cpuWaitState()==Cpu6x09::WaitState::Cwai) {
            if(expected!=Result::Wait || !display.failed() || !timerRestored(*machine) ||
               display.romAttempted()!=((dip&8)==0) || card->peekCpu(0xffea)!=0 ||
               !machine->mainCpuWaiting())return false;
            // A reset after replacing/enabling the card must escape the wait.
            system.romBootCard().install(rom9(Image::Valid));
            system.setBootDip(0xf7);
            card->setBootDip(0xf7);
            machine->reset();
            machine->writeDisplayMemory(0xafe0,1);
            DisplayFixture retry;
            for(unsigned i=0;i<100000;++i) {
                machine->executeOne();
                retry.update(*machine);
                if(card->cpu().pc()==0x0400)
                    return card->peekCpu(0xffea)==8 && retry.handoff && retry.romAttempted();
            }
            return false;
        }
    }
    std::cerr<<"ROM9 boot timeout: CPU="<<int(cpu)<<" dip="<<unsigned(dip)<<"\n";
    return false;
}
bool run8088(const Main8088Bus::Rom& rom,CpuType cpu,Image kind,
             BYTE dip,Result expected,unsigned ramKiB=1024,bool diskPresent=false) {
    auto machine=std::make_unique<Machine>();
    auto board=std::make_unique<Main8088Board>(cpu);
    auto* card=board.get();
    auto& bus=card->bus();
    bus.loadBootRom(rom);
    if(kind!=Image::Absent)bus.installOptionRom(rom8(kind));
    machine->addBoard(std::move(board));
    machine->setRamKiB(ramKiB);
    auto& system=machine->systemBoard();
    system.setBootDip(dip);
    if(diskPresent) {
        if(expected==Result::Hdd)system.hddDevice()->load(disk(true,256*64),(~dip)&3);
        else if(expected==Result::Fdd2hd)system.floppyDevice()->load2hd(disk(true,FloppyDevice::compact2hdSize),(~dip)&3);
        else system.floppyDevice()->load2d(disk(true,40*2*16*256),(~dip)&3);
    }
    machine->reset();
    machine->set8088ClockHz(5000000);
    machine->writeDisplayMemory(0xafe0,1);
    auto& core=static_cast<X86Core&>(card->cpu());
    DisplayFixture display;
    for(unsigned n=0;n<3000000;++n) {
        machine->executeOne();
        display.update(*machine);
        if(core.faultReason())return false;
        if(core.pc()==0xf0000) {
            const WORD bitmap=ramKiB==128?0x0003:0x7fff;
            if(expected!=Result::Rom || !display.romAttempted() || !display.handoff ||
               !timerRestored(*machine) || system.displayControl()!=0xff ||
               core.reg(0)!=bitmap || core.segment(0)!=0xf000 ||
               core.segment(2)!=0 || core.segment(3)!=0 || core.reg(4)!=0x0f80)return false;
            for(unsigned i=0;i<12;++i)machine->executeOne();
            return bus.readRam(0x0600)==0x5a &&
                   bus.readRam(0x0602)==BYTE(bitmap) && bus.readRam(0x0603)==BYTE(bitmap>>8);
        }
        if(core.pc()==0x7c00) {
            return (expected==Result::Hdd || expected==Result::Fdd2hd || expected==Result::Fdd2d) &&
                   !display.romAttempted() && display.handoff && timerRestored(*machine) &&
                   bus.readRam(0x7c02)==0x5c &&
                   core.reg(0)==(ramKiB==128?0x0003:0x7fff) &&
                   (core.reg(3)&0xff)==(expected==Result::Hdd?8:expected==Result::Fdd2hd?2:1);
        }
        if(core.halted()) {
            if(expected!=Result::Wait || !display.failed() || !timerRestored(*machine) ||
               display.romAttempted()!=((dip&8)==0) || !machine->mainCpuWaiting())return false;
            bus.installOptionRom(rom8(Image::Valid));
            system.setBootDip(0xf7);
            machine->reset();
            machine->writeDisplayMemory(0xafe0,1);
            DisplayFixture retry;
            for(unsigned i=0;i<2000000;++i) {
                machine->executeOne();
                retry.update(*machine);
                if(core.pc()==0xf0000)return retry.romAttempted() && retry.handoff;
            }
            return false;
        }
    }
    std::cerr<<"ROM8 boot timeout: CPU="<<int(cpu)<<" dip="<<unsigned(dip)<<"\n";
    return false;
}
}

int main(int argc,char** argv) {
    if(argc!=3)return 1;
    if(std::string(argv[1])=="6809") {
        const auto rom=RomFiles::load<Main6809Board::kBootRomSize>(argv[2]);
        for(auto type:{CpuType::MC6809,CpuType::HD6309}) {
            if(!run6809(rom,type,Image::Valid,0xf7,Result::Rom))return 2;
            if(!run6809(rom,type,Image::Valid,0xf4,Result::Rom))return 3;
            if(!run6809(rom,type,Image::Valid,0x17,Result::Rom))return 4;
            if(!run6809(rom,type,Image::Valid,0x17,Result::Hdd,true))return 5;
            if(!run6809(rom,type,Image::Valid,0x17,Result::Fdd2hd,true))return 18;
            if(!run6809(rom,type,Image::Invalid,0xf7,Result::Wait))return 6;
            if(!run6809(rom,type,Image::Absent,0xf7,Result::Wait))return 7;
            if(!run6809(rom,type,Image::Valid,0xff,Result::Wait))return 8;
        }
    } else if(std::string(argv[1])=="8088") {
        const auto rom=RomFiles::load<Main8088Bus::kRomSize>(argv[2]);
        for(auto type:{CpuType::I8088,CpuType::NECV20}) {
            if(!run8088(rom,type,Image::Valid,0xf7,Result::Rom))return 9;
            if(!run8088(rom,type,Image::Valid,0xf4,Result::Rom,128))return 10;
            if(!run8088(rom,type,Image::Valid,0x17,Result::Rom))return 11;
            if(!run8088(rom,type,Image::Valid,0x17,Result::Hdd,1024,true))return 12;
            if(!run8088(rom,type,Image::Valid,0x17,Result::Fdd2hd,1024,true))return 19;
            if(!run8088(rom,type,Image::Valid,0xd7,Result::Fdd2d,1024,true))return 13;
            if(!run8088(rom,type,Image::Invalid,0xf7,Result::Wait))return 14;
            if(!run8088(rom,type,Image::Absent,0xf7,Result::Wait))return 15;
            if(!run8088(rom,type,Image::Valid,0xff,Result::Wait))return 16;
        }
    } else return 17;
    return 0;
}
