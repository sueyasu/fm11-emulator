#include "DisplayIdleDetector.h"
#include "DisplayCpu6809.h"
#include "MainBoard.h"
#include "MainZ80Board.h"

int main() {
    DisplayIdleDetector detector;
    DisplayIdleDetector::State a{},b{};
    a.registers[0]=0xc100;b.registers[0]=0xc103;
    a.reads=1;b.reads=2;
    for(unsigned i=0;i<64;++i) {
        detector.observe(a,true,false,false);
        detector.observe(b,true,false,false);
    }
    auto s=detector.take();
    if(s.instructions!=128 || !s.candidateInstructions || s.matches!=1 ||
       s.period!=2 || s.pc!=0xc100 || s.repeats!=16)return 1;
    // Taking a report does not forget a confirmed period.
    detector.observe(a,true,false,false);
    s=detector.take();
    if(s.instructions!=1 || s.candidateInstructions!=1 || s.matches)return 2;
    // Every unsafe access, event or busy boundary invalidates history.
    detector.observe(b,true,true,false);
    detector.observe(a,true,false,true);
    detector.observe(b,false,false,false);
    s=detector.take();
    if(s.candidateInstructions || s.unsafe!=1 || s.events!=1 || s.busy!=1)return 3;
    // A polling loop with a changing register must not look idle.
    for(unsigned i=0;i<512;++i) {
        a.registers[1]=static_cast<std::uint16_t>(i);
        detector.observe(a,true,false,false);
    }
    if(detector.take().candidateInstructions)return 4;
    detector.invalidate();
    // Different read values at the same PC/state also prevent matching.
    for(unsigned i=0;i<512;++i) {
        a.reads=i;
        detector.observe(a,true,false,false);
    }
    if(detector.take().candidateInstructions)return 5;
    detector.invalidate();
    // Verify upper supported period and rejection of period 129.
    for(unsigned n:{128u,129u}) {
        for(unsigned i=0;i<n*20;++i) {
            a.registers[0]=static_cast<std::uint16_t>(0xc000+i%n);
            a.reads=i%n;
            detector.observe(a,true,false,false);
        }
        s=detector.take();
        if(n==128 ? (!s.candidateInstructions || s.period!=128)
                  : s.candidateInstructions!=0)return 6;
        detector.invalidate();
    }
    // Confirm a two-instruction loop and check bounded adaptive waits.
    detector.invalidate();
    a.registers[0]=0xc100;a.reads=1;b.registers[0]=0xc103;b.reads=2;
    for(unsigned i=0;i<64;++i) {
        detector.observe(a,true,false,false);
        detector.observe(b,true,false,false);
    }
    using namespace std::chrono_literals;
    if(!detector.canPark() || detector.parkDelay()!=100us)return 12;
    for(unsigned delay:{100u,200u,400u,800u,1000u,1000u}) {
        if(!detector.canPark() || detector.parkDelay()!=std::chrono::microseconds(delay))return 13;
        detector.finishPark(std::chrono::microseconds(delay),false,true);
        if(detector.canPark())return 14;
        detector.observe(a,true,false,false);
        if(detector.canPark())return 15;
        detector.observe(b,true,false,false);
        if(!detector.canPark())return 16;
    }
    detector.finishPark(10us,true,false);
    if(detector.canPark() || detector.parkDelay()!=100us)return 17;
    s=detector.take();
    if(s.sleeps!=7 || s.eventWakes!=1 || s.sleepNs!=3510000)return 18;
    // The bus trace is independent of any installed debugger observer.
    DisplaySubsystem display;
    DisplayCpu6809 cpu(display);
    unsigned reads=0;
    cpu.setMemoryAccessObserver([&](WORD,bool write,BYTE){if(!write)++reads;});
    cpu.enableIdleTrace(true);
    cpu.beginIdleTrace();
    cpu.read(0xafe0);
    if(!cpu.idleTraceUnsafe() || reads!=1)return 7;
    cpu.read(0xafe6);
    if(!cpu.idleTraceUnsafe() || reads!=2)return 8;
    cpu.beginIdleTrace();
    cpu.write(0x9000,0);
    if(!cpu.idleTraceUnsafe())return 9;
    cpu.beginIdleTrace();
    cpu.read(0xb000);
    if(cpu.idleTraceUnsafe() || reads!=3)return 10;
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
