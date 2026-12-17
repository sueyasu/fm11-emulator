#pragma once

#include "CpuBoard.h"
#include "MainBoard.h"
#include "RomFiles.h"
#include "DisplayBitmap.h"
#include "WorkerGroup.h"
#include "DeterministicDisplayScheduler.h"
#include "DisplayIdleDetector.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <functional>
#include <chrono>
#include <atomic>
#include <mutex>
#include <stdexcept>
#include <vector>

class Main6809Board;
class Main8088Board;

class Machine
{
public:
    Machine();
    ~Machine() {stopRealtimeDisks();stopDisplayCpu();stopRealtimePtm();stopRealtimeSerial();}
    // Opt-in real-time workers; unstarted machines keep deterministic scheduling.
    // Shared main-bus ownership for CPU, DMA and frontend IRQ sampling.
    std::unique_lock<std::recursive_mutex> lockMainBus() const {
        return std::unique_lock<std::recursive_mutex>(mainBusMutex_);
    }
    void startRealtimeDisks(double floppySpeed=1.0,double hddSpeed=1.0,bool paused=false);
    void stopRealtimeDisks() noexcept;
    void pauseRealtimeDisks();
    void resumeRealtimeDisks();
    void startRealtimeSerial(bool paused=false);
    void stopRealtimeSerial() noexcept;
    void pauseRealtimeSerial();
    void resumeRealtimeSerial();
    void startRealtimePtm(bool paused=false);
    void stopRealtimePtm() noexcept;
    void pauseRealtimePtm();
    void resumeRealtimePtm();
    bool realtimePtmEnabled() const {return mainBoard_->realtimePtmEnabled();}
    // Optional instruction-boundary inspection for the display CPU.
    // Install before starting the worker; return false to defer execution.
    void setDisplayBreakProbe(std::function<bool(std::uint32_t)> probe) {
        if(displayCpuThreadEnabled())throw std::logic_error("display worker is running");
        displayBreakProbe_=std::move(probe);
    }
    void setDisplayIdleMode(DisplayIdleDetector::Mode mode) {
        if(displayCpuThreadEnabled())throw std::logic_error("display worker is running");
        displayIdleMode_=mode;
    }
    // Control-thread inspection; worker ownership is stable until stop.
    std::exception_ptr workerFailure() const {
        if(displayWorker_)if(auto e=displayWorker_->workerFailure())return e;
        if(realtimeWorker_)return realtimeWorker_->workerFailure();
        return {};
    }
    void startDisplayCpu(bool paused=false);
    void stopDisplayCpu() noexcept;
    void pauseDisplayCpu();
    void resumeDisplayCpu();
    bool displayCpuThreadEnabled() const {return displayThreadActive_.load(std::memory_order_acquire);}
    // Hold while reading live display memory or capturing/rendering a frame.
    std::unique_lock<std::recursive_mutex> lockDisplay() const {return mainBoard_->lockDisplay();}
    std::size_t addBoard(std::unique_ptr<CpuBoard> board);
    // Set installed RAM for every attached CPU (before running the machine).
    void setRamKiB(std::size_t kib);
    std::size_t ramKiB() const {return ramKiB_;}

    // System devices belong to the shared FM-11 main board, not the
    // optional 6809 CPU card (which is absent in an FM-11 BS).
    MainBoard& systemBoard() {return *mainBoard_;}
    const MainBoard& systemBoard() const {return *mainBoard_;}

    std::size_t boardCount() const;
    CpuBoard& board(std::size_t index);
    const CpuBoard& board(std::size_t index) const;

    void setActiveBoard(std::size_t index);
    // Optional FD05 bit-0 CPU-card selection. Disabled by default to
    // preserve explicit board selection during existing bring-up tests.
    void enableFd05Selection(bool enabled);
    // Define the selected main card and FD05 optional CPU independently.
    // Needed when 6809 and 8088 main cards are simultaneously installed.
    void configureFd05Boards(std::size_t mainIndex,std::size_t optionalIndex);
    bool fd05SelectionEnabled() const {return fd05SelectionEnabled_;}
    CpuBoard* activeBoard();
    const CpuBoard* activeBoard() const;
    // Cached CPU identity; refreshed only when the selected board changes.
    CpuType activeCpuType() const {return activeExecution_.type;}

    void reset();
    // Set ptmIrqSyncedBefore only when this instruction's 6809 IRQ
    // state was sampled immediately before execution (SDL worker).
    void executeOne(bool ptmIrqSyncedBefore=false);
    // Runtime-only park decision. Samples interrupt state at a main-bus
    // boundary; deterministic executeOne and debugger step are unchanged.
    bool mainCpuWaiting();
    // Frontend already holds lockMainBus() for the instruction boundary.
    // Catch up disks, sample IRQs once, and park or execute atomically.
    bool executeRealtimeOneLocked(bool allowIdleHint=true);
    void setMainIdleHintEnabled(bool enabled) {mainIdleHintEnabled_=enabled;}
    std::uint64_t activeCpuClockHz() const;
    void set8088ClockHz(std::uint64_t hz);
    void setZ80ClockHz(std::uint64_t hz);
    // Display CPU scheduling is opt-in until the hardware clock is resolved.
    void setDisplayCpuClockHz(std::uint64_t hz);
    // Independent of the main CPU. Configure before the display worker starts.
    void setDisplayCpu6309Enabled(bool enabled) {
        if(displayCpuThreadEnabled())
            throw std::logic_error("stop display CPU worker before changing CPU type");
        mainBoard_->setDisplayCpu6309Enabled(enabled);
    }
    // Runtime pacing only. Zero effective multiplier means unlimited,
    // not a disabled display CPU. The physical clock remains unchanged.
    // Legacy one-argument callers retain a 4x ceiling.
    void setDisplayCpuSpeedMultiplier(unsigned multiplier,unsigned limit=4);
    unsigned displayCpuEffectiveSpeed() const {
        if(!displayCpuSpeedMultiplier_)return displayCpuSpeedLimit_;
        if(!displayCpuSpeedLimit_)return displayCpuSpeedMultiplier_;
        return std::min(displayCpuSpeedMultiplier_,displayCpuSpeedLimit_);
    }
    std::uint64_t displayCpuRealtimeClockHz() const {
        return displayCpuClockHz_*displayCpuEffectiveSpeed();
    }
    void loadDisplayRom(const DisplaySubsystem::RomImage& rom) {mainBoard_->displaySubsystem().loadRom(rom);}
    void loadDisplayRomFile(const std::string& path) {
        loadDisplayRom(RomFiles::load<DisplaySubsystem::kRomSize>(path));
    }
    void loadAnkRomFile(const std::string& path) {
        mainBoard_->displaySubsystem().loadAnkRom(
            RomFiles::load<DisplaySubsystem::kAnkRomSize>(path));
    }
    void loadKanjiRomFile(const std::string& path) {
        mainBoard_->displaySubsystem().loadKanjiRom(
            RomFiles::load<DisplaySubsystem::kKanjiRomSize>(path));
    }
    void loadKanji2RomFile(const std::string& path) {
        mainBoard_->displaySubsystem().loadKanji2Rom(
            RomFiles::load<DisplaySubsystem::kKanjiRomSize>(path));
    }
    BYTE displayMemory(std::uint16_t address) const {return mainBoard_->displaySubsystem().readMemory(address);}
    // Explicit guest-side write stimulus for deterministic display tests.
    void writeDisplayMemory(std::uint16_t address,BYTE value) {
        mainBoard_->displaySubsystem().writeMemory(address,value);
    }
    const DisplaySubsystem& displaySubsystem() const {return mainBoard_->displaySubsystem();}
    void enqueueDisplayKeyCode(std::uint16_t code) {
        mainBoard_->displaySubsystem().enqueueKeyCode(code);
        if(displayWorker_)displayWorker_->notify();
    }
    // Visible character-cell input; frontend pixel mapping is independent.
    void setDisplayLightPen(bool pressed,unsigned column=0,unsigned row=0) {
        bool changed;
        {
            auto guard=lockDisplay();
            changed=mainBoard_->displaySubsystem().setLightPen(pressed,column,row);
        }
        if(changed && displayWorker_)displayWorker_->notify();
    }
    // Optical target supplied by the SDL frontend (delayed capture).
    void setDisplayPointerLightPen(bool pressed,unsigned column=0,unsigned row=0) {
        bool changed;
        {
            auto guard=lockDisplay();
            changed=mainBoard_->displaySubsystem().setPointerLightPen(pressed,column,row);
        }
        if(changed && displayWorker_)displayWorker_->notify();
    }
    DisplaySubsystem::VideoSnapshot captureDisplayVideo() const {return mainBoard_->displaySubsystem().captureVideo();}
    DisplayBitmap::Frame captureDisplayFrame(bool highResolution=false) const {
        return DisplayBitmap::captureFrame(mainBoard_->displaySubsystem(),highResolution);
    }
    // Diagnostic external stimulus; does not imply a mapped sub-CPU I/O port.
    void injectDisplayAttention() {mainBoard_->displaySubsystem().notifyMainAttention();}
    void injectBreakEvent() {mainBoard_->signalBreak();}
    BYTE displayBusyStatus() const {return mainBoard_->displayBusyStatus();}
    BYTE mainSubCpuControl() const {return mainBoard_->subCpuControl();}
    void setFd05WriteObserver(std::function<void(BYTE)> cb) {
        mainBoard_->setFd05WriteObserver(std::move(cb));
    }
    BYTE mainDisplayControl() const {return mainBoard_->displayControl();}
    BYTE mainDisplayPalette(unsigned index) const {return mainBoard_->displayPalette(index);}
    BYTE mainEventStatus() const {return mainBoard_->eventStatus();}
    std::uint64_t displaySharedWriteRevision() const {
        return mainBoard_->displaySubsystem().sharedWriteRevision();
    }
    bool displayHalted() const {
        return mainBoard_->displaySubsystem().haltRequested();
    }
    BYTE displaySharedByte(std::size_t offset) const {
        return mainBoard_->displaySubsystem().readShared(offset);
    }
    BYTE displayPhysicalVramByte(std::size_t offset) const {
        return mainBoard_->displaySubsystem().readPhysicalVram(offset);
    }
    std::uint16_t displayCpuPc() const {return mainBoard_->displayCpu().pc();}
    BYTE mainFd05Status() const {return mainBoard_->subCpuStatus();}
    BYTE subAfe0Status() const {return mainBoard_->displaySubsystem().readSubControl();}
    void setSubInstructionObserver(std::function<void(std::uint16_t)> fn) {
        mainBoard_->displayCpu().setInstructionObserver(std::move(fn));
    }
    void setSubKeyboardReadObserver(DisplaySubsystem::KeyboardReadObserver fn) {
        mainBoard_->displaySubsystem().setKeyboardReadObserver(std::move(fn));
    }
    void setSubAfe0ReadObserver(DisplaySubsystem::Afe0ReadObserver fn) {
        mainBoard_->displaySubsystem().setAfe0ReadObserver(std::move(fn));
    }
    void setDisplaySharedTraceObserver(DisplaySubsystem::SharedTraceObserver observer) {
        mainBoard_->displaySubsystem().setSharedTraceObserver(std::move(observer));
    }
    void setDisplayIoWriteObserver(DisplaySubsystem::IoWriteObserver observer) {
        mainBoard_->displaySubsystem().setIoWriteObserver(std::move(observer));
    }
    std::size_t displayNonzeroVramBytes() const {
        const auto& v=mainBoard_->displaySubsystem().physicalVram();
        return static_cast<std::size_t>(
            std::count_if(v.begin(),v.end(),[](BYTE b){return b!=0;}));
    }
    std::size_t displayPage() const {
        return mainBoard_->displaySubsystem().graphicsDisplayPage();
    }
    std::uint64_t displayRevision() const {
        return mainBoard_->displaySubsystem().videoRevision();
    }
    std::uint64_t displayCpuClockHz() const {return displayCpuClockHz_;}
    std::uint64_t clock8088Hz() const {return clock8088Hz_;}
    std::uint64_t clockZ80Hz() const {return clockZ80Hz_;}
    std::uint64_t lastExecutionCycles() const {return lastExecutionCycles_;}
    // Advance the common main-board timebase regardless of active CPU.
    // Do not also advance the same interval through board.advanceCpuCycles().
    void advanceTimeNanoseconds(std::uint64_t nanoseconds);
    // Explicit serial character-clock mode; zero retains immediate PTY I/O.
    // Deterministic by default; startRealtimeSerial selects host time.
    void setSerialClockBaud(unsigned baud);
    unsigned serialClockBaud() const {return mainBoard_->usartRef().baudRate();}



private:
    enum class ExecutionKind {Generic, Main6809, MainZ80, Main8088};
    struct ExecutionSlot {
        CpuBoard* board=nullptr;
        CpuCore* core=nullptr;
        Main6809Board* main6809=nullptr;
        Main8088Board* main8088=nullptr;
        ExecutionKind kind=ExecutionKind::Generic;
        CpuType type=CpuType::MC6809;
    };
    void prepareMainCpuInterrupts();
    bool mainCpuWaitingLocked() const;
    void executePreparedOne(bool ptmIrqSyncedBefore);
    void selectActiveBoard(std::size_t index);
    void synchronizeFd05Selection();
    void updateZ80MasterMapping();
    void advanceFloppyCpuCycles(std::uint64_t cycles,std::uint64_t hz);
    void advanceHddCpuCycles(std::uint64_t cycles,std::uint64_t hz);
    void advanceTimedFloppyNanoseconds(std::uint64_t ns,bool protectPio=false);
    void advanceRealtimeDisksLocked();
    void publishDiskIrqs();
    bool floppyPioWaiting() const;
    void serviceTimedFloppy();
    void advanceSerialCpuCycles(std::uint64_t cycles,std::uint64_t hz);
    void publishSerialIrq();

    std::uint64_t hddFraction_=0,hddClockHz_=0;
    bool mainIdleHintEnabled_=true;
    bool fd05SelectionEnabled_=false;
    bool fd05WiringExplicit_=false;
    std::shared_ptr<MainBoard> mainBoard_=std::make_shared<MainBoard>();
    std::shared_ptr<std::vector<BYTE>> physicalMemory_;
    std::size_t ramKiB_=1024;
    bool ramSizeExplicit_=false;
    std::vector<std::unique_ptr<CpuBoard>> boards_;
    std::vector<ExecutionSlot> executionSlots_;
    std::vector<Main6809Board*> main6809Boards_;
    ExecutionSlot activeExecution_{};
    std::size_t active_board_ = 0;
    std::size_t primaryBoardIndex_ = 0, optionalBoardIndex_ = 0;
    bool hasPrimaryBoard_ = false, hasOptionalBoard_ = false;
    std::uint64_t lastExecutionCycles_ = 0;
    std::uint64_t serialNanosecondFraction_=0;
    std::uint64_t serialFractionHz_=0;
    std::uint64_t floppyFraction_=0,floppyClockHz_=0;
    std::uint64_t clock8088Hz_ = 0;
    std::uint64_t clockZ80Hz_ = 4000000;
    std::uint64_t displayCpuClockHz_ = 0;
    unsigned displayCpuSpeedMultiplier_ = 1;
    unsigned displayCpuSpeedLimit_ = 4;
    DeterministicDisplayScheduler deterministicDisplay_{*mainBoard_};
    // One host-time worker for PTM and periodic display NMI.
    void ensureRealtimeWorker();
    void stopRealtimeWorkerIfIdle() noexcept;
    void setRealtimeNmi(bool enabled);
    std::unique_ptr<WorkerGroup> realtimeWorker_;
    std::mutex realtimeMutex_;
    bool ptmRunning_=false,ptmPaused_=false;
    bool nmiRunning_=false;
    bool serialRunning_=false,serialPaused_=false;
    mutable std::recursive_mutex mainBusMutex_;
    bool disksRunning_=false,disksPaused_=false;
    bool advancingRealtimeDisks_=false,executingMainInstruction_=false;
    bool diskWorkPending_=false; // protected by mainBusMutex_
    double floppySpeed_=1.0,hddSpeed_=1.0;
    double floppyRealtimeFraction_=0,hddRealtimeFraction_=0;
    std::chrono::steady_clock::time_point disksLast_{};
    std::chrono::steady_clock::time_point nmiLast_{};
    std::unique_ptr<WorkerGroup> displayWorker_;
    std::function<bool(std::uint32_t)> displayBreakProbe_;
    DisplayIdleDetector::Mode displayIdleMode_=DisplayIdleDetector::Mode::Auto;
    std::atomic<bool> displayThreadActive_{false};
    std::atomic<std::uint64_t> displayResumeGeneration_{0};
    bool displayPaused_=false;
};
