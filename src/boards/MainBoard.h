#pragma once
#include "FloppyDevice.h"
#include "RomBootCard.h"
#include "CassetteDevice.h"
#include "PrinterDevice.h"
#include "BubbleDevice.h"
#include "MdcHddDevice.h"
#include "Usart8251.h"
#include "BeeperDevice.h"
#include "Ptm6840.h"
#include "DisplaySubsystem.h"
#include "DisplayCpu6809.h"
#include <cstdint>
#include <array>
#include <functional>
#include <memory>
#include <limits>
#include <stdexcept>
#include <atomic>
#include <chrono>
#include <mutex>

// Main-board side of the FM-11 system bus. CPU-card address translation,
// arbitration and DMA controllers remain on their respective cards.
// The sub CPU/display subsystem will also belong to the main board.
class MainBoard {
public:
    MainBoard() {
        display_.setBeeperSink([this](bool on){beeper_->gate(1,on);});
        display_.setAttentionSink([this](){signalAttention();});
        display_.setKeyboardRouting(
            [this]{return (irqMask()&0x80)!=0;},
            [this]{return (mainKey_.load(std::memory_order_acquire)&0x10000)!=0;},
            [this](std::uint16_t code){
                mainKey_.store(0x10000u|code,std::memory_order_release);
                notifyMainWake();
            },
            [this]{signalBreak();});
        display_.setAttentionHandshake([this](){
            std::lock_guard<std::mutex> lock(eventMutex_);
            const BYTE previous=eventControl_;
            eventControl_=0;
            // AFF3 retries reassert the hardware event whenever ACK and
            // ATTENTION are both clear, even after an FD04 read.
            if(!(previous&0x80) && !(eventStatus_&1)) {
                eventStatus_|=1;
                notifyMainWake();
            }
            return previous;
        });
    }
    MainBoard(const MainBoard&)=delete;
    MainBoard& operator=(const MainBoard&)=delete;
    // BUSY is available separately until FD05 status bit semantics are proven.
    BYTE displayBusyStatus() const {
        return display_.busyStatus();
    }
    BYTE displayControl() const {
        auto lock=lockDisplay();
        return displayControl_;
    }
    BYTE displayPalette(unsigned index) const {
        auto lock=lockDisplay();
        return displayPalette_[index&7];
    }
    // FD23 is the active-low boot-device DIP, a system-board input.
    // Default 9Fh enables 2D/2HD boot.
    void setBootDip(BYTE value) {bootDip_=value;}
    BYTE bootDip() const {return bootDip_;}
    BubbleDevice& bubbleDevice() noexcept {return bubble_;}
    const BubbleDevice& bubbleDevice() const noexcept {return bubble_;}
    // Shared BASIC/FDD slot, independent of FD23 boot selection.
    RomBootCard& romBootCard() noexcept {return romBootCard_;}
    const RomBootCard& romBootCard() const noexcept {return romBootCard_;}
    // Host operations require the main bus owner (or stopped main CPU).
    // The PTM worker can only advance moving tape under ptmMutex_.
    void attachPrinter(const std::string& path,PrinterDevice::OpenMode mode=PrinterDevice::OpenMode::Append) {
        printer_.attach(path,mode);
    }
    PrinterDevice::CaptureStatus printerStatus() const noexcept {return printer_.captureStatus();}
    bool printerIrqPending() const {return (irqMask()&1) && printer_.irqPending();}
    void mountCassette(const std::string& path,CassetteDevice::Mode mode) {
        auto candidate=CassetteDevice::open(path,mode);
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
        if(cassette_.motor() || cassette_.dirty())
            throw std::logic_error("stop and flush cassette before mounting");
        cassette_=std::move(candidate);
        updateCassetteCycleActiveLocked();
    }
    struct CassetteStatus {
        bool mounted=false, motor=false, record=false, eof=false;
        std::size_t index=0, words=0;
        bool writable=false, previous=false, next=false;
    };
    CassetteStatus cassetteStatus() const {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        return {cassette_.mounted(),cassette_.motor(),
                cassette_.recording(),!(cassette_.motor() && cassette_.recording()) && cassette_.eof(),
                cassette_.counter(),std::max(cassette_.size(),cassette_.counter()),
                cassette_.writable(),cassette_.canPrevious(),cassette_.canNext()};
    }
    // Live media actions are serialized by the main-bus owner. Never
    // interrupt an active guest recording or replace a dirty image.
    void exchangeCassette(const std::string& path,CassetteDevice::Mode mode) {
        if(cassetteMotor())throw std::logic_error("cassette motor is on");
        finishCassette();
        mountCassette(path,mode);
    }
    void seekCassetteRecord(bool next) {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
        cassette_.seekRecord(next);
    }
    void seekCassetteEnd() {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
        cassette_.seek({cassette_.size(),0});
    }
    // SDL CPU execution is burst-paced: host sleeps can exceed a CMT
    // half-wave. Use guest time for cassette + PTM3 during motor-on,
    // while PTM1/2 remain realtime. Standalone realtime clients can
    // keep the original elapsed-time behavior.
    void enableCassetteCycleTiming(bool enabled=true) {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
        cassetteCycleTiming_=enabled;
        updateCassetteCycleActiveLocked();
    }
    bool cassetteCycleActive() const noexcept {
        return cassetteCycleActive_.load(std::memory_order_acquire);
    }
    void setCassetteCpuParked(bool parked) {
        if(!cassetteCycleActive())return;
        std::lock_guard<std::mutex> lock(ptmMutex_);
        if(cassetteCpuParked_==parked)return;
        advanceRealtimePtmLocked();
        cassetteCpuParked_=parked;
        if(ptmWakeObserver_)ptmWakeObserver_();
    }
    CassetteDevice::Position cassettePosition() {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
        return cassette_.position();
    }
    void seekCassette(CassetteDevice::Position position) {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
        cassette_.seek(position);
    }
    bool cassetteMotor() const {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        return cassette_.motor();
    }
    // No file system operations under ptmMutex_: after motor-off the
    // timer worker cannot mutate the tape while the main owner flushes.
    void finishCassette() {
        {
            std::lock_guard<std::mutex> lock(ptmMutex_);
            advanceRealtimePtmLocked();
            cassette_.stopMotor();
            updateCassetteCycleActiveLocked();
        }
        cassette_.flush();
    }
    std::shared_ptr<FloppyDevice> floppyDevice() const { return floppy_; }
    std::shared_ptr<MdcHddDevice> hddDevice() const { return hdd_; }
    std::shared_ptr<Usart8251> usartDevice() const {return usart_;}
    // Devices are created with this board and never replaced. Borrowed
    // access is valid while the caller owns the board; device-internal
    // synchronization requirements are unchanged.
    FloppyDevice& floppyRef() const noexcept {return *floppy_;}
    MdcHddDevice& hddRef() const noexcept {return *hdd_;}
    Usart8251& usartRef() const noexcept {return *usart_;}
    std::shared_ptr<BeeperDevice> beeperDevice() const {return beeper_;}
    // Serial transport belongs to the system board, not the 6809 CPU.
    void queueSerialInput(BYTE value,BYTE errors=0) {usart_->receive(value,errors);notifyMainWake();}
    bool takeSerialOutput(BYTE& value) {return usart_->takeOutput(value);}
    std::shared_ptr<Ptm6840> ptmDevice() const {return ptm_;}
    // Shared display bus: lock each CPU instruction/mailbox transaction
    // and capture/render operation, never the entire main CPU loop.
    std::unique_lock<std::recursive_mutex> lockDisplay() const {
        return std::unique_lock<std::recursive_mutex>(displayMutex_);
    }
    // Installed only for the lifetime of the display worker.
    void setDisplayWakeObserver(std::function<void()> observer) {
        std::lock_guard<std::mutex> lock(displayWakeMutex_);
        displayWakeObserver_=std::move(observer);
    }
    // The timer owner publishes pending NMI before waking the CPU.
    // Do not acquire the display bus: the CPU owns interrupt delivery.
    void advanceDisplayNmiTime(std::uint64_t ns) {
        if(displayCpu_.advanceNmiTime(ns))notifyDisplayWake();
    }
    BYTE readDisplayShared(std::size_t offset) {
        return display_.readShared(offset);
    }
    void writeDisplayShared(std::size_t offset,BYTE value) {
        display_.writeShared(offset,value);
        notifyDisplayWake();
    }
    DisplaySubsystem& displaySubsystem() {return display_;}
    const DisplaySubsystem& displaySubsystem() const {return display_;}
    DisplayCpu6809& displayCpu() {return displayCpu_;}
    const DisplayCpu6809& displayCpu() const {return displayCpu_;}
    void setDisplayCpu6309Enabled(bool enabled) {
        auto lock=lockDisplay();
        displayCpu_.set6309Enabled(enabled);
    }
    // System reset is distinct from resetting an individual CPU card.
    // Disk media remain mounted; only any in-flight transfer is aborted.
    void reset() {
        finishCassette();
        printer_.reset();
        bubble_.reset();
        resetEvents();
        resetSubCpuControl();
        {auto lock=lockDisplay();displayCpu_.resetCpu();}
        resetTimebase();
        externalIrqLines_=0;
        irqMask_=0;
        extendedIrqMask_=0;
        mainKey_=0;
        usart_->reset();
        beeper_->reset();
        {
            std::lock_guard<std::mutex> lock(ptmMutex_);
            ptm_->reset();
            lastToneHz_=0;lastToneDuty_=0.5;
            ptmIrqLevel_.store(false,std::memory_order_release);
            realtimePtmLast_=std::chrono::steady_clock::now();
            if(realtimePtmEnabled() && ptmWakeObserver_)ptmWakeObserver_();
        }
        romBootCard_.reset();
        floppy_->resetRegisters();
        hdd_->reset();
    }
    // FD04 main-board event latch: ATENT bit 0, BREAK bit 1.
    // Wake the main worker after publishing an event. Callbacks only
    // notify a condition variable; they never acquire the main bus.
    void setMainWakeObserver(std::function<void()> observer) {
        std::lock_guard<std::mutex> lock(mainWakeMutex_);
        mainWakeObserver_=std::move(observer);
    }
    void notifyMainWake() {
        std::lock_guard<std::mutex> lock(mainWakeMutex_);
        if(mainWakeObserver_)mainWakeObserver_();
    }
    void signalAttention() {
        std::lock_guard<std::mutex> lock(eventMutex_);
        eventControl_=0;
        picAttentionClaimed_=false;
        eventStatus_|=1;
        notifyMainWake();
    }
    void signalBreak() {
        std::lock_guard<std::mutex> lock(eventMutex_);
        eventStatus_|=2;
        notifyMainWake();
    }
    void resetEvents() {
        std::lock_guard<std::mutex> lock(eventMutex_);
        eventStatus_=eventControl_=0;
        picAttentionClaimed_=false;
    }
    BYTE eventStatus() const {
        return eventStatus_.load(std::memory_order_acquire);
    }
    BYTE eventControl() const {
        std::lock_guard<std::mutex> lock(eventMutex_);
        return eventControl_;
    }
    // FD05 bit 7 is the latched display BUSY status.
    // HALT release alone must not report READY.
    BYTE subCpuStatus() const {
        return display_.fd05Status();
    }
    BYTE subCpuControl() const {return subCpuControl_;}
    void setFd05WriteObserver(std::function<void(BYTE)> cb) {fd05WriteObserver_=std::move(cb);}
    // Independent from diagnostic FD05 observers: select the CPU card
    // at the write, rather than polling bit 0 at every instruction.
    void setCpuSelectionObserver(std::function<void(bool)> cb) {
        cpuSelectionObserver_=std::move(cb);
    }
    // FD05 bit 0 selects the optional CPU-card bus-master request.
    // Arbitration/CPU suspension remains in the individual CPU cards.
    bool optionalCpuRequested() const {return (subCpuControl_&0x01)!=0;}
    void resetSubCpuControl() {
        subCpuControl_=0;
        auto lock=lockDisplay();
        displayControl_=0;
        for(unsigned i=0;i<8;++i)displayPalette_[i]=static_cast<BYTE>(i);
        display_.reset();
    }

    // Runtime PTM mode is opt-in. All methods touching PTM state serialize
    // with the dedicated timer worker. Other bus state remains single-owner
    // until the later CPU-thread commits.
    void startRealtimePtm(bool paused=false) {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        realtimePtmLast_=std::chrono::steady_clock::now();
        realtimePtmPaused_=paused;
        realtimePtm_.store(true,std::memory_order_release);
    }
    void stopRealtimePtm() {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
        realtimePtmPaused_=false;
        realtimePtm_.store(false,std::memory_order_release);
    }
    bool realtimePtmEnabled() const {
        return realtimePtm_.load(std::memory_order_acquire);
    }
    void pauseRealtimePtm() {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
        realtimePtmPaused_=true;
    }
    void rebaseRealtimePtm() {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        realtimePtmLast_=std::chrono::steady_clock::now();
        realtimePtmPaused_=false;
    }
    // Callback lifetime serialized with register writes. It may only
    // notify the timer worker, never acquire device or lifecycle locks.
    void setPtmWakeObserver(std::function<void()> observer) {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        ptmWakeObserver_=std::move(observer);
    }
    std::chrono::steady_clock::time_point nextRealtimePtmDeadline() {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        using Clock=std::chrono::steady_clock;
        if(!realtimePtmEnabled() || realtimePtmPaused_)
            return Clock::time_point::max();
        advanceRealtimePtmLocked();
        const auto ns=ptm_->nextIrqEventNanoseconds(UINT64_MAX,realtimePtmMaskLocked());
        if(ns==UINT64_MAX)return Clock::time_point::max();
        // Anchor to the time at which counters were actually sampled.
        return realtimePtmLast_+std::chrono::ceil<Clock::duration>(
            std::chrono::nanoseconds(ns));
    }
    void pollRealtimePtm() {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
    }
    BYTE readPtmRegister(BYTE reg) {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
        // A read can acknowledge a pending IRQ and thereby create a new
        // deadline. Compare after catch-up, under the same lock as the
        // scheduler; notify only if the next IRQ expiry actually changes.
        const auto before=ptm_->nextIrqEventNanoseconds(UINT64_MAX,realtimePtmMaskLocked());
        const BYTE value=ptm_->read(reg);
        updatePtmIrqLocked();
        if(realtimePtmEnabled() && !realtimePtmPaused_ && ptmWakeObserver_ &&
           ptm_->nextIrqEventNanoseconds(UINT64_MAX,realtimePtmMaskLocked())!=before)
            ptmWakeObserver_();
        return value;
    }
    void writePtmRegister(BYTE reg,BYTE value) {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
        ptm_->write(reg,value);
        updatePtmIrqLocked();
        if(realtimePtmEnabled() && ptmWakeObserver_)ptmWakeObserver_();
    }
    // CPU-card/legacy tests use this to advance the shared timer without
    // bypassing the lock or leaving the published IRQ level stale.
    // Real-time mode is advanced by host time, not guest cycles.
    void advancePtmTicks(std::uint64_t ticks) {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        if(realtimePtmEnabled())return;
        ptm_->advance(ticks);
        updatePtmIrqLocked();
    }
    bool ptmIrqLevel() const {
        return ptmIrqLevel_.load(std::memory_order_acquire);
    }
    std::uint64_t nextPtmEventNanoseconds() {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        advanceRealtimePtmLocked();
        return ptm_->nextEventNanoseconds();
    }
    // Legacy timebase remains available for headless tests and standalone
    // emulation. A running real-time timer MUST NOT advance twice.
    void advanceTimeNanoseconds(std::uint64_t nanoseconds) {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        if(realtimePtmEnabled())return;
        ptm_->advanceElapsed(nanoseconds,1000000000ULL);
        cassette_.advanceElapsed(nanoseconds,1000000000ULL);
        updatePtmIrqLocked();
    }
    void advanceCpuCycles(std::uint64_t cycles,std::uint64_t hz) {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        if(realtimePtmEnabled()) {
            if(!cassetteCycleActive() || cassetteCpuParked_)return;
            ptm_->advanceElapsed(cycles,hz,4);
        } else ptm_->advanceElapsed(cycles,hz);
        cassette_.advanceElapsed(cycles,hz);
        updatePtmIrqLocked();
    }
    void resetTimebase() {
        std::lock_guard<std::mutex> lock(ptmMutex_);
        ptm_->resetTimebase();
    }

    // Main-board sources presented to the 8088 card's 8259 inputs.
    // CPU-card interrupt line assignments; a group may combine device signals.
    enum class IrqLine : unsigned {
        Timer=0, KeyboardBreak=1, Disk8InchHdd=2,
        AttentionExtendedFirq=3, Rs232c=4,
        CoprocessorExtendedIrq=5, Disk5Inch=6, PrinterAck=7
    };
    void setIrqLine(IrqLine line,bool asserted) {
        if(line==IrqLine::Timer) {
            ptmIrqLevel_.store(asserted,std::memory_order_release);
            return;
        }
        const BYTE bit=static_cast<BYTE>(1u<<static_cast<unsigned>(line));
        if(asserted) externalIrqLines_|=bit;
        else externalIrqLines_&=static_cast<BYTE>(~bit);
    }
    BYTE irqMask() const {return irqMask_.load(std::memory_order_acquire);}
    BYTE extendedIrqMask() const {return extendedIrqMask_;}
    bool keyboardIrqPending() const {
        return (irqMask()&0x80) &&
               (mainKey_.load(std::memory_order_acquire)&0x10000);
    }
    bool serialIrqPending() const {
        return (irqMask_&0x06)!=0 && (usart_->irqSources() & irqMask_ & 0x06)!=0;
    }
    // FD03 visible status for the common sources currently modeled.
    // BREAK/ATTENTION belong to FD04, not this register.
    BYTE mainIrqStatus() const {
        return static_cast<BYTE>((serialIrqPending()?0x80:0) |
               (keyboardIrqPending() || ((irqMask()&0x80) && (externalIrqLines_&0x02))?0x40:0) |
               ((irqMask_&0x20) && ((externalIrqLines_&0x40)||floppy_->irqLevel(0))?0x08:0) |
               (printerIrqPending() || ((irqMask()&0x01) && (externalIrqLines_&0x80))?0x02:0) |
               ((irqMask_&0x10) && ptmIrqLevel()?0x01:0) |
               ((hdd_->irqPending() || ((extendedIrqMask_&8) && floppy_->irqLevel(1)))?0x20:0));
    }
    BYTE irqLines() const {return irqLinesForEvents(eventStatus());}
    // The 8088 adapter must not turn AFF3 retries of an already claimed
    // event into additional PIC edges before FD04 ACK. This filter does
    // not change FD04 or the 6809's level-sensitive FIRQ source.
    BYTE picIrqLines() const {
        BYTE events=eventStatus();
        if(events&1) {
            std::lock_guard<std::mutex> lock(eventMutex_);
            events=eventStatus_;
            if(picAttentionClaimed_)events&=static_cast<BYTE>(~1u);
        }
        return irqLinesForEvents(events);
    }

    // Called under the main bus at controller access boundaries. No
    // observer in deterministic mode. Both CPU adapters also call this
    // for FDC registers they decode locally.
    void setDiskAccessObserver(std::function<void()> observer) {
        diskAccessObserver_=std::move(observer);
    }
    void catchUpDiskAccess(std::uint16_t address) const {
        if(!diskAccessObserver_ || (address&0xff00)!=0xfd00 || romBootCard_.claims(address))return;
        const auto reg=address&0xff;
        if((reg>=0x18 && reg<=0x1f) || (reg>=0x30 && reg<=0x37) ||
           (reg>=0xc0 && reg<=0xc3))diskAccessObserver_();
    }
    // Common system I/O aperture, decoded after CPU-card bus translation.
    // The physical PTM, USART and FDC parameter registers live here.
    bool readIo(std::uint16_t address, BYTE& value) {
        if(romBootCard_.readIo(address,value))return true;
        catchUpDiskAccess(address);
        const unsigned reg=address&0xff;
        if(reg>=0xc0 && reg<=0xc3) {value=hdd_->read(reg);return true;}
        if(reg>=0xd0 && reg<=0xd7) {value=bubble_.read(reg-0xd0);return true;}
        if(reg==0x00) {
            value=BYTE(mainKey_.load(std::memory_order_acquire)>>8);
            return true;
        }
        if(reg==0x01) {
            auto lock=lockDisplay();
            value=BYTE(mainKey_.fetch_and(0xffffu,std::memory_order_acq_rel));
            display_.processKeyCode();
            return true;
        }
        if(reg==0x02) {
            std::lock_guard<std::mutex> lock(ptmMutex_);
            advanceRealtimePtmLocked();
            // CMT input and printer status share this register.
            value=BYTE((cassette_.input()?0x80:0)|printer_.status());
            return true;
        }
        if(reg==0x23) {value=bootDip_;return true;}
        if(reg==0x03) {value=mainIrqStatus();return true;}
        if(reg==0x2c) {
            value=BYTE(~(((extendedIrqMask_&8) && floppy_->irqLevel(1)?0x40:0) |
                         (hdd_->irqPending()?4:0)));
            return true;
        }
        if(reg==0x1c || reg==0x1f || reg==0x37) {
            value=floppy_->interfaceStatus(reg==0x37?1:0);return true;
        }
        if(reg==0x36) {value=floppy_->standardSense();return true;}
        if(reg==0x1e) {value=0;return true;}
        if(reg==0x05) {value=subCpuStatus();return true;}
        if(reg>=0x20 && reg<=0x22) {value=display_.subEvent(reg-0x20);return true;}
        if(reg==0x04) {
            std::lock_guard<std::mutex> lock(eventMutex_);
            value=eventStatus_;
            eventStatus_=0;
            if(value&1)picAttentionClaimed_=true;
            return true;
        }
        if(reg>=0x38 && reg<=0x3f) {
            value=readPtmRegister(static_cast<BYTE>(reg));
            return true;
        }
        if(reg==0x06) {value=usart_->readData();return true;}
        if(reg==0x07) {value=usart_->status();return true;}
        if((reg>=0x19 && reg<=0x1a) || (reg>=0x1c && reg<=0x1d) ||
           (reg>=0x31 && reg<=0x32) || (reg>=0x34 && reg<=0x35)) {
            value=floppy_->registerValue(reg);
            return true;
        }
        return false;
    }
    bool writeIo(std::uint16_t address,BYTE value) {
        if(romBootCard_.writeIo(address,value))return true;
        catchUpDiskAccess(address);
        const unsigned reg=address&0xff;
        if(reg>=0xc0 && reg<=0xc3) {hdd_->write(reg,value);return true;}
        if(reg>=0xd0 && reg<=0xd7) {bubble_.write(reg-0xd0,value);return true;}
        if(reg==0x00) {
            {
                std::lock_guard<std::mutex> lock(ptmMutex_);
                advanceRealtimePtmLocked();
                try {cassette_.writeControl(value);}
                catch(...) {updateCassetteCycleActiveLocked();throw;}
                updateCassetteCycleActiveLocked();
            }
            printer_.writeControl(value);
            if(!(value&2))cassette_.flush();
            return true;
        }
        if(reg==0x01) {printer_.writeData(value);return true;}
        if(reg==0x23) {if(value&1)printer_.acknowledge();return true;}
        if(reg==0x02) {
            // Serialize destination changes with delivery and acknowledgment.
            auto lock=lockDisplay();
            irqMask_=value;
            return true;
        }
        if(reg==0x03) {beeper_->writeControl(value);return true;}
        if(reg==0xa0) {
            auto lock=lockDisplay();
            displayControl_=value;
            return true;
        }
        if(reg>=0x98 && reg<=0x9f) {
            auto lock=lockDisplay();
            displayPalette_[reg&7]=value&0x0f;
            return true;
        }
        if(reg==0x05) {
            auto lock=lockDisplay();
            subCpuControl_=value;
            if(cpuSelectionObserver_)cpuSelectionObserver_((value&0x01)!=0);
            // CANCEL is the level written to FD05 bit 6. Either a
            // subsequent write with bit 6 clear or a sub-side AFE5
            // read releases the request.
            display_.setSubIrq((value&0x40)!=0);
            if(value&0x80) {
                display_.requestHalt();
                displayCpu_.clearReadyWait();
            }
            else display_.releaseHalt();
            if(fd05WriteObserver_)fd05WriteObserver_(value);
            notifyDisplayWake();
            return true;
        }
        if(reg==0x04) {
            {
                std::lock_guard<std::mutex> lock(eventMutex_);
                eventStatus_&=static_cast<BYTE>(~0x01);
                eventControl_=0x80;
                picAttentionClaimed_=false;
            }
            // The compatible firmware may be waiting for this ACK
            // with another event queued. Publish before notifying.
            notifyDisplayWake();
            return true;
        }
        if(reg>=0x38 && reg<=0x3f) {
            writePtmRegister(static_cast<BYTE>(reg),value);
            return true;
        }
        if(reg==0x06) {usart_->writeData(value);return true;}
        if(reg==0x07) {usart_->writeCommand(value);return true;}
        if(reg==0x2c) {extendedIrqMask_=value;return true;}
        if(reg==0x1c || reg==0x1d || reg==0x34 || reg==0x35) {
            floppy_->writeInterface(reg,value);return true;
        }
        if(reg==0x1e || reg==0x1f || reg==0x36 || reg==0x37)return true;
        // SUB EVENT registers are written only by the sub CPU.
        if(reg>=0x20 && reg<=0x22)return true;
        BYTE ignored=0;
        if(!readIo(address,ignored))return false;
        // Track/sector registers obey the FDC BUSY write protection
        // on every CPU card, not only the 6809 adapter path.
        if(reg==0x19 || reg==0x1a || reg==0x31 || reg==0x32)
            floppy_->writeGuestRegister(BYTE(reg),value);
        else floppy_->writeRegister(address&0xff,value);
        return true;
    }
private:
    BYTE irqLinesForEvents(BYTE events) const {
        return static_cast<BYTE>(externalIrqLines_ |
               (printerIrqPending()?0x80:0) |
               (keyboardIrqPending()?0x02:0) |
               ((events&0x01)?0x08:0) | // ATTENTION -> PIC IRQ3
               ((events&0x02)?0x02:0) | // BREAK -> PIC IRQ1
               (ptmIrqLevel()?0x01:0) |
               (serialIrqPending()?0x10:0) |
               (hdd_->irqPending()?0x04:0) |
               ((irqMask_&0x20) && floppy_->irqLevel(0)?0x40:0) |
               ((extendedIrqMask_&8) && floppy_->irqLevel(1)?0x20:0));
    }
    // Display state (VRAM/CPU registers) is protected separately from
    // dual-ported mailbox RAM. Main CPU never needs this mutex merely to
    // read or write FC80-FCFF.
    mutable std::recursive_mutex displayMutex_;
    mutable std::mutex displayWakeMutex_;
    void notifyDisplayWake() {
        // Keep the observer alive across invocation so stopDisplayCpu()
        // cannot destroy the WorkerGroup during a notification.
        std::lock_guard<std::mutex> lock(displayWakeMutex_);
        if(displayWakeObserver_)displayWakeObserver_();
    }
    BYTE bootDip_=0x9f;
    DisplaySubsystem display_;
    DisplayCpu6809 displayCpu_{display_};
    BYTE subCpuControl_=0;
    std::function<void(BYTE)> fd05WriteObserver_;
    std::function<void(bool)> cpuSelectionObserver_;
    std::function<void()> diskAccessObserver_;
    std::function<void()> displayWakeObserver_;
    std::mutex mainWakeMutex_;
    std::function<void()> mainWakeObserver_;
    BYTE displayControl_=0;
    std::array<BYTE,8> displayPalette_{{0,1,2,3,4,5,6,7}};
    mutable std::mutex eventMutex_;
    std::atomic<BYTE> eventStatus_{0};
    BYTE eventControl_=0;
    // PIC-only retry suppression; protected by eventMutex_.
    bool picAttentionClaimed_=false;
    BYTE externalIrqLines_=0;
    std::atomic<BYTE> irqMask_{0};
    BYTE extendedIrqMask_=0;
    // Low 16 bits retain the most recent key; bit 16 is unread data.
    std::atomic<std::uint32_t> mainKey_{0};
    mutable std::mutex ptmMutex_;
    std::atomic<bool> realtimePtm_{false};
    bool realtimePtmPaused_=false; // protected by ptmMutex_
    std::function<void()> ptmWakeObserver_;
    std::atomic<bool> ptmIrqLevel_{false};
    double lastToneHz_=0,lastToneDuty_=0.5;
    std::chrono::steady_clock::time_point realtimePtmLast_{};
    void updatePtmIrqLocked() {
        // Never mutate the 6809 CPU adapter from the PTM thread.
        const auto hz=ptm_->toneHz(),duty=ptm_->toneDuty();
        if(hz!=lastToneHz_ || duty!=lastToneDuty_) {
            lastToneHz_=hz;lastToneDuty_=duty;
            beeper_->setPtmTone(hz,duty);
        }
        const bool level=ptm_->irqRequest();
        if(ptmIrqLevel_.exchange(level,std::memory_order_acq_rel)!=level)
            notifyMainWake();
    }
    void advanceRealtimePtmLocked() {
        if(!realtimePtmEnabled() || realtimePtmPaused_)return;
        const auto now=std::chrono::steady_clock::now();
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(
            now-realtimePtmLast_).count();
        if(ns<=0)return;
        realtimePtmLast_=now;
        ptm_->advanceElapsed(static_cast<std::uint64_t>(ns),1000000000ULL,realtimePtmMaskLocked());
        if(realtimePtmMaskLocked()&4)
            cassette_.advanceElapsed(static_cast<std::uint64_t>(ns),1000000000ULL);
        updatePtmIrqLocked();
    }
    unsigned realtimePtmMaskLocked() const noexcept {
        return cassetteCycleActive() && !cassetteCpuParked_?3u:7u;
    }
    void updateCassetteCycleActiveLocked() {
        const bool active=cassetteCycleTiming_ && cassette_.mounted() && cassette_.motor();
        if(cassetteCycleActive_.exchange(active,std::memory_order_acq_rel)!=active) {
            cassetteCpuParked_=false;
            if(ptmWakeObserver_)ptmWakeObserver_();
        }
    }
    bool cassetteCycleTiming_=false,cassetteCpuParked_=false;
    std::atomic<bool> cassetteCycleActive_{false};
    CassetteDevice cassette_;
    PrinterDevice printer_;
    RomBootCard romBootCard_;
    BubbleDevice bubble_;
    const std::shared_ptr<FloppyDevice> floppy_=std::make_shared<FloppyDevice>();
    const std::shared_ptr<MdcHddDevice> hdd_=std::make_shared<MdcHddDevice>();
    const std::shared_ptr<Usart8251> usart_=std::make_shared<Usart8251>();
    std::shared_ptr<BeeperDevice> beeper_=std::make_shared<BeeperDevice>();
    std::shared_ptr<Ptm6840> ptm_=std::make_shared<Ptm6840>();
};
