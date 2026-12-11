#include "Machine.h"
#include "Main6809Board.h"
#include <chrono>
#include <memory>
#include <thread>

// Exercise the same real-time display worker as SDL, including FD05
// handshake, pause/resume and reset, without needing an SDL window.
int main() {
    using namespace std::chrono_literals;
    Machine machine;
    auto card=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto* main=card.get();
    machine.addBoard(std::move(card));
    DisplaySubsystem::RomImage rom{};
    // C000: LDA #$7B; STA $8000; INC $8001; BRA $C005
    rom[0x1000]=0x86;rom[0x1001]=0x7b;
    rom[0x1002]=0xb7;rom[0x1003]=0x80;rom[0x1004]=0x00;
    rom[0x1005]=0x7c;rom[0x1006]=0x80;rom[0x1007]=0x01;
    rom[0x1008]=0x20;rom[0x1009]=0xfb;
    // Display RAM survives reset. Clear the test-owned NMI count
    // before enabling the periodic source, on every reset entry.
    // C020: LDS #$9F60; CLR $8002; LDA #1; STA $AFE0; JMP $C000.
    const BYTE init[]={0x10,0xce,0x9f,0x60,0x7f,0x80,0x02,
                       0x86,1,0xb7,0xaf,0xe0,0x7e,0xc0,0};
    for(unsigned i=0;i<sizeof(init);++i)rom[0x1020+i]=init[i];
    // C040: INC $8002; RTI.
    rom[0x1040]=0x7c;rom[0x1041]=0x80;rom[0x1042]=2;rom[0x1043]=0x3b;
    rom[0x4ffc]=0xc0;rom[0x4ffd]=0x40;
    rom[0x4ffe]=0xc0;rom[0x4fff]=0x20;
    machine.loadDisplayRom(rom);
    if(machine.displaySubsystem().compatibleIdlePc()!=0)return 37;
    machine.setDisplayCpuClockHz(2000000);
    if(machine.displayCpuRealtimeClockHz()!=2000000)return 8;
    machine.setDisplayCpuSpeedMultiplier(2);
    if(machine.displayCpuRealtimeClockHz()!=4000000)return 9;
    machine.setDisplayCpuSpeedMultiplier(4);
    if(machine.displayCpuRealtimeClockHz()!=8000000)return 10;
    machine.setDisplayCpuSpeedMultiplier(5);
    if(machine.displayCpuRealtimeClockHz()!=8000000)return 14;
    machine.setDisplayCpuSpeedMultiplier(10);
    if(machine.displayCpuRealtimeClockHz()!=8000000)return 11;
    machine.setDisplayCpuSpeedMultiplier(20);
    if(machine.displayCpuRealtimeClockHz()!=8000000)return 12;
    machine.setDisplayCpuSpeedMultiplier(0);
    if(machine.displayCpuRealtimeClockHz()!=8000000)return 13;
    machine.setDisplayCpuSpeedMultiplier(0,16);
    if(machine.displayCpuRealtimeClockHz()!=32000000)return 40;
    machine.setDisplayCpuSpeedMultiplier(20,0);
    if(machine.displayCpuRealtimeClockHz()!=40000000)return 41;
    machine.setDisplayCpuSpeedMultiplier(0,0);
    if(machine.displayCpuEffectiveSpeed()!=0 || machine.displayCpuRealtimeClockHz()!=0)return 42;
    machine.setDisplayCpuSpeedMultiplier(0,4);
    // Exercise worker startup, pause/resume and HALT at the capped clock,
    // leaving the deterministic clock unchanged.
    machine.reset();
    machine.startDisplayCpu();
    if(!machine.displayCpuThreadEnabled())return 1;
    // No Machine::executeOne() or advanceTimeNanoseconds() is called.
    bool progressed=false;
    for(int i=0;i<100;++i) {
        std::this_thread::sleep_for(2ms);
        auto guard=machine.lockDisplay();
        if(machine.displayMemory(0x8000)==0x7b) {progressed=true;break;}
    }
    if(!progressed)return 2;
    // FD05 must stop only the display CPU even while the worker is active.
    main->writeCpu(0xfd05,0x80);
    std::uint16_t haltedPc=0;
    {
        auto guard=machine.lockDisplay();
        haltedPc=machine.displayCpuPc();
    }
    std::this_thread::sleep_for(20ms);
    {
        auto guard=machine.lockDisplay();
        if(machine.displayCpuPc()!=haltedPc)return 3;
    }
    main->writeCpu(0xfd05,0x00);
    machine.pauseDisplayCpu();
    std::uint16_t pausedPc=0;
    {
        auto guard=machine.lockDisplay();
        pausedPc=machine.displayCpuPc();
    }
    std::this_thread::sleep_for(10ms);
    {
        auto guard=machine.lockDisplay();
        if(machine.displayCpuPc()!=pausedPc)return 4;
    }
    machine.resumeDisplayCpu();
    machine.reset();
    if(!machine.displayCpuThreadEnabled())return 5;
    machine.stopDisplayCpu();
    if(machine.displayCpuThreadEnabled())return 6;
    // The deterministic scheduler still works at 2 MHz even after
    // running the display worker with a capped cycle budget.
    machine.reset();
    machine.advanceTimeNanoseconds(100000);
    if(machine.displayMemory(0x8000)!=0x7b)return 7;
    // Exactly 50 ticks per virtual second, independent of the CPU clock.
    for(auto hz:{1000000ULL,2000000ULL,8000000ULL}) {
        machine.setDisplayCpuClockHz(hz);
        machine.reset();
        machine.advanceTimeNanoseconds(19900000);
        if(machine.displayMemory(0x8002)!=0)return 15;
        machine.advanceTimeNanoseconds(980100000);
        // A tick at the final boundary is delivered on the next instruction.
        machine.advanceTimeNanoseconds(100000);
        if(machine.displayMemory(0x8002)!=50)return 16;
    }
    // The same guest NMI routine runs at the host-time rate in the worker.
    for(unsigned multiplier:{1u,4u,0u}) {
        machine.setDisplayCpuClockHz(2000000);
        machine.setDisplayCpuSpeedMultiplier(multiplier,0);
        machine.reset();
        machine.startDisplayCpu();
        std::this_thread::sleep_for(220ms);
        machine.pauseDisplayCpu();
        unsigned ticks=0;
        {
            auto guard=machine.lockDisplay();
            ticks=machine.displayMemory(0x8002);
        }
        if(ticks<7 || ticks>14)return 17;
        std::this_thread::sleep_for(80ms);
        {
            auto guard=machine.lockDisplay();
            if(machine.displayMemory(0x8002)!=ticks)return 18;
        }
        machine.stopDisplayCpu();
    }
    // Both sources share a timer worker, but independent lifecycle
    // controls must not stop the other source. PTM IRQ must advance
    // even when the display bus is locked (no register read to sync).
    machine.reset();
    machine.startRealtimePtm();
    machine.startDisplayCpu();
    auto& sys=machine.systemBoard();
    sys.writeIo(0xfd3c,0);
    sys.writeIo(0xfd3d,10);
    sys.writeIo(0xfd39,0x50);
    {
        auto guard=machine.lockDisplay();
        for(unsigned i=0;i<100 && !sys.ptmIrqLevel();++i)
            std::this_thread::sleep_for(1ms);
        if(!sys.ptmIrqLevel())return 19;
    }
    machine.pauseRealtimePtm();
    std::this_thread::sleep_for(100ms);
    machine.pauseDisplayCpu();
    unsigned before=0;
    {
        auto guard=machine.lockDisplay();
        before=machine.displayMemory(0x8002);
    }
    if(before<3)return 20;
    machine.stopRealtimePtm();
    machine.resumeDisplayCpu();
    std::this_thread::sleep_for(100ms);
    machine.pauseDisplayCpu();
    {
        auto guard=machine.lockDisplay();
        if(BYTE(machine.displayMemory(0x8002)-before)<3)return 21;
    }
    machine.startRealtimePtm();
    machine.stopDisplayCpu();
    if(!machine.realtimePtmEnabled())return 22;
    machine.reset();
    if(!machine.realtimePtmEnabled() || machine.displayCpuThreadEnabled())return 23;
    machine.stopRealtimePtm();

    // Verify publication/notification without depending on host timing.
    MainBoard eventBoard;
    unsigned wakes=0;
    eventBoard.setDisplayWakeObserver([&]{++wakes;});
    eventBoard.advanceDisplayNmiTime(20000000); // masked at reset
    if(wakes!=0)return 24;
    eventBoard.displaySubsystem().writeMemory(0xafe0,1);
    eventBoard.advanceDisplayNmiTime(19999999);
    if(wakes!=0)return 25;
    eventBoard.advanceDisplayNmiTime(1);
    if(wakes!=1)return 26;
    // A pending edge is a latch, not a queue. A long host delay
    // must not publish another wake while the original edge is pending.
    eventBoard.advanceDisplayNmiTime(1000000007ULL);
    if(wakes!=1 || eventBoard.displayCpu().nextNmiEventNanoseconds()!=19999993)return 27;
    eventBoard.setDisplayWakeObserver({});
    eventBoard.advanceDisplayNmiTime(20000000);
    if(wakes!=1)return 28;

    // Replace the busy loop with SYNC; BRA back to SYNC. The periodic
    // interrupt must wake a parked CPU and execute the same NMI handler.
    rom[0x1005]=0x13;
    rom[0x1006]=0x20;rom[0x1007]=0xfd;
    machine.loadDisplayRom(rom);
    machine.reset();
    machine.startDisplayCpu();
    bool syncNmi=false;
    for(unsigned i=0;i<100;++i) {
        std::this_thread::sleep_for(5ms);
        auto guard=machine.lockDisplay();
        if(machine.displayMemory(0x8002)>=3) {syncNmi=true;break;}
    }
    if(!syncNmi)return 29;
    machine.stopDisplayCpu();

    // No host sleeps: inject a long timer delay while the sub CPU is
    // halted, then service the latch without advancing source time.
    // Check both processor types, and verify new edges are still accepted.
    for(bool native6309:{false,true}) {
        eventBoard.setDisplayCpu6309Enabled(native6309);
        eventBoard.displaySubsystem().loadRom(rom);
        eventBoard.reset();
        auto& cpu=eventBoard.displayCpu();
        for(unsigned i=0;i<7;++i)cpu.executeOne();
        if(eventBoard.displaySubsystem().nmiMask())return 30;
        wakes=0;
        eventBoard.setDisplayWakeObserver([&]{++wakes;});
        eventBoard.writeIo(0xfd05,0x80);
        const auto haltPc=cpu.pc();
        const auto beforeNmi=wakes;
        eventBoard.advanceDisplayNmiTime(1000000007ULL);
        eventBoard.advanceDisplayNmiTime(20000000);
        if(wakes!=beforeNmi+1 || cpu.executeOne() || cpu.pc()!=haltPc)return 31;
        if(cpu.nextNmiEventNanoseconds()!=19999993)return 32;
        // HALT retains the NMI but executeOne consumes the keyboard scan.
        // A fresh scan must wake the worker once, even with NMI pending.
        const auto beforeKeyboardScan=wakes;
        eventBoard.advanceDisplayNmiTime(20000000);
        eventBoard.advanceDisplayNmiTime(20000000);
        if(wakes!=beforeKeyboardScan+1 || !cpu.nmiPending() ||
           cpu.executeOne() || cpu.pc()!=haltPc)return 45;
        eventBoard.writeIo(0xfd05,0);
        for(unsigned i=0;i<32;++i)cpu.executeOne();
        if(eventBoard.displaySubsystem().readMemory(0x8002)!=1)return 33;
        eventBoard.advanceDisplayNmiTime(19999992);
        for(unsigned i=0;i<8;++i)cpu.executeOne();
        if(eventBoard.displaySubsystem().readMemory(0x8002)!=1)return 34;
        const auto activity=cpu.interruptActivity();
        eventBoard.advanceDisplayNmiTime(1);
        if(!cpu.nmiPending())return 38;
        for(unsigned i=0;i<16;++i)cpu.executeOne();
        if(eventBoard.displaySubsystem().readMemory(0x8002)!=2)return 35;
        if(cpu.nmiPending() || cpu.interruptActivity()==activity)return 39;
        eventBoard.advanceDisplayNmiTime(20000000);
        eventBoard.reset();
        for(unsigned i=0;i<16;++i)cpu.executeOne();
        if(eventBoard.displaySubsystem().readMemory(0x8002)!=0)return 36;
        eventBoard.setDisplayWakeObserver({});
    }
    // Unknown ROM with a read-only mailbox polling loop. No ROM-specific
    // idle address: the heuristic must discover it and wake on a write.
    DisplaySubsystem::RomImage pollRom{};
    // C000: LDS #$9F60; LDA #1; STA $AFE0
    // C009: LDA $9F82; BEQ $C009; STA $8000; BRA $C009
    const BYTE poll[]={0x10,0xce,0x9f,0x60,0x86,1,0xb7,0xaf,0xe0,
                       0xb6,0x9f,0x82,0x27,0xfb,0xb7,0x80,0x00,0x20,0xf7};
    for(unsigned i=0;i<sizeof(poll);++i)pollRom[0x1000+i]=poll[i];
    pollRom[0x1040]=0x3b;
    pollRom[0x4ffc]=0xc0;pollRom[0x4ffd]=0x40;
    pollRom[0x4ffe]=0xc0;pollRom[0x4fff]=0;
    // This synthetic polling ROM does not implement keyboard startup.
    // Drain the recognition latch in the harness so it can become idle.
    machine.loadDisplayRom(pollRom);
    machine.setDisplayCpuClockHz(2000000);
    machine.setDisplayCpuSpeedMultiplier(0,0);
    machine.setDisplayIdleMode(DisplayIdleDetector::Mode::Heuristic);
    machine.reset();
    machine.systemBoard().writeDisplayShared(2,0);
    machine.startDisplayCpu();
    bool parked=false;
    for(unsigned i=0;i<100;++i) {
        std::this_thread::sleep_for(2ms);
        {auto guard=machine.lockDisplay();
         auto& display=machine.systemBoard().displaySubsystem();
         if(display.subFirqPending()) {
             (void)display.readMemory(0xafe4);
             (void)display.readMemory(0xafec);
             (void)display.readMemory(0xafed);
         }}
        if(machine.takeDisplayIdleSample().sleeps) {parked=true;break;}
    }
    if(!parked)return 43;
    machine.systemBoard().writeDisplayShared(2,0x5a);
    bool handled=false;
    for(unsigned i=0;i<100;++i) {
        std::this_thread::sleep_for(1ms);
        auto guard=machine.lockDisplay();
        if(machine.displayMemory(0x8000)==0x5a) {handled=true;break;}
    }
    if(!handled)return 44;
    machine.stopDisplayCpu();
    return 0;
}
