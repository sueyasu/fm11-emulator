#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "MainZ80Board.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <iterator>
#include <thread>
#include <unistd.h>

namespace {
struct TempDir {
    std::string path;
    TempDir() {char name[]="/tmp/fm11-machine-cmt-XXXXXX";auto* p=mkdtemp(name);if(!p)throw std::runtime_error("mkdtemp");path=p;}
    ~TempDir(){std::error_code ec;std::filesystem::remove_all(path,ec);}
};
bool cpu6809(const std::string& path,CpuType type) {
    auto m=std::make_unique<Machine>();
    auto cpu=std::make_unique<Main6809Board>(type);
    auto& card=*cpu;
    Main6809Board::BootRomImage boot{};
    // Guest writes FD00 motor on; reads the high pulse through FD02
    // and records it in RAM. End in a known loop.
    const BYTE program[]={0x86,2,0xb7,0xfd,0x00,0xb6,0xfd,0x02,
                          0xb7,0x06,0x00,0x20,0xfe};
    std::copy(std::begin(program),std::end(program),boot.begin());
    boot[0xffe]=0x50;boot[0xfff]=0;
    card.loadBootRom(boot);card.setCpuClockHz(2000000);
    m->addBoard(std::move(cpu));m->reset();
    auto& system=m->systemBoard();
    system.mountCassette(path,CassetteDevice::Mode::Play);
    for(unsigned i=0;i<5;++i)m->executeOne();
    return (card.peekCpu(0x600)&0x80) && system.cassetteMotor();
}
bool cpu8088(const std::string& path,CpuType type) {
    auto m=std::make_unique<Machine>();
    auto cpu=std::make_unique<Main8088Board>(type);
    auto& bus=cpu->bus();
    Main8088Bus::Rom boot{};
    const BYTE program[]={0x31,0xc0,0x8e,0xd8,0xba,0x00,0xfd,0xb0,2,0xee,
                          0xba,0x02,0xfd,0xec,0xa2,0x00,0x06,0xeb,0xfe};
    const BYTE reset[]={0xea,0,0,0,0xff};
    std::copy(std::begin(program),std::end(program),boot.begin());
    std::copy(std::begin(reset),std::end(reset),boot.begin()+0xff0);
    bus.loadBootRom(boot);m->addBoard(std::move(cpu));m->set8088ClockHz(8000000);
    m->reset();
    auto& system=m->systemBoard();
    system.mountCassette(path,CassetteDevice::Mode::Play);
    for(unsigned i=0;i<15;++i)m->executeOne();
    return (bus.readRam(0x600)&0x80) && system.cassetteMotor();
}
}
int main() {
    TempDir dir;
    const auto path=dir.path+"/play.t77";
    {
        const auto bytes=CassetteDevice::encode({0,WORD(0x8000|100),100,WORD(0x8000|32767)});
        std::ofstream file(path,std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    }
    for(auto type:{CpuType::MC6809,CpuType::HD6309})if(!cpu6809(path,type))return 1;
    for(auto type:{CpuType::I8088,CpuType::NECV20})if(!cpu8088(path,type))return 2;
    auto m=std::make_unique<Machine>();
    auto card=std::make_unique<Main6809Board>();
    auto& b=*card;
    m->addBoard(std::move(card));
    auto x86=std::make_unique<Main8088Board>();
    auto& bus=x86->bus();m->addBoard(std::move(x86));
    auto z80=std::make_unique<MainZ80Board>();
    auto& z=*z80;m->addBoard(std::move(z80));m->reset();
    auto& s=m->systemBoard();
    s.mountCassette(path,CassetteDevice::Mode::Play);
    b.writeCpu(0xfd02,0x80);
    m->enqueueDisplayKeyCode(0x0041);
    m->displaySubsystem().processKeyCode();
    if(!s.keyboardIrqPending())return 3;
    b.writeCpu(0xfd00,2);
    if(!s.keyboardIrqPending() || !(bus.readIo(0xfd02)&0x80) ||
       !(z.readMemory(0xfd02)&0x80) || b.readCpu(0xfd00)!=0 ||
       !s.keyboardIrqPending() || bus.readIo(0xfd01)!=0x41 ||
       s.keyboardIrqPending())return 4;
    // Shared timing: T3 expires at the end of the first 900 us run.
    b.writeCpu(0xfd39,1);b.writeCpu(0xfd38,0);
    b.writeCpu(0xfd39,0);
    b.writeCpu(0xfd38,0x22);
    b.writeCpu(0xfd3e,0x06);b.writeCpu(0xfd3f,0xd1); // 1746 / 1.94 MHz
    s.advanceTimeNanoseconds(899000);
    if(!(b.readCpu(0xfd02)&0x80) || (b.readCpu(0xfd39)&4))return 5;
    s.advanceTimeNanoseconds(1000);
    if((bus.readIo(0xfd02)&0x80) || !(b.readCpu(0xfd39)&4))return 6;
    z.writeMemory(0xfd00,0);
    s.advanceTimeNanoseconds(900000);
    if(s.cassetteMotor() || s.cassettePosition().index!=2)return 7;
    bus.writeIo(0xfd00,2);
    s.advanceTimeNanoseconds(900000);
    if(!(b.readCpu(0xfd02)&0x80))return 8;
    const auto pos=s.cassettePosition();
    m->reset();
    if(s.cassetteMotor() || s.cassettePosition().index!=pos.index ||
       s.cassettePosition().remainingNs!=pos.remainingNs)return 9;
    // Real-time pause, deterministic no-double-advance, resume.
    s.startRealtimePtm(true);
    b.writeCpu(0xfd00,2);
    s.advanceTimeNanoseconds(1000000);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    if(s.cassettePosition().remainingNs!=pos.remainingNs)return 10;
    s.rebaseRealtimePtm();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    s.pauseRealtimePtm();
    if(s.cassettePosition().remainingNs>=pos.remainingNs)return 11;
    s.stopRealtimePtm();s.finishCassette();

    // Record through different adapters; motor off persists immediately.
    const auto rec=dir.path+"/record.t77";
    s.mountCassette(rec,CassetteDevice::Mode::Record);
    b.writeCpu(0xfd00,3);s.advanceCpuCycles(18,2000000);
    bus.writeIo(0xfd00,2);s.advanceCpuCycles(72,8000000);
    z.writeMemory(0xfd00,0);
    std::ifstream file(rec,std::ios::binary);
    const std::vector<BYTE> bytes{std::istreambuf_iterator<char>(file),{}};
    if(CassetteDevice::decode(bytes)!=std::vector<WORD>{0,0x8001,1})return 12;
    // Live exchange must preserve the old medium on invalid input or
    // while the guest motor is on. Record -> play rewinds; append does
    // not overwrite prior pulses.
    s.exchangeCassette(rec,CassetteDevice::Mode::Play);
    auto status=s.cassetteStatus();
    if(!status.mounted || status.record || status.index!=1 || status.words!=3)return 13;
    s.seekCassetteEnd();
    if(!s.cassetteStatus().eof)return 14;
    s.seekCassette({});
    try {s.exchangeCassette(dir.path+"/missing.t77",CassetteDevice::Mode::Play);return 15;}
    catch(const std::exception&) {}
    if(s.cassetteStatus().index!=1 || s.cassetteStatus().words!=3)return 16;
    b.writeCpu(0xfd00,2);
    try {s.exchangeCassette({},CassetteDevice::Mode::Play);return 17;}
    catch(const std::logic_error&) {}
    b.writeCpu(0xfd00,0);
    s.exchangeCassette({},CassetteDevice::Mode::Play);
    if(s.cassetteStatus().mounted)return 18;

    // The SDL clock policy: host sleeps must not skip tape pulses or
    // expire PTM3, but PTM1 and PTM2 continue to use wall time.
    s.exchangeCassette(path,CassetteDevice::Mode::Play);
    s.enableCassetteCycleTiming();
    s.startRealtimePtm();
    b.writeCpu(0xfd39,1);b.writeCpu(0xfd38,0);
    b.writeCpu(0xfd39,2); // CR2 selects timer 3 on FD38.
    b.writeCpu(0xfd38,0x22);
    b.writeCpu(0xfd3e,0x06);b.writeCpu(0xfd3f,0xd1);
    b.writeCpu(0xfd3c,0);b.writeCpu(0xfd3d,10);
    b.writeCpu(0xfd00,2);
    // Reload timer 3 after motor-on to remove pre-motor wall-time phase.
    b.writeCpu(0xfd3e,0x06);b.writeCpu(0xfd3f,0xd1);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if(!s.cassetteCycleActive() || !(b.readCpu(0xfd02)&0x80) ||
       s.cassettePosition().remainingNs!=900000)return 19;
    const auto flags=b.readCpu(0xfd39);
    if(!(flags&2) || (flags&4))return 20;
    s.advanceCpuCycles(899,1000000);
    if(!(b.readCpu(0xfd02)&0x80) || (b.readCpu(0xfd39)&4))return 21;
    s.advanceCpuCycles(1,1000000);
    if((b.readCpu(0xfd02)&0x80) || !(b.readCpu(0xfd39)&4))return 22;
    // Guest SYNC/HLT must still be able to receive a timer IRQ, even
    // while the motor is on. Parked mode advances from wall time.
    s.setCassetteCpuParked(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    s.setCassetteCpuParked(false);
    if(s.cassettePosition().index<3)return 23;
    b.writeCpu(0xfd00,0);
    if(s.cassetteCycleActive())return 24;
    s.stopRealtimePtm();
    return 0;
}
