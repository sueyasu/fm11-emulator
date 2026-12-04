#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "MainZ80Board.h"
#include "RealtimeCpuPacer.h"

#include <stdexcept>
#include <limits>
#include <thread>
#include <chrono>
#include <cmath>

Machine::Machine()
{
    // Main-board FD05 writes come from any CPU card's I/O path.
    // The currently executing instruction retains its local CPU pointer;
    // the cached selection is used starting with the next instruction.
    mainBoard_->setCpuSelectionObserver([this](bool optional) {
        if(fd05SelectionEnabled_ && hasPrimaryBoard_ && hasOptionalBoard_)
            selectActiveBoard(optional?optionalBoardIndex_:primaryBoardIndex_);
    });
}

void Machine::setDisplayCpuSpeedMultiplier(unsigned multiplier,unsigned limit)
{
    if(displayWorker_)
        throw std::logic_error("stop display CPU worker before changing multiplier");
    if(multiplier>100 || limit>100)
        throw std::invalid_argument("display CPU speed multiplier and limit must be 0..100");
    displayCpuSpeedMultiplier_=multiplier;
    displayCpuSpeedLimit_=limit;
}

void Machine::startDisplayCpu(bool paused)
{
    if(displayWorker_ || !displayCpuClockHz_)return;
    const auto workerClockHz=displayCpuClockHz_;
    const auto multiplier=displayCpuEffectiveSpeed();
    const auto romIdlePc=mainBoard_->displaySubsystem().compatibleIdlePc();
    const auto idlePc=displayIdleMode_==DisplayIdleDetector::Mode::Off?0:romIdlePc;
    const bool heuristic=displayIdleMode_==DisplayIdleDetector::Mode::Heuristic &&
                         !romIdlePc && !displayBreakProbe_;
    const bool diagnose=(displayIdleDiagnostics_ || heuristic) && !romIdlePc;
    displayIdleDetector_=DisplayIdleDetector{};
    mainBoard_->displayCpu().enableIdleTrace(diagnose);
    auto worker=std::make_unique<WorkerGroup>();
    if(paused)worker->pause();
    using Clock=std::chrono::steady_clock;
    displayThreadActive_.store(true,std::memory_order_release);
    mainBoard_->setDisplayWakeObserver([wake=worker.get()] {wake->notify();});
    try {
        worker->start("fm11-subcpu",[this,wake=worker.get(),workerClockHz,idlePc,diagnose,heuristic,
                       last=Clock::now(),pacer=RealtimeCpuPacer(multiplier),
                       generation=displayResumeGeneration_.load(),
                       idleSeen=false,idleGeneration=std::uint64_t{0},
                       idleInterruptActivity=std::uint64_t{0},
                       traceShared=std::uint64_t{0},traceWake=std::uint64_t{0},
                       traceVideo=std::uint64_t{0},traceInterrupt=std::uint64_t{0}]() mutable {
            // Snapshot event generation before checking the guest state to
            // prevent a write arriving just before the wait being lost.
            const auto observed=wake->wakeGeneration();
            auto waitObserved=observed;
            const auto currentGeneration=displayResumeGeneration_.load(std::memory_order_acquire);
            const auto now=Clock::now();
            if(generation!=currentGeneration) {
                generation=currentGeneration;
                idleSeen=false;
                if(diagnose) {auto guard=mainBoard_->lockDisplay();displayIdleDetector_.invalidate();}
                pacer.reset();
                last=now;
            }
            // The independent pacer uses the physical clock and resolved
            // multiplier (including zero for unrestricted execution).
            pacer.addElapsed(std::chrono::duration_cast<std::chrono::nanoseconds>(now-last));
            last=now;
            // Keep display-bus ownership bounded while avoiding one mutex
            // acquisition per emulated sub-CPU instruction.
            bool halted=false;
            bool debuggerHalt=false;
            bool heuristicPark=false;
            std::chrono::microseconds heuristicDelay{100};
            for(unsigned i=0;i<8192 && pacer.ready() && !halted;) {
                auto guard=mainBoard_->lockDisplay();
                for(unsigned slice=0;slice<16 && i<8192 && pacer.ready();++slice,++i) {
                    if(displayBreakProbe_ &&
                       !displayBreakProbe_(mainBoard_->displayCpu().pc())) {
                        pacer.reset();
                        halted=true;
                        debuggerHalt=true;
                        break;
                    }
                    if(idlePc && mainBoard_->displayCpu().pc()==idlePc) {
                        const auto event=wake->wakeGeneration();
                        const auto& display=mainBoard_->displaySubsystem();
                        const auto& cpu=mainBoard_->displayCpu();
                        const auto interrupts=cpu.interruptActivity();
                        // A return from NMI/FIRQ to idle_wait is NOT a
                        // completed foreground scan. Invalidate the scan
                        // whenever interrupt dispatch has occurred, even
                        // if its wake generation was already observed.
                        // Pending NMI also has to be delivered before
                        // parking; its handler can produce timer/key work.
                        if(idleSeen && idleGeneration==event &&
                           idleInterruptActivity==interrupts &&
                           !cpu.nmiPending() &&
                           !display.haltRequested() && !display.fd05Status() &&
                           !display.peekMemory(0x9f82) &&
                           !display.subIrqPending() && !display.subFirqPending()) {
                            idleSeen=false; // always rescan after waking
                            waitObserved=event;
                            pacer.reset();
                            halted=true;
                            break;
                        }
                        idleSeen=true;
                        idleGeneration=event;
                        idleInterruptActivity=interrupts;
                    }
                    auto& cpu=mainBoard_->displayCpu();
                    if(diagnose)cpu.beginIdleTrace();
                    if(!cpu.executeOne()) {
                        if(diagnose)displayIdleDetector_.invalidate();
                        idleSeen=false;
                        pacer.reset();
                        halted=true;
                        break;
                    }
                    if(diagnose) {
                        const auto& d=mainBoard_->displaySubsystem();
                        const auto shared=d.sharedWriteRevision();
                        const auto video=d.videoRevision();
                        const auto interrupts=cpu.interruptActivity();
                        const auto event=wake->wakeGeneration();
                        const bool changed=shared!=traceShared || video!=traceVideo ||
                            interrupts!=traceInterrupt || event!=traceWake;
                        traceShared=shared;traceVideo=video;
                        traceInterrupt=interrupts;traceWake=event;
                        const auto& r=cpu.registers();
                        DisplayIdleDetector::State state;
                        state.registers={{r.pc,r.d(),r.w(),r.x,r.y,
                            r.u,r.s,r.v,r.cc,r.dp,r.md,static_cast<WORD>(cpu.waitState()),0}};
                        state.reads=cpu.idleTraceReads();
                        const bool eligible=cpu.atBoundary() && r.pc>=0xb000 && !d.haltRequested() &&
                            !d.busyStatus() && !d.fd05Status() && !d.nmiMask() &&
                            !cpu.nmiPending() && !d.subIrqPending() && !d.subFirqPending() &&
                            cpu.waitState()==Cpu6x09::WaitState::Running;
                        displayIdleDetector_.observe(state,eligible,cpu.idleTraceUnsafe(),changed);
                    }
                    const auto cycles=cpu.lastCycles();
                    pacer.consume(cycles?cycles:1,workerClockHz);
                    if(heuristic && displayIdleDetector_.canPark()) {
                        // Use the generation sampled by the detector, not a
                        // newer generation that could swallow a mailbox/NMI wake.
                        waitObserved=traceWake;
                        heuristicDelay=displayIdleDetector_.parkDelay();
                        heuristicPark=true;
                        halted=true;
                        pacer.reset();
                        break;
                    }
                }
            }
            if(heuristicPark) {
                // The display bus is unlocked before sleeping. No virtual
                // cycles are invented and no pacing credit accrues in sleep.
                const auto begin=Clock::now();
                wake->waitFor(heuristicDelay,waitObserved);
                const auto end=Clock::now();
                const bool event=wake->wakeGeneration()!=waitObserved;
                {
                    auto guard=mainBoard_->lockDisplay();
                    displayIdleDetector_.finishPark(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(end-begin),
                        event,end-begin>=heuristicDelay);
                }
                last=Clock::now();
            } else if(halted) {
                // FD05, mailbox writes, FD04 ACK and periodic NMI
                // publish state before notifying. Keep a slow fallback
                // for direct external device stimuli;
                // debugger probes retain their original short retry time.
                wake->waitFor(debuggerHalt?std::chrono::microseconds(200)
                                          :std::chrono::milliseconds(20),waitObserved);
                // Discard the entire time spent parked, not just credit
                // accumulated before the wait.
                last=Clock::now();
            } else if(!pacer.ready()) {
                wake->waitFor(std::max(pacer.delay(),std::chrono::nanoseconds(25000)),observed);
            } else {
                // Hit the bounded 8192-instruction batch while budget remains.
                std::this_thread::yield();
            }
        });
        if(!paused)setRealtimeNmi(true);
        displayWorker_=std::move(worker);
        displayPaused_=paused;
    }catch(...) {
        mainBoard_->setDisplayWakeObserver({});
        worker->stop();
        displayThreadActive_.store(false,std::memory_order_release);
        throw;
    }
}

void Machine::stopDisplayCpu() noexcept
{
    if(displayWorker_) {
        mainBoard_->setDisplayWakeObserver({});
        displayWorker_->stop();
        displayWorker_.reset();
    }
    mainBoard_->displayCpu().enableIdleTrace(false);
    setRealtimeNmi(false);
    stopRealtimeWorkerIfIdle();
    displayThreadActive_.store(false,std::memory_order_release);
    displayPaused_=false;
}

void Machine::pauseDisplayCpu()
{
    if(!displayWorker_ || displayPaused_)return;
    displayWorker_->pause();
    setRealtimeNmi(false);
    displayPaused_=true;
}

void Machine::resumeDisplayCpu()
{
    if(!displayWorker_ || !displayPaused_)return;
    displayResumeGeneration_.fetch_add(1,std::memory_order_release);
    setRealtimeNmi(true);
    displayWorker_->resume();
    displayPaused_=false;
}

// Control APIs belong to the frontend thread. Source changes serialize
// with each finite timer step. Never acquire the display bus here.
void Machine::ensureRealtimeWorker()
{
    if(realtimeWorker_)return;
    auto worker=std::make_unique<WorkerGroup>();
    using Clock=std::chrono::steady_clock;
    // Keep the callback installed only while the worker is alive.
    // MainBoard serializes installation/removal with guest PTM writes.
    mainBoard_->setPtmWakeObserver([wake=worker.get()] {wake->notify();});
    mainBoard_->usartRef().setWakeObserver([wake=worker.get()] {wake->notify();});
    try {
        worker->start("fm11-realtime",[this,wake=worker.get(),serialIrqs=BYTE{0}]() mutable {
            const auto observed=wake->wakeGeneration();
            auto deadline=Clock::time_point::max();
            {
                std::lock_guard<std::mutex> lock(realtimeMutex_);
                if(ptmRunning_ && !ptmPaused_)
                    deadline=mainBoard_->nextRealtimePtmDeadline();
                if(serialRunning_ && !serialPaused_) {
                    deadline=std::min(deadline,mainBoard_->usartRef().nextRealtimeDeadline());
                    const auto irq=mainBoard_->usartRef().irqSources();
                    if(irq!=serialIrqs) {
                        serialIrqs=irq;
                        mainBoard_->notifyMainWake();
                    }
                }
                if(disksRunning_ && !disksPaused_) {
                    auto bus=lockMainBus();
                    {
                        const auto& fdc=mainBoard_->floppyRef();
                        const auto& hdd=mainBoard_->hddRef();
                        const bool active=fdc.nextDiskEventNanoseconds()!=UINT64_MAX ||
                                          hdd.nextEventNanoseconds()!=UINT64_MAX;
                        if(active || diskWorkPending_) {
                            advanceRealtimeDisksLocked();
                            if(active)mainBoard_->notifyMainWake();
                        }
                        // Idle rotation is caught up at the next CPU boundary
                        // or external command. No disk-only idle deadline.
                        const auto next=fdc.nextDiskEventNanoseconds();
                        const auto hd=hdd.nextEventNanoseconds();
                        if(next!=UINT64_MAX || hd!=UINT64_MAX) {
                            // Retain the active-transfer coalescing bounds.
                            auto ns=1000000.0;
                            if(next!=UINT64_MAX)ns=std::min(ns,next/floppySpeed_);
                            if(hd!=UINT64_MAX)ns=std::min(ns,hd/hddSpeed_);
                            deadline=std::min(deadline,disksLast_+
                                std::chrono::nanoseconds(static_cast<std::uint64_t>(
                                    std::max(100000.0,ns))));
                        }
                    }
                }
                if(nmiRunning_) {
                    const auto now=Clock::now();
                    const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(
                        now-nmiLast_).count();
                    if(elapsed>0) {
                        // Retain sub-nanosecond remainder if the host clock
                        // is finer than nanoseconds.
                        nmiLast_+=std::chrono::duration_cast<Clock::duration>(
                            std::chrono::nanoseconds(elapsed));
                        mainBoard_->advanceDisplayNmiTime(
                            static_cast<std::uint64_t>(elapsed));
                    }
                    const auto next=nmiLast_+std::chrono::ceil<Clock::duration>(
                        std::chrono::nanoseconds(
                            mainBoard_->displayCpu().nextNmiEventNanoseconds()));
                    deadline=std::min(deadline,next);
                }
            }
            wake->waitUntil(deadline,observed);
        });
    } catch(...) {
        mainBoard_->setPtmWakeObserver({});
        mainBoard_->usartRef().setWakeObserver({});
        worker->stop();
        throw;
    }
    realtimeWorker_=std::move(worker);
}

void Machine::stopRealtimeWorkerIfIdle() noexcept
{
    // Control thread only, outside realtimeMutex_. A paused display
    // worker retains its timer worker for resume.
    if(!ptmRunning_ && !displayWorker_ && !nmiRunning_ && !serialRunning_ && !disksRunning_ && realtimeWorker_) {
        mainBoard_->setPtmWakeObserver({});
        mainBoard_->usartRef().setWakeObserver({});
        realtimeWorker_->stop();
        realtimeWorker_.reset();
    }
}

void Machine::startRealtimeDisks(double floppySpeed,double hddSpeed,bool paused)
{
    if(!std::isfinite(floppySpeed) || !std::isfinite(hddSpeed) ||
       floppySpeed<0.1 || floppySpeed>100 || hddSpeed<0.1 || hddSpeed>100)
        throw std::invalid_argument("disk speed must be 0.1..100");
    if(disksRunning_)return;
    ensureRealtimeWorker();
    {
        std::lock_guard<std::mutex> lock(realtimeMutex_);
        auto bus=lockMainBus();
        floppySpeed_=floppySpeed;hddSpeed_=hddSpeed;
        floppyRealtimeFraction_=hddRealtimeFraction_=0;
        disksLast_=std::chrono::steady_clock::now();
        disksRunning_=true;disksPaused_=paused;
        diskWorkPending_=true; // include commands already armed at startup
        auto before=[this] {
            // Active commands were caught up at the instruction boundary;
            // idle commands must establish their own time origin.
            if(!executingMainInstruction_ || !diskWorkPending_)
                advanceRealtimeDisksLocked();
        };
        auto wake=[this] {
            diskWorkPending_=true;
            realtimeWorker_->notify();
        };
        mainBoard_->setDiskAccessObserver([this] {
            if(!diskWorkPending_ || !executingMainInstruction_)
                advanceRealtimeDisksLocked();
        });
        mainBoard_->floppyRef().setRealtimeCommandObservers(before,wake);
        mainBoard_->hddRef().setRealtimeCommandObservers(before,wake);
    }
    realtimeWorker_->notify();
}

void Machine::stopRealtimeDisks() noexcept
{
    {
        std::lock_guard<std::mutex> lock(realtimeMutex_);
        auto bus=lockMainBus();
        mainBoard_->setDiskAccessObserver({});
        diskWorkPending_=false;
        mainBoard_->floppyRef().setRealtimeCommandObservers({},{});
        mainBoard_->hddRef().setRealtimeCommandObservers({},{});
        disksRunning_=false;disksPaused_=false;
    }
    if(realtimeWorker_)realtimeWorker_->notify();
    stopRealtimeWorkerIfIdle();
}

void Machine::pauseRealtimeDisks()
{
    std::lock_guard<std::mutex> lock(realtimeMutex_);
    auto bus=lockMainBus();
    if(!disksRunning_ || disksPaused_)return;
    advanceRealtimeDisksLocked();
    disksPaused_=true;
    realtimeWorker_->notify();
}

void Machine::resumeRealtimeDisks()
{
    std::lock_guard<std::mutex> lock(realtimeMutex_);
    auto bus=lockMainBus();
    if(!disksRunning_ || !disksPaused_)return;
    disksLast_=std::chrono::steady_clock::now();
    disksPaused_=false;
    realtimeWorker_->notify();
}

bool Machine::floppyPioWaiting() const
{
    // The original 6809 IPL uses PIO. Host jitter must not turn a
    // correctly serviced DRQ into LOST DATA before the CPU can run.
    if(activeExecution_.kind!=ExecutionKind::Main6809)return false;
    const auto& fdc=mainBoard_->floppyRef();
    for(unsigned ch=0;ch<2;++ch)
        if(activeExecution_.main6809->floppyPioSelected(ch) &&
           fdc.typeIIByteReady(ch))return true;
    return false;
}

void Machine::publishDiskIrqs()
{
    const auto& fdc=mainBoard_->floppyRef();
    const auto& hdd=mainBoard_->hddRef();
    for(auto* cpu:main6809Boards_) {
        cpu->syncTimedDiskIrqs(
            hdd.timingEnabled(),hdd.irqPending(),
            fdc.seekTimingEnabled() && fdc.seekComplete(0,fdc.registerValue(0x1d)&3),
            fdc.seekTimingEnabled() && fdc.seekComplete(1,fdc.registerValue(0x35)&3));
    }
    // 8088 PIC edge capture remains on the main CPU owner.
}

void Machine::advanceRealtimeDisksLocked()
{
    if(!disksRunning_ || disksPaused_ || advancingRealtimeDisks_)return;
    // A multi-sector continuation may arm the next command from inside
    // this catch-up. It must not recursively advance wall time.
    struct Guard {bool& flag; explicit Guard(bool& f):flag(f){flag=true;}
                  ~Guard(){flag=false;}} guard(advancingRealtimeDisks_);
    const auto now=std::chrono::steady_clock::now();
    const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(now-disksLast_).count();
    if(ns<=0)return;
    disksLast_+=std::chrono::duration_cast<std::chrono::steady_clock::duration>(
        std::chrono::nanoseconds(ns));
    const auto scaled=[ns](double speed,double& fraction) {
        const auto value=ns*speed+fraction;
        const auto whole=static_cast<std::uint64_t>(value);
        fraction=value-whole;
        return whole;
    };
    // Preserve each DMA DRQ edge even when several bytes are due.
    // For real-time PIO only, hold a pending DRQ until the guest reads
    // it; discard host scheduling debt instead of inventing overruns.
    advanceTimedFloppyNanoseconds(scaled(floppySpeed_,floppyRealtimeFraction_),true);
    mainBoard_->hddRef().advanceNanoseconds(scaled(hddSpeed_,hddRealtimeFraction_));
    publishDiskIrqs();
    diskWorkPending_=mainBoard_->floppyRef().nextDiskEventNanoseconds()!=UINT64_MAX ||
                     mainBoard_->hddRef().nextEventNanoseconds()!=UINT64_MAX;
}

void Machine::startRealtimeSerial(bool paused)
{
    if(serialRunning_)return;
    ensureRealtimeWorker();
    {
        std::lock_guard<std::mutex> lock(realtimeMutex_);
        mainBoard_->usartRef().startRealtime(paused);
        serialRunning_=true;serialPaused_=paused;
    }
    realtimeWorker_->notify();
}

void Machine::stopRealtimeSerial() noexcept
{
    {
        std::lock_guard<std::mutex> lock(realtimeMutex_);
        mainBoard_->usartRef().stopRealtime();
        serialRunning_=false;serialPaused_=false;
    }
    if(realtimeWorker_)realtimeWorker_->notify();
    stopRealtimeWorkerIfIdle();
}

void Machine::pauseRealtimeSerial()
{
    std::lock_guard<std::mutex> lock(realtimeMutex_);
    if(!serialRunning_ || serialPaused_)return;
    mainBoard_->usartRef().pauseRealtime();
    serialPaused_=true;
    realtimeWorker_->notify();
}

void Machine::resumeRealtimeSerial()
{
    std::lock_guard<std::mutex> lock(realtimeMutex_);
    if(!serialRunning_ || !serialPaused_)return;
    mainBoard_->usartRef().resumeRealtime();
    serialPaused_=false;
    realtimeWorker_->notify();
}

void Machine::setRealtimeNmi(bool enabled)
{
    if(enabled)ensureRealtimeWorker();
    {
        std::lock_guard<std::mutex> lock(realtimeMutex_);
        if(nmiRunning_==enabled)return;
        const auto now=std::chrono::steady_clock::now();
        if(enabled)nmiLast_=now;
        else {
            // Account for the fraction of a period before suspension,
            // not the time spent in a debugger pause.
            const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(
                now-nmiLast_).count();
            if(ns>0)mainBoard_->advanceDisplayNmiTime(
                static_cast<std::uint64_t>(ns));
        }
        nmiRunning_=enabled;
    }
    if(realtimeWorker_)realtimeWorker_->notify();
}

void Machine::startRealtimePtm(bool paused)
{
    if(ptmRunning_)return;
    ensureRealtimeWorker();
    {
        std::lock_guard<std::mutex> lock(realtimeMutex_);
        mainBoard_->startRealtimePtm(paused);
        ptmRunning_=true;
        ptmPaused_=paused;
    }
    realtimeWorker_->notify();
}

void Machine::stopRealtimePtm() noexcept
{
    {
        std::lock_guard<std::mutex> lock(realtimeMutex_);
        ptmRunning_=false;
        ptmPaused_=false;
        mainBoard_->stopRealtimePtm();
    }
    if(realtimeWorker_)realtimeWorker_->notify();
    stopRealtimeWorkerIfIdle();
}

void Machine::pauseRealtimePtm()
{
    {
        std::lock_guard<std::mutex> lock(realtimeMutex_);
        if(!ptmRunning_ || ptmPaused_)return;
        mainBoard_->pauseRealtimePtm();
        ptmPaused_=true;
    }
    if(realtimeWorker_)realtimeWorker_->notify();
}

void Machine::resumeRealtimePtm()
{
    {
        std::lock_guard<std::mutex> lock(realtimeMutex_);
        if(!ptmRunning_ || !ptmPaused_)return;
        mainBoard_->rebaseRealtimePtm();
        ptmPaused_=false;
    }
    if(realtimeWorker_)realtimeWorker_->notify();
}

std::size_t Machine::addBoard(std::unique_ptr<CpuBoard> board)
{
    if (!board)
        throw std::invalid_argument("board must not be null");

    // The first memory-bearing card donates its backing (including any
    // preloaded test program). All later cards use the same physical RAM.
    // CPU ROM, on-card SRAM, MMU, PIC and DMA state remain card-local.
    auto attachRam=[this](auto& card) {
        if(!physicalMemory_) {
            physicalMemory_=card.physicalMemory();
            if(!ramSizeExplicit_)ramKiB_=card.ramKiB();
        }
        card.setPhysicalMemory(physicalMemory_);
        card.setRamKiB(ramKiB_);
    };
    if(auto* cpu6809=dynamic_cast<Main6809Board*>(board.get())) {
        attachRam(*cpu6809);
        cpu6809->setMainBoard(mainBoard_);
        cpu6809->setExternalClocking(true);
    }
    if(auto* cpu8088=dynamic_cast<Main8088Board*>(board.get())) {
        attachRam(cpu8088->bus());
        cpu8088->bus().setMainBoard(mainBoard_);
    }
    if(auto* cpuZ80=dynamic_cast<MainZ80Board*>(board.get())) {
        attachRam(*cpuZ80);
        cpuZ80->setMainBoard(mainBoard_);
    }
    boards_.push_back(std::move(board));
    const auto index=boards_.size()-1;
    CpuBoard* raw=boards_[index].get();
    ExecutionSlot slot;
    slot.board=raw;
    slot.core=&raw->cpu();
    slot.type=slot.core->type();
    if(auto* cpu6809=dynamic_cast<Main6809Board*>(raw)) {
        slot.kind=ExecutionKind::Main6809;
        slot.main6809=cpu6809;
        main6809Boards_.push_back(cpu6809);
    } else if(auto* cpu8088=dynamic_cast<Main8088Board*>(raw)) {
        slot.kind=ExecutionKind::Main8088;
        slot.main8088=cpu8088;
    } else if(dynamic_cast<MainZ80Board*>(raw)) {
        slot.kind=ExecutionKind::MainZ80;
    }
    executionSlots_.push_back(slot);
    if(!fd05WiringExplicit_) {
        // Prefer 6809 as the default master when present; otherwise 8088.
        // Prefer Z80 as the optional card; retain the legacy 6809/8088
        // pair when no Z80 is installed.
        hasPrimaryBoard_=hasOptionalBoard_=false;
        std::size_t first86=boards_.size(),firstZ80=boards_.size();
        for(std::size_t n=0;n<executionSlots_.size();++n) {
            const auto kind=executionSlots_[n].kind;
            if(kind==ExecutionKind::Main6809 && !hasPrimaryBoard_) {
                primaryBoardIndex_=n;
                hasPrimaryBoard_=true;
            }
            if(kind==ExecutionKind::Main8088 && first86==boards_.size())first86=n;
            if(kind==ExecutionKind::MainZ80 && firstZ80==boards_.size())firstZ80=n;
        }
        if(!hasPrimaryBoard_ && first86<boards_.size()) {
            primaryBoardIndex_=first86;
            hasPrimaryBoard_=true;
        }
        if(firstZ80<boards_.size()) {
            optionalBoardIndex_=firstZ80;
            hasOptionalBoard_=true;
        } else if(first86<boards_.size() && primaryBoardIndex_!=first86) {
            optionalBoardIndex_=first86;
            hasOptionalBoard_=true;
        }
    }
    updateZ80MasterMapping();
    // Adding a board can relocate executionSlots_; always refresh the
    // current value, even if automatic FD05 selection is disabled.
    if(fd05SelectionEnabled_ && hasPrimaryBoard_ && hasOptionalBoard_)
        synchronizeFd05Selection();
    else selectActiveBoard(active_board_);
    return index;
}

std::size_t Machine::boardCount() const
{
    return boards_.size();
}

CpuBoard& Machine::board(std::size_t index)
{
    return *boards_.at(index);
}

const CpuBoard& Machine::board(std::size_t index) const
{
    return *boards_.at(index);
}

void Machine::setActiveBoard(std::size_t index)
{
    if (index >= boards_.size())
        throw std::out_of_range("active CPU board index out of range");

    selectActiveBoard(index);
    // Explicit selection disables automatic FD05 arbitration. Callers can
    // re-enable it after completing manual setup/debugging.
    fd05SelectionEnabled_=false;
}

void Machine::configureFd05Boards(std::size_t mainIndex,std::size_t optionalIndex)
{
    if(mainIndex>=boards_.size() || optionalIndex>=boards_.size() ||
       mainIndex==optionalIndex)
        throw std::invalid_argument("invalid CPU selection wiring");
    primaryBoardIndex_=mainIndex;
    optionalBoardIndex_=optionalIndex;
    hasPrimaryBoard_=hasOptionalBoard_=true;
    fd05WiringExplicit_=true;
    updateZ80MasterMapping();
    if(fd05SelectionEnabled_)synchronizeFd05Selection();
}

void Machine::updateZ80MasterMapping()
{
    const bool master8088=hasPrimaryBoard_ &&
        executionSlots_[primaryBoardIndex_].kind==ExecutionKind::Main8088;
    for(auto& board:boards_)
        if(auto* z=dynamic_cast<MainZ80Board*>(board.get()))
            z->set8088Master(master8088);
}

void Machine::setRamKiB(std::size_t kib)
{
    if(kib<128 || kib>1024 || kib%128!=0)
        throw std::invalid_argument("FM-11 installed RAM must be 128..1024 KiB in 128 KiB steps");
    ramKiB_=kib;
    ramSizeExplicit_=true;
    for(auto& board:boards_) {
        if(auto* m=dynamic_cast<Main6809Board*>(board.get()))m->setRamKiB(kib);
        if(auto* m=dynamic_cast<Main8088Board*>(board.get()))m->bus().setRamKiB(kib);
        if(auto* m=dynamic_cast<MainZ80Board*>(board.get()))m->setRamKiB(kib);
    }
}

void Machine::enableFd05Selection(bool enabled)
{
    fd05SelectionEnabled_=enabled;
    if(enabled)synchronizeFd05Selection();
}

void Machine::selectActiveBoard(std::size_t index)
{
    active_board_=index;
    activeExecution_=executionSlots_[index];
    mainBoard_->notifyMainWake();
}

void Machine::synchronizeFd05Selection()
{
    if(!fd05SelectionEnabled_ || !hasPrimaryBoard_ || !hasOptionalBoard_)return;
    selectActiveBoard(mainBoard_->optionalCpuRequested()
        ?optionalBoardIndex_:primaryBoardIndex_);
}

CpuBoard* Machine::activeBoard()
{
    return activeExecution_.board;
}

const CpuBoard* Machine::activeBoard() const
{
    return activeExecution_.board;
}

void Machine::reset()
{
    const bool wasRealtime=ptmRunning_;
    const bool wasSerial=serialRunning_;
    const bool wasDisks=disksRunning_;
    const bool ptmWasPaused=ptmPaused_, serialWasPaused=serialPaused_;
    const bool disksWerePaused=disksPaused_, displayWasPaused=displayPaused_;
    if(wasDisks)stopRealtimeDisks();
    if(wasSerial)stopRealtimeSerial();
    const bool hadDisplayWorker=bool(displayWorker_);
    if(hadDisplayWorker)stopDisplayCpu();
    if(wasRealtime)stopRealtimePtm();
    mainBoard_->reset();
    for (auto& board : boards_)
        board->reset();
    lastExecutionCycles_=0;
    serialNanosecondFraction_=0;
    serialFractionHz_=0;
    floppyFraction_=floppyClockHz_=0;
    hddFraction_=hddClockHz_=0;
    deterministicDisplay_.reset();
    synchronizeFd05Selection();
    // Recreate every source without advancing guest time. Only after all
    // sources are ready restore their independently saved run states.
    if(wasRealtime)startRealtimePtm(true);
    if(wasSerial)startRealtimeSerial(true);
    if(wasDisks)startRealtimeDisks(floppySpeed_,hddSpeed_,true);
    if(hadDisplayWorker)startDisplayCpu(true);
    if(wasRealtime && !ptmWasPaused)resumeRealtimePtm();
    if(wasSerial && !serialWasPaused)resumeRealtimeSerial();
    if(wasDisks && !disksWerePaused)resumeRealtimeDisks();
    if(hadDisplayWorker && !displayWasPaused)resumeDisplayCpu();
}

void Machine::advanceTimeNanoseconds(std::uint64_t nanoseconds)
{
    mainBoard_->advanceTimeNanoseconds(nanoseconds);
    auto bus=lockMainBus();
    if(!disksRunning_) {
        advanceTimedFloppyNanoseconds(nanoseconds);
        mainBoard_->hddRef().advanceNanoseconds(nanoseconds);
        publishDiskIrqs();
    }
    mainBoard_->usartRef().advanceNanoseconds(nanoseconds);
    publishSerialIrq();
    if(!displayCpuThreadEnabled())deterministicDisplay_.advanceTime(nanoseconds);
    // The 6809 IRQ aggregator is still implemented in its CPU adapter.
    // Synchronize it with the main-board PTM after independent time advance.
    for(auto& board:boards_)
        if(auto* cpu6809=dynamic_cast<Main6809Board*>(board.get()))
            cpu6809->syncPtmIrq();
}

void Machine::setSerialClockBaud(unsigned baud)
{
    // The UART is a shared system-board device; resetting the machine
    // preserves its externally selected baud rate.
    mainBoard_->usartRef().setBaudRate(baud);
    serialNanosecondFraction_=0;
    serialFractionHz_=0;
    publishSerialIrq();
}

void Machine::publishSerialIrq()
{
    for(auto* board:main6809Boards_)
        board->syncSerialIrq();
    // The optional 8088 PIC samples a new rising IRQ4 edge before the
    // next instruction. Do not sample it a second time here.
}

void Machine::advanceSerialCpuCycles(std::uint64_t cycles,std::uint64_t hz)
{
    if(serialRunning_ || !cycles || !hz || !mainBoard_->usartRef().hasClock())return;
    if(!mainBoard_->usartRef().baudRate())return;
    // Clock conversion is independent from the PTM worker and display
    // scheduler. Carry sub-nanosecond remainders to avoid drift.
    if(serialFractionHz_!=hz) {
        serialNanosecondFraction_=0;
        serialFractionHz_=hz;
    }
    constexpr std::uint64_t billion=1000000000ULL;
    const auto whole=cycles/hz;
    const auto rem=cycles%hz;
    const auto numerator=rem*billion+serialNanosecondFraction_;
    const auto nanos=whole*billion+numerator/hz;
    serialNanosecondFraction_=numerator%hz;
    mainBoard_->usartRef().advanceNanoseconds(nanos);
    publishSerialIrq();
}

void Machine::advanceHddCpuCycles(std::uint64_t cycles,std::uint64_t hz)
{
    if(disksRunning_ || !cycles || !hz)return;
    auto& hdd=mainBoard_->hddRef();
    if(!hdd.timingEnabled())return;
    if(hddClockHz_!=hz){hddClockHz_=hz;hddFraction_=0;}
    constexpr std::uint64_t billion=1000000000ULL;
    const auto rem=(cycles%hz)*billion+hddFraction_;
    hdd.advanceNanoseconds((cycles/hz)*billion+rem/hz);
    hddFraction_=rem%hz;
    for(auto* cpu:main6809Boards_)
        cpu->setExtendedIrqSource(0x04,hdd.irqPending());
}

void Machine::advanceFloppyCpuCycles(std::uint64_t cycles,std::uint64_t hz)
{
    if(disksRunning_ || !cycles || !hz)return;
    auto& fdc=mainBoard_->floppyRef();
    if(!fdc.seekTimingEnabled())return;
    if(floppyClockHz_!=hz){floppyClockHz_=hz;floppyFraction_=0;}
    constexpr std::uint64_t billion=1000000000ULL;
    const auto n=(cycles%hz)*billion+floppyFraction_;
    advanceTimedFloppyNanoseconds((cycles/hz)*billion+n/hz);
    floppyFraction_=n%hz;
    for(auto* cpu:main6809Boards_) {
        if(fdc.seekComplete(0,fdc.registerValue(0x1d)&3))
                cpu->setMainIrqSource(0x08,true);
        if(fdc.seekComplete(1,fdc.registerValue(0x35)&3))
                cpu->setExtendedIrqSource(0x40,true);
    }
}

void Machine::advanceTimedFloppyNanoseconds(std::uint64_t ns,bool protectPio)
{
    auto& fdc=mainBoard_->floppyRef();
    if(!fdc.seekTimingEnabled() || !ns)return;
    // Hardware DMA is independent of the CPU instruction boundary.
    // Split a long instruction's virtual time at each FDC DRQ/command
    // edge, so a slow CPU instruction cannot create fictitious Lost Data.
    while(ns) {
        if(protectPio && floppyPioWaiting())break;
        if(fdc.nextTypeIIEventNanoseconds()==0 ||
           fdc.trackByteReady(0) || fdc.trackByteReady(1))
            serviceTimedFloppy();
        if(protectPio && floppyPioWaiting())break;
        const auto next=fdc.nextTypeIIEventNanoseconds();
        const auto step=next==UINT64_MAX?ns:
                        std::min(ns,std::max<std::uint64_t>(1,next));
        fdc.advanceSeekNanoseconds(step);
        serviceTimedFloppy();
        ns-=step;
    }
}

void Machine::serviceTimedFloppy()
{
    auto& fdc=mainBoard_->floppyRef();
    if(!fdc.typeIIReady() && !fdc.typeIIByteReady(0) &&
       !fdc.typeIIByteReady(1) &&
       !fdc.trackByteReady(0) && !fdc.trackByteReady(1) &&
       !fdc.trackDone(0) && !fdc.trackDone(1) &&
       !fdc.forceInterruptPending(0) &&
       !fdc.forceInterruptPending(1))return;
    if(activeExecution_.kind==ExecutionKind::Main6809 &&
       activeExecution_.main6809)
        activeExecution_.main6809->serviceTimedFloppy();
    else if(activeExecution_.kind==ExecutionKind::Main8088 &&
            activeExecution_.main8088)
        activeExecution_.main8088->bus().serviceTimedFloppy();
}

void Machine::set8088ClockHz(std::uint64_t hz)
{
    if(hz==0 || hz>1000000000ULL)
        throw std::invalid_argument("8088/V20 clock must be between 1 and 1e9 Hz");
    clock8088Hz_=hz;
}

void Machine::setZ80ClockHz(std::uint64_t hz)
{
    if(hz==0 || hz>1000000000ULL)
        throw std::invalid_argument("Z80 clock must be between 1 and 1e9 Hz");
    clockZ80Hz_=hz;
}

void Machine::setDisplayCpuClockHz(std::uint64_t hz)
{
    if(displayCpuThreadEnabled())
        throw std::logic_error("stop display CPU worker before changing its clock");
    if(hz>1000000000ULL)
        throw std::invalid_argument("display CPU clock must not exceed 1 GHz");
    displayCpuClockHz_=hz;
    deterministicDisplay_.setClockHz(hz);
}

std::uint64_t Machine::activeCpuClockHz() const
{
    switch(activeExecution_.kind) {
    case ExecutionKind::Main6809:return activeExecution_.main6809->cpuClockHz();
    case ExecutionKind::Main8088:return clock8088Hz_;
    case ExecutionKind::MainZ80:return clockZ80Hz_;
    default:return 0;
    }
}

void Machine::prepareMainCpuInterrupts()
{
    const auto& e=activeExecution_;
    if(e.kind==ExecutionKind::Main6809) {
        e.main6809->syncPtmIrq();
        // FD02 writes and UART register accesses already refresh the
        // aggregate. Only an enabled asynchronous source needs sampling.
        e.main6809->syncEnabledSerialIrq(serialRunning_);
    } else if(e.kind==ExecutionKind::Main8088)
        e.main8088->bus().refreshSystemIrq();
}

bool Machine::mainCpuWaiting()
{
    auto bus=lockMainBus();
    prepareMainCpuInterrupts();
    return mainCpuWaitingLocked();
}

bool Machine::mainCpuWaitingLocked() const
{
    const auto& e=activeExecution_;
    if(!e.core)return true;
    switch(e.kind) {
    case ExecutionKind::Main6809: {
        auto* cpu=e.main6809;
        const auto wait=cpu->cpuWaitState();
        if(wait==Cpu6x09::WaitState::Running)return false;
        const auto cc=dynamic_cast<const Cpu6x09&>(cpu->cpu()).conditionCode();
        const bool irq=cpu->irqPending(), firq=cpu->firqPending();
        if(wait==Cpu6x09::WaitState::Sync)return !irq && !firq;
        return !(irq && !(cc&0x10)) && !(firq && !(cc&0x40));
    }
    case ExecutionKind::Main8088:
        return static_cast<const Main8088Board::Core&>(*e.core).waitingForInterrupt();
    case ExecutionKind::MainZ80:
        // The optional card has no automatic IRQ source in the current
        // bus model; explicit IRQ/NMI and FD05 changes can release HALT.
        return dynamic_cast<const Z80Core&>(*e.core).halted();
    default:return false;
    }
}

bool Machine::executeRealtimeOneLocked()
{
    if(disksRunning_ && diskWorkPending_)advanceRealtimeDisksLocked();
    prepareMainCpuInterrupts();
    if(mainCpuWaitingLocked()) {
        lastExecutionCycles_=0;
        return false;
    }
    executePreparedOne(true);
    return true;
}

void Machine::executeOne(bool ptmIrqSyncedBefore)
{
    auto bus=lockMainBus();
    if(disksRunning_)advanceRealtimeDisksLocked();
    // Preserve deterministic and debugger stepping semantics.
    if(activeExecution_.kind==ExecutionKind::Main8088)
        activeExecution_.main8088->bus().refreshSystemIrq();
    else if(serialRunning_ && activeExecution_.kind==ExecutionKind::Main6809)
        activeExecution_.main6809->syncSerialIrq();
    executePreparedOne(ptmIrqSyncedBefore);
}

void Machine::executePreparedOne(bool ptmIrqSyncedBefore)
{
    const auto execution=activeExecution_;
    if(!execution.core)return;
    // The CPU boundary already caught up disk time. Direct controller
    // calls outside instructions still need the pre-command observer.
    struct InstructionGuard {
        bool& flag;
        explicit InstructionGuard(bool& f):flag(f){flag=true;}
        ~InstructionGuard(){flag=false;}
    };
    {InstructionGuard guard(executingMainInstruction_);
     execution.core->executeOne();}
    lastExecutionCycles_=execution.core->lastExecutionCycles();

    switch(execution.kind) {
    case ExecutionKind::Main6809:
        if(lastExecutionCycles_ && execution.main6809->cpuClockHz()) {
            const auto hz=execution.main6809->cpuClockHz();
            if(!realtimePtmEnabled())
                mainBoard_->advanceCpuCycles(lastExecutionCycles_,hz);
            // Realtime workers own these clocks; do not enter the
            // deterministic helpers just to reject the call.
            if(!serialRunning_ && mainBoard_->usartRef().hasClock())
                advanceSerialCpuCycles(lastExecutionCycles_,hz);
            if(!disksRunning_) {
                if(mainBoard_->floppyRef().seekTimingEnabled())
                    advanceFloppyCpuCycles(lastExecutionCycles_,hz);
                if(mainBoard_->hddRef().timingEnabled())
                    advanceHddCpuCycles(lastExecutionCycles_,hz);
            }
            if(!displayCpuThreadEnabled())
                deterministicDisplay_.advanceCpuCycles(lastExecutionCycles_,hz);
            // SDL samples the real-time PTM immediately before the
            // instruction for correct SYNC/CWAI and IRQ acceptance.
            // Avoid doing the same aggregation twice on that path.
            // Deterministic time advancement still needs post-step sync.
            if(!ptmIrqSyncedBefore || !realtimePtmEnabled())
                execution.main6809->syncPtmIrq();
        }
        break;
    case ExecutionKind::MainZ80:
    case ExecutionKind::Main8088: {
        const auto hz=execution.kind==ExecutionKind::MainZ80
            ?clockZ80Hz_:clock8088Hz_;
        if(lastExecutionCycles_ && hz) {
            if(!realtimePtmEnabled())
                mainBoard_->advanceCpuCycles(lastExecutionCycles_,hz);
            // Realtime workers own these clocks; do not enter the
            // deterministic helpers just to reject the call.
            if(!serialRunning_ && mainBoard_->usartRef().hasClock())
                advanceSerialCpuCycles(lastExecutionCycles_,hz);
            if(!disksRunning_) {
                if(mainBoard_->floppyRef().seekTimingEnabled())
                    advanceFloppyCpuCycles(lastExecutionCycles_,hz);
                if(mainBoard_->hddRef().timingEnabled())
                    advanceHddCpuCycles(lastExecutionCycles_,hz);
            }
            if(!displayCpuThreadEnabled())
                deterministicDisplay_.advanceCpuCycles(lastExecutionCycles_,hz);
            for(auto* cpu6809:main6809Boards_)
                cpu6809->syncPtmIrq();
        }
        break;
    }
    case ExecutionKind::Generic:
        break;
    }
    // FD05 writes synchronously changed activeExecution_ in MainBoard's
    // callback, but the instruction above completed on its original CPU.
}
