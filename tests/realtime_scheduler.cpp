#include "Machine.h"
#include "MainBoard.h"
#include "Main8088Board.h"
#include "MainZ80Board.h"
#include "Main6809Board.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>

namespace {
using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;

template<class Predicate>
bool eventually(Predicate pred) {
    const auto deadline=Clock::now()+500ms;
    do {
        if(pred())return true;
        std::this_thread::sleep_for(1ms);
    } while(Clock::now()<deadline);
    return pred();
}

void armPtm(MainBoard& board) {
    board.writeIo(0xfd39,1);board.writeIo(0xfd38,0);
    board.writeIo(0xfd39,0x60); // channel 1 one-shot, IRQ enabled
    board.writeIo(0xfd3c,1);
    board.writeIo(0xfd3d,127); // 20 ms at 19200 Hz
}

unsigned nmiCount(Machine& machine) {
    auto lock=machine.lockDisplay();
    return machine.displayMemory(0x8002);
}

int fail(const char* message) {
    std::cerr << message << '\n';
    return 1;
}
}

int main() {
    // Execute actual CWAI and SYNC instructions, then verify that the
    // same runtime path used by SDL parks without advancing the PC/SP.
    for(auto type:{CpuType::MC6809,CpuType::HD6309}) {
        Machine m;
        auto card=std::make_unique<Main6809Board>(type);
        auto* b=card.get();
        Main6809Board::BootRomImage rom{};
        rom[0xffe]=0x10;
        b->loadBootRom(rom);
        m.addBoard(std::move(card));
        b->setCpuClockHz(2000000);
        m.reset();
        const BYTE code[]={0x10,0xce,0x20,0x00,0x3c,0xaf,0x12,0x1a,0x10,0x13,0x12};
        for(unsigned i=0;i<sizeof(code);++i)b->writeCpu(0x1000+i,code[i]);
        b->writeCpu(0xfff8,0x12);b->writeCpu(0xfff9,0x00);
        b->writeCpu(0x1200,0x3b);
        b->writeCpu(0xfd02,0x80);
        auto& c=dynamic_cast<Cpu6x09&>(b->cpu());
        auto step=[&]{auto lock=m.lockMainBus();return m.executeRealtimeOneLocked();};
        if(!step() || !step() || b->cpuWaitState()!=Cpu6x09::WaitState::Cwai)
            return fail("6809/6309 CWAI entry");
        const auto sp=c.registers().s;
        for(int i=0;i<100;++i)
            if(step() || b->cpu().pc()!=0x1006 || c.registers().s!=sp ||
               m.lastExecutionCycles()!=0)return fail("CWAI must park");
        b->setMainIrqSource(0x40,true);
        if(!step() || b->cpu().pc()!=0x1200 || c.registers().s!=sp)
            return fail("CWAI IRQ must not stack twice");
        b->setMainIrqSource(0x40,false);
        if(!step() || !step() || !step() || !step() ||
           b->cpuWaitState()!=Cpu6x09::WaitState::Sync || step())
            return fail("6809/6309 SYNC park");
        b->setMainIrqSource(0x40,true);
        if(!step() || b->cpu().pc()!=0x100b ||
           b->cpuWaitState()!=Cpu6x09::WaitState::Running)
            return fail("masked IRQ releases SYNC without vectoring");
    }
    // FD04 is independent of FD02 and wakes CWAI on FIRQ, with no
    // second frame. A masked FIRQ still releases SYNC.
    for(auto type:{CpuType::MC6809,CpuType::HD6309}) {
        Machine m;
        auto card=std::make_unique<Main6809Board>(type);
        auto* b=card.get();
        Main6809Board::BootRomImage rom{};
        rom[0xffe]=0x10;
        b->loadBootRom(rom);
        m.addBoard(std::move(card));
        b->setCpuClockHz(2000000);
        m.reset();
        const BYTE code[]={0x10,0xce,0x20,0,0x3c,0xaf,0x1a,0x40,0x13,0x12};
        for(unsigned i=0;i<sizeof(code);++i)b->writeCpu(0x1000+i,code[i]);
        b->writeCpu(0xfff6,0x12);b->writeCpu(0xfff7,0);
        b->writeCpu(0x1200,0x3b);
        auto& c=dynamic_cast<Cpu6x09&>(b->cpu());
        auto step=[&]{auto lock=m.lockMainBus();return m.executeRealtimeOneLocked();};
        if(!step() || !step() || step())return fail("FIRQ CWAI park");
        const auto sp=c.registers().s;
        m.systemBoard().signalAttention();
        if(!step() || b->cpu().pc()!=0x1200 || c.registers().s!=sp)
            return fail("FD04 FIRQ CWAI wake");
        if(b->readCpu(0xfd04)!=1 || b->firqPending())return fail("FD04 claim");
        b->writeCpu(0xfd04,0);
        if(!step() || !step() || !step() || step())return fail("FIRQ SYNC park");
        m.systemBoard().signalBreak();
        if(!step() || b->cpu().pc()!=0x100a)return fail("masked FIRQ SYNC wake");
        if(b->readCpu(0xfd04)!=2 || b->firqPending())return fail("BREAK clear");
    }
    // Explicit idle hint: the two actual XCHG instructions are retired,
    // then the runtime may park once at the following boundary.
    for(auto type:{CpuType::I8088,CpuType::NECV20}) {
        Machine m;
        auto card=std::make_unique<Main8088Board>(type);
        auto* b=card.get();
        m.addBoard(std::move(card));
        m.set8088ClockHz(4000000);
        auto& c=static_cast<Main8088Board::Core&>(b->cpu());
        std::array<WORD,8> regs{};
        regs[3]=0x1234;regs[2]=0x5678;regs[4]=0x8000;
        const BYTE code[]={0x87,0xdb,0x87,0xd2,0x90,0x90};
        for(unsigned i=0;i<sizeof(code);++i)b->bus().writeMemory(0x10000+i,code[i]);
        auto init=[&](WORD flags){c.setConformanceState(regs,{0,0x1000,0,0},0,flags);};
        init(0x0202);
        m.executeOne();m.executeOne();
        if(c.ip()!=4 || c.reg(3)!=regs[3] || c.reg(2)!=regs[2] ||
           c.flags()!=0x0202 || !c.takeIdleHint() || c.takeIdleHint())
            return fail("idle hint architectural state / one shot");
        init(2);m.executeOne();m.executeOne();
        if(c.takeIdleHint())return fail("idle hint IF clear");
        init(0x0302);m.executeOne();m.executeOne();
        if(c.takeIdleHint())return fail("idle hint TF set");
        init(0x0202);
        b->bus().writeMemory(0x10002,0x90);
        m.executeOne();m.executeOne();m.executeOne();
        if(c.takeIdleHint())return fail("idle hint nonconsecutive");
        b->bus().writeMemory(0x10002,0x87);
        init(0x0202);m.executeOne();m.executeOne();
        b->bus().requestIrq(3);
        if(c.takeIdleHint())return fail("pending IRQ overrides hint");
        b->bus().reset();
        for(unsigned i=0;i<sizeof(code);++i)b->bus().writeMemory(0x10000+i,code[i]);
        m.setDisplayCpuClockHz(2000000);
        m.startDisplayCpu();
        m.startRealtimePtm();
        auto step=[&](bool allow=true){auto lock=m.lockMainBus();return m.executeRealtimeOneLocked(allow);};
        init(0x0202);
        if(!step() || !step() || step() || c.ip()!=4 ||
           m.lastExecutionCycles()!=0 || !step() || c.ip()!=5)
            return fail("runtime hint park and timeout resume");
        init(0x0202);m.setMainIdleHintEnabled(false);
        if(!step() || !step() || !step() || c.ip()!=5)
            return fail("runtime hint disabled");
        init(0x0202);m.setMainIdleHintEnabled(true);
        if(!step() || !step() || !step(false) || c.ip()!=5)
            return fail("runtime hint debugger override");
        m.stopRealtimePtm();m.stopDisplayCpu();
    }
    // Runtime park decision does not change deterministic stepping.
    for(auto type:{CpuType::I8088,CpuType::NECV20}) {
        Machine m;
        auto card=std::make_unique<Main8088Board>(type);
        auto* b=card.get();
        m.addBoard(std::move(card));
        m.set8088ClockHz(4000000);
        auto& c=static_cast<Main8088Board::Core&>(b->cpu());
        std::array<WORD,8> regs{};
        regs[4]=0x8000;
        c.setConformanceState(regs,{0,0x1000,0,0},0,0x0202);
        b->bus().writeMemory(0x10000,0xf4);
        b->bus().writeMemory(0x10001,0x90);
        m.executeOne();
        if(!m.mainCpuWaiting())return fail("8088/V20 HLT");
        b->bus().requestIrq(3);
        if(m.mainCpuWaiting())return fail("8088/V20 interrupt wake");
        c.setConformanceState(regs,{0,0x1000,0,0},0,2);
        m.executeOne();
        if(!m.mainCpuWaiting())return fail("masked interrupt must not wake HLT");
    }
    {
        Machine m;
        auto card=std::make_unique<MainZ80Board>();
        auto* b=card.get();
        m.addBoard(std::move(card));
        b->writeMemory(0,0x76);
        m.executeOne();
        if(!m.mainCpuWaiting())return fail("Z80 HALT");
        b->cpu().nmi();
        if(m.mainCpuWaiting())return fail("Z80 NMI wake");
    }
    {
        Machine m;
        std::atomic<unsigned> wakes{0};
        m.systemBoard().setMainWakeObserver([&]{++wakes;});
        m.startRealtimePtm();
        armPtm(m.systemBoard());
        if(!eventually([&]{return m.systemBoard().ptmIrqLevel() && wakes.load()!=0;}))
            return fail("PTM main wake");
        const auto before=wakes.load();
        m.systemBoard().signalAttention();
        if(wakes.load()==before)return fail("attention main wake");
        m.stopRealtimePtm();
        m.systemBoard().setMainWakeObserver({});
    }
    // Disk-only worker: after an arbitrarily long idle wait, direct
    // commands must arm a deadline, not consume the preceding idle time.
    {
        Machine m;
        auto fdc=m.systemBoard().floppyDevice();
        auto hdd=m.systemBoard().hddDevice();
        fdc->load2d(std::vector<BYTE>(327680));
        fdc->enableSeekTiming(true);
        hdd->load(std::vector<BYTE>(256*32));
        hdd->enableTiming(true);
        m.startRealtimeDisks();
        std::this_thread::sleep_for(70ms);
        {
            auto bus=m.lockMainBus();
            if(!fdc->beginTypeI(0,0,0x00) || !fdc->seekBusy(0,0))
                return fail("idle FDC command arm");
        }
        if(!eventually([&]{auto bus=m.lockMainBus();return fdc->seekComplete(0,0);}))
            return fail("idle FDC seek wake");
        std::this_thread::sleep_for(70ms);
        {
            auto bus=m.lockMainBus();
            hdd->write(0xc0,0x10);
            hdd->write(0xc1,0);hdd->write(0xc1,0);
            if(!hdd->busy())return fail("idle MDC command arm");
        }
        if(!eventually([&]{auto bus=m.lockMainBus();return hdd->irqPending();}))
            return fail("idle MDC seek wake");
        m.pauseRealtimeDisks();
        {
            auto bus=m.lockMainBus();
            fdc->beginTypeI(0,0,0x00);
        }
        std::this_thread::sleep_for(50ms);
        {
            auto bus=m.lockMainBus();
            if(!fdc->seekBusy(0,0))return fail("paused FDC advanced");
        }
        m.resumeRealtimeDisks();
        if(!eventually([&]{auto bus=m.lockMainBus();return fdc->seekComplete(0,0);}))
            return fail("resumed FDC seek wake");
        m.stopRealtimeDisks();
        // Restart installs fresh observers, including when the worker
        // was destroyed because no other realtime source was active.
        m.startRealtimeDisks();
        {
            auto bus=m.lockMainBus();
            fdc->beginTypeI(0,0,0x00);
        }
        if(!eventually([&]{auto bus=m.lockMainBus();return fdc->seekComplete(0,0);}))
            return fail("restarted FDC seek wake");
        m.stopRealtimeDisks();
    }
    // Lazy idle rotation: a direct FDC register access must catch up
    // even without instruction execution. Use a large idle interval
    // and check that a pending command starts with its full duration.
    {
        Machine m;
        auto fdc=m.systemBoard().floppyDevice();
        fdc->enableSeekTiming(true);
        fdc->load2d(std::vector<BYTE>(327680));
        m.startRealtimeDisks(0.1,1.0);
        std::this_thread::sleep_for(50ms);
        {
            auto bus=m.lockMainBus();
            m.systemBoard().catchUpDiskAccess(0xfd18);
            if(fdc->indexPulse(0,0))return fail("idle spindle phase not caught up");
            if(!fdc->beginTypeI(0,0,0x00) ||
               fdc->nextDiskEventNanoseconds()!=21000000ULL)
                return fail("lazy idle command origin");
        }
        m.stopRealtimeDisks();
    }
    // Reset and reconfiguration must not briefly run a parked guest.
    {
        Machine m;
        DisplaySubsystem::RomImage rom{};
        // C000: INC $8000; BRA $C000 (persistent RAM detects any execution).
        rom[0x1000]=0x7c;rom[0x1001]=0x80;rom[0x1002]=0;
        rom[0x1003]=0x20;rom[0x1004]=0xfb;
        rom[0x4ffe]=0xc0;rom[0x4fff]=0;
        m.loadDisplayRom(rom);
        m.setDisplayCpuClockHz(2000000);
        m.reset();
        m.startDisplayCpu(true);
        m.startRealtimePtm(true);
        m.startRealtimeSerial(true);
        m.startRealtimeDisks(1.0,1.0,true);
        for(unsigned i=0;i<100;++i) {
            m.reset();
            if(m.displayCpuPc()!=0xc000 || m.displayMemory(0x8000)!=0)
                return fail("paused reset executed display instructions");
        }
        armPtm(m.systemBoard());
        std::this_thread::sleep_for(50ms);
        if(m.systemBoard().ptmIrqLevel() || m.displayCpuPc()!=0xc000 ||
           m.displayMemory(0x8000)!=0)
            return fail("paused reset advanced guest time");
        m.resumeRealtimePtm();
        if(!eventually([&]{return m.systemBoard().ptmIrqLevel();}))
            return fail("reset PTM failed to resume");
        m.resumeDisplayCpu();
        if(!eventually([&]{auto lock=m.lockDisplay();return m.displayMemory(0x8000)!=0;}))
            return fail("reset display failed to resume");
    }
    // No main CPU execution and no virtual-time advances: both event
    // sources must make progress independently of the frontend.
    Machine machine;
    DisplaySubsystem::RomImage rom{};
    // LDS #$9F60; CLR $8002; LDA #1; STA $AFE0; SYNC; BRA SYNC.
    const BYTE init[]={0x10,0xce,0x9f,0x60,0x7f,0x80,2,
                       0x86,1,0xb7,0xaf,0xe0,0x13,0x20,0xfd};
    for(unsigned i=0;i<sizeof(init);++i)rom[0x1000+i]=init[i];
    // NMI: INC $8002; RTI.
    rom[0x1040]=0x7c;rom[0x1041]=0x80;rom[0x1042]=2;rom[0x1043]=0x3b;
    rom[0x4ffc]=0xc0;rom[0x4ffd]=0x40;
    rom[0x4ffe]=0xc0;rom[0x4fff]=0;
    machine.loadDisplayRom(rom);
    machine.setDisplayCpuClockHz(2000000);
    auto& board=machine.systemBoard();

    // Alternate source startup/shutdown order and CPU type. This also
    // exercises observer removal/reinstallation on the last-source stop.
    for(unsigned iteration=0;iteration<6;++iteration) {
        machine.setDisplayCpu6309Enabled((iteration&1)!=0);
        machine.reset();
        if(iteration&1) {
            machine.startDisplayCpu();
            machine.startRealtimePtm();
        } else {
            machine.startRealtimePtm();
            machine.startDisplayCpu();
        }
        armPtm(board);
        if(!eventually([&]{return board.ptmIrqLevel() && nmiCount(machine)>=2;}))
            return fail("simultaneous PTM/NMI progress");

        // Stop only the display clock. A newly armed PTM must still fire.
        machine.pauseDisplayCpu();
        const auto held=nmiCount(machine);
        armPtm(board);
        if(!eventually([&]{return board.ptmIrqLevel();}))
            return fail("PTM while display paused");
        if(nmiCount(machine)!=held)return fail("NMI while display paused");

        // Both paused: no expiry from wall time or guest time, including
        // PTM register reads. Arm while paused to avoid boundary races.
        machine.pauseRealtimePtm();
        armPtm(board);
        std::this_thread::sleep_for(60ms);
        BYTE status=0;
        board.readIo(0xfd39,status);
        if((status&2) || board.ptmIrqLevel() || nmiCount(machine)!=held)
            return fail("both sources paused");

        machine.resumeDisplayCpu();
        if(!eventually([&]{return nmiCount(machine)!=held;}))
            return fail("NMI after resume with PTM paused");
        board.readIo(0xfd39,status);
        if((status&2) || board.ptmIrqLevel())return fail("PTM advanced while paused");
        machine.resumeRealtimePtm();
        if(!eventually([&]{return board.ptmIrqLevel();}))
            return fail("PTM after resume");

        // Reset with both sources active. PTM IRQ and pending state must
        // be cleared, both workers restarted, and new events serviced.
        machine.reset();
        if(!machine.realtimePtmEnabled() || !machine.displayCpuThreadEnabled() ||
           board.ptmIrqLevel())return fail("reset lifecycle");
        armPtm(board);
        if(!eventually([&]{return board.ptmIrqLevel() && nmiCount(machine)>=2;}))
            return fail("post-reset progress");

        if(iteration&1) {
            machine.stopDisplayCpu();
            armPtm(board);
            if(!eventually([&]{return board.ptmIrqLevel();}))
                return fail("PTM after display stop");
            machine.stopRealtimePtm();
        } else {
            machine.stopRealtimePtm();
            const auto before=nmiCount(machine);
            if(!eventually([&]{return nmiCount(machine)!=before;}))
                return fail("NMI after PTM stop");
            machine.stopDisplayCpu();
        }
        if(machine.realtimePtmEnabled() || machine.displayCpuThreadEnabled())
            return fail("last-source stop");
    }
    return 0;
}
