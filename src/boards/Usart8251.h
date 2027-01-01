#pragma once
#include "portable_types.h"
#include <cstdint>
#include <atomic>
#include <deque>
#include <limits>
#include <chrono>
#include <mutex>
#include <functional>
#include <algorithm>
#include <utility>

// Intel 8251A shared on the FM-11 system board (FD06 data, FD07 control).
// The default byte-complete PTY transport is retained for compatibility.
// When setBaudRate() supplies a nonzero line rate, advanceNanoseconds()
// drives distinct Tx holding/shift and Rx holding/shift registers.
class Usart8251 {
public:
    enum class ControlPhase { Mode, Sync1, Sync2, Command };
    void reset() { Access access(*this); access.changed=true;
        input_.clear(); output_.clear();
        ++hostControlRevision_;
        mode_=command_=sync1_=sync2_=errors_=0;
        phase_=ControlPhase::Mode;
        txIrqEnabled_=true;
        cts_=dsr_=dcd_=true;
        syncDetected_=false;
        txHoldingFull_=txShiftBusy_=rxHoldingFull_=rxShiftBusy_=false;
        txTimeLeft_=rxTimeLeft_=0;
        // The physical clock comes from external DIP circuitry and is not
        // reset when the USART itself receives a RESET signal.
    }
    void setTxIrqEnabled(bool enabled) { Access access(*this);txIrqEnabled_=enabled;}
    // External Communication DIP SW2: policy persists through USART reset.
    void requireCarrierAndDsr(bool required) { Access access(*this);requireCarrierAndDsr_=required;}
    bool carrierAndDsrRequired() const { Access access(*this);return requireCarrierAndDsr_;}
    bool carrierAndDsrPresent() const { Access access(*this);return dcd_ && dsr_;}
    void setModemInputs(bool cts,bool dsr,bool dcd=true) { Access access(*this);
        cts_=cts;dsr_=dsr;dcd_=dcd;
    }
    // Zero selects the original instantaneous host transport.
    // This is a *line* baud rate after the 8251 mode's x1/x16/x64 division.
    void setBaudRate(unsigned baud) { Access access(*this); access.changed=true;
        clockHz_=0;
        physicalTxClock_=false;
        baud_=baud;
        clockConfigured_.store(baud!=0,std::memory_order_release);
        last_=Clock::now();
        txHoldingFull_=txShiftBusy_=rxHoldingFull_=rxShiftBusy_=false;
        txTimeLeft_=rxTimeLeft_=0;
        input_.clear();
        output_.clear();
    }
    // External DIP oscillator is upstream of the programmable 8251
    // x1/x16/x64 divider; unlike setBaudRate this is mode sensitive.
    // Physical TTY receives already completed wire frames. Pace guest TX
    // separately to prevent a fast guest from filling Linux's output queue
    // before it can observe a remote XOFF.
    void setExternalClockHz(unsigned hz,bool physicalTxOnly=false) { Access access(*this); access.changed=true;
        clockHz_=hz;baud_=0;
        physicalTxClock_=hz!=0 && physicalTxOnly;
        clockConfigured_.store(hz!=0,std::memory_order_release);
        last_=Clock::now();
        txHoldingFull_=txShiftBusy_=rxHoldingFull_=rxShiftBusy_=false;
        txTimeLeft_=rxTimeLeft_=0;
        input_.clear();output_.clear();
    }
    // Fast rejection for the common immediate byte transport. Mode
    // dependent divisors still use baudRate() under the device lock.
    bool hasClock() const {return clockConfigured_.load(std::memory_order_acquire);}
    unsigned externalClockHz() const { Access access(*this);return clockHz_;}
    unsigned baudRate() const { Access access(*this);
        return baudRateUnlocked();
    }
    // The serial frontend provides completed host characters. In clocked
    // mode this is the pre-receiver wire queue, not the read-data register.
    void receive(BYTE value,BYTE errors=0) { Access access(*this); access.changed=true;
        input_.push_back({value,static_cast<BYTE>(errors&0x38)});
    }
    bool hostOutputReady() const { Access access(*this);return !output_.empty();}
    std::uint64_t hostControlRevision() const { Access access(*this);return hostControlRevision_;}
    void setHostOutputObserver(std::function<void()> fn) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        hostOutputWake_=std::move(fn);
    }
    bool takeOutput(BYTE& value) { Access access(*this);
        if(output_.empty())return false;
        value=output_.front();output_.pop_front();return true;
    }
    BYTE status() const { Access access(*this);
        BYTE result=static_cast<BYTE>(errors_ | (dsr_?0x80:0));
        if(txReadyUnlocked())result|=0x01;
        if(rxReadyUnlocked()) {
            result|=0x02;
            if(!rxClockedUnlocked())result|=input_.front().errors;
        }
        if(transmitterEmpty())result|=0x04;
        if(syncDetected_)result|=0x40;
        return result;
    }
    BYTE readData() { Access access(*this);
        if(!rxReadyUnlocked())return 0;
        if(rxClockedUnlocked()) {
            rxHoldingFull_=false;
            return rxHolding_;
        }
        const BYTE value=input_.front().value;
        errors_|=input_.front().errors;
        input_.pop_front();
        return value;
    }
    void writeData(BYTE value) { Access access(*this); access.changed=true;
        if(!txReadyUnlocked())return;
        if(!baudRateUnlocked()) {
            publishHostOutput(value);
            return;
        }
        // First write goes directly into the free shift register. One more
        // byte can be staged in the CPU-facing data buffer.
        if(!txShiftBusy_)startTransmit(value);
        else {txHolding_=value;txHoldingFull_=true;}
    }
    void writeCommand(BYTE value) { Access access(*this); access.changed=true;
        ++hostControlRevision_;
        switch(phase_) {
        case ControlPhase::Mode:
            mode_=value;
            phase_=(mode_&0x03)?ControlPhase::Command:ControlPhase::Sync1;
            return;
        case ControlPhase::Sync1:
            sync1_=value;
            phase_=(mode_&0x80)?ControlPhase::Command:ControlPhase::Sync2;
            return;
        case ControlPhase::Sync2:
            sync2_=value;
            phase_=ControlPhase::Command;
            return;
        case ControlPhase::Command:
            if(value&0x40) {
                mode_=command_=errors_=0;
                phase_=ControlPhase::Mode;
                syncDetected_=false;
                txHoldingFull_=txShiftBusy_=rxHoldingFull_=rxShiftBusy_=false;
                txTimeLeft_=rxTimeLeft_=0;
                return;
            }
            if(value&0x10)errors_=0;
            if(value&0x80)syncDetected_=false;
            command_=static_cast<BYTE>(value&~0x10u);
            return;
        }
    }
    // FM-11 USARTIrq uses the same bit assignments as FD02:
    // bit 1 = TxRDY with TxEN, bit 2 = RxRDY.
    BYTE irqSources() const { Access access(*this);
        return irqSourcesUnlocked();
    }
    // Published level, not a clock advance. Safe for CPU polling when
    // the machine's realtime worker owns clock advancement, or in
    // deterministic/immediate mode. Guest register accesses retain Access.
    BYTE publishedIrqSources() const noexcept {
        return publishedIrq_.load(std::memory_order_acquire);
    }
    bool irqRequest() const { Access access(*this);return irqSourcesUnlocked()!=0;}
    bool txReady() const { Access access(*this);return txReadyUnlocked();}
    bool rxReady() const { Access access(*this);return rxReadyUnlocked();}
    // Advance only when an external baud clock is configured. The default
    // frontend has no timing source yet and retains its immediate behavior.
    void advanceNanoseconds(std::uint64_t nanoseconds) { Access access(*this);
        if(realtime_)return;
        advanceUnlocked(nanoseconds);
    }
    ControlPhase phase() const { Access access(*this);return phase_;}
    BYTE mode() const { Access access(*this);return mode_;}
    BYTE command() const { Access access(*this);return command_;}
    BYTE sync1() const { Access access(*this);return sync1_;}
    BYTE sync2() const { Access access(*this);return sync2_;}
    bool dcd() const { Access access(*this);return dcd_;}
    bool cts() const { Access access(*this);return cts_;}
    bool dsr() const { Access access(*this);return dsr_;}
    // Command bits 1 (DTR) and 5 (RTS) are output levels, unlike the
    // CTS/DSR inputs. They become inactive on an internal reset.
    bool dtr() const { Access access(*this);
        return phase_==ControlPhase::Command && (command_&0x02)!=0;
    }
    bool rts() const { Access access(*this);
        return phase_==ControlPhase::Command && (command_&0x20)!=0;
    }
    bool sendingBreak() const { Access access(*this);
        return phase_==ControlPhase::Command && (command_&0x08)!=0;
    }
    void signalReceiveError(bool parity,bool overrun,bool framing) { Access access(*this);
        if(parity)errors_|=0x08;
        if(overrun)errors_|=0x10;
        if(framing)errors_|=0x20;
    }
    void setSyncDetected(bool detected) { Access access(*this);syncDetected_=detected;}
    using Clock=std::chrono::steady_clock;
    void setWakeObserver(std::function<void()> fn) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        wake_=std::move(fn);
    }
    void startRealtime(bool paused=false) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        realtime_=true; paused_=paused; last_=Clock::now();
    }
    void stopRealtime() {
        Access access(*this);
        realtime_=false; paused_=false;
    }
    void pauseRealtime() {
        Access access(*this);
        paused_=true;
    }
    void resumeRealtime() {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        last_=Clock::now(); paused_=false;
    }
    bool realtimeEnabled() const {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        return realtime_;
    }
    Clock::time_point nextRealtimeDeadline() {
        Access access(*this);
        if(!realtime_ || paused_ || !baudRateUnlocked() ||
           phase_!=ControlPhase::Command)return Clock::time_point::max();
        auto ns=std::numeric_limits<std::uint64_t>::max();
        if(txShiftBusy_)ns=txTimeLeft_;
        if(rxClockedUnlocked() && (command_&4)) {
            if(rxShiftBusy_)ns=std::min(ns,rxTimeLeft_);
            else if(!input_.empty())ns=std::min(ns,frameNanoseconds());
        }
        if(ns==std::numeric_limits<std::uint64_t>::max())
            return Clock::time_point::max();
        return last_+std::chrono::ceil<Clock::duration>(std::chrono::nanoseconds(ns));
    }
private:
    // Called only under Access/the device lock. The public boundary
    // performs catch-up once, so these helpers need no recursive locking.
    unsigned baudRateUnlocked() const {
        if(!clockHz_)return baud_;
        const unsigned divider=(mode_&3)==2?16:(mode_&3)==3?64:1;
        return clockHz_/divider;
    }
    bool rxClockedUnlocked() const {
        return !physicalTxClock_ && baudRateUnlocked()!=0;
    }
    bool txReadyUnlocked() const {
        return phase_==ControlPhase::Command && (command_&0x01) && cts_ &&
               !(command_&0x08) && (!baudRateUnlocked() || !txHoldingFull_) &&
               (!physicalTxClock_ || output_.empty());
    }
    bool rxReadyUnlocked() const {
        return phase_==ControlPhase::Command && (command_&0x04) &&
               (!requireCarrierAndDsr_ || (dcd_ && dsr_)) &&
               (rxClockedUnlocked() ? rxHoldingFull_ : !input_.empty());
    }
    BYTE irqSourcesUnlocked() const {
        return static_cast<BYTE>(((txIrqEnabled_ && txReadyUnlocked())?0x02:0) |
                                 (rxReadyUnlocked()?0x04:0));
    }
    // Serialize public accesses with the worker. Nested accessors must
    // not advance time twice. Catch-up precedes mutations, so new input
    // cannot be credited with elapsed time before its arrival.
    struct Access {
        explicit Access(const Usart8251& uart):
            uart(const_cast<Usart8251&>(uart)),lock(uart.mutex_) {
            if(this->uart.depth_++==0)this->uart.catchUp();
        }
        ~Access() {
            if(--uart.depth_==0) {
                // Publish after all mutations and catch-up, before notifying
                // the worker. Do not rely on changed: reads can consume RX,
                // and modem inputs / Tx policy can also change IRQ levels.
                const BYTE irq=uart.irqSourcesUnlocked();
                const BYTE previous=uart.publishedIrq_.load(std::memory_order_relaxed);
                if(previous!=irq)
                    uart.publishedIrq_.store(irq,std::memory_order_release);
                if((changed || previous!=irq) && uart.realtime_ && uart.wake_)
                    uart.wake_();
            }
        }
        Usart8251& uart;
        std::unique_lock<std::recursive_mutex> lock;
        bool changed=false;
    };
    void catchUp() {
        if(!realtime_ || paused_ || (!baud_ && !clockHz_))return;
        const auto now=Clock::now();
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(now-last_).count();
        if(ns<=0)return;
        last_+=std::chrono::duration_cast<Clock::duration>(std::chrono::nanoseconds(ns));
        advanceUnlocked(static_cast<std::uint64_t>(ns));
    }
    void advanceUnlocked(std::uint64_t nanoseconds) {
        if(!baudRateUnlocked() || phase_!=ControlPhase::Command || !nanoseconds)return;
        advanceTransmit(nanoseconds);
        if(rxClockedUnlocked())advanceReceive(nanoseconds);
    }
    mutable std::recursive_mutex mutex_;
    unsigned depth_=0;
    bool realtime_=false,paused_=false;
    Clock::time_point last_{};
    std::function<void()> wake_;
    std::uint64_t frameNanoseconds() const {
        // Use half-bits so that async 1.5 stop bits are representable.
        // Bits 2-3: 5..8 data, bit 4: parity, bits 6-7: stop count.
        const unsigned dataBits=5+((mode_>>2)&3);
        const unsigned parity=(mode_&0x10)?1:0;
        const bool async=(mode_&0x03)!=0;
        unsigned halfBits=2*(dataBits+parity+(async?1:0));
        if(async) {
            switch((mode_>>6)&3) {
            case 1:halfBits+=2;break;
            case 2:halfBits+=3;break;
            case 3:halfBits+=4;break;
            default:break; // invalid stop setting: no invented stop bits
            }
        }
        // Round up: a frame cannot finish earlier than its final bit.
        const auto lineBaud=baudRateUnlocked();
        return (static_cast<std::uint64_t>(halfBits)*500000000ULL+lineBaud-1)/lineBaud;
    }
    void startTransmit(BYTE value) {
        txShift_=value;
        txShiftBusy_=true;
        txTimeLeft_=frameNanoseconds();
    }
    void advanceTransmit(std::uint64_t elapsed) {
        while(txShiftBusy_ && elapsed>=txTimeLeft_) {
            elapsed-=txTimeLeft_;
            publishHostOutput(txShift_);
            txShiftBusy_=false;
            txTimeLeft_=0;
            if(txHoldingFull_) {
                const BYTE value=txHolding_;
                txHoldingFull_=false;
                startTransmit(value);
            }
        }
        if(txShiftBusy_)txTimeLeft_-=elapsed;
    }
    void advanceReceive(std::uint64_t elapsed) {
        if(!(command_&0x04))return;
        while(true) {
            if(!rxShiftBusy_) {
                if(input_.empty())return;
                rxShift_=input_.front().value;
                rxShiftErrors_=input_.front().errors;
                input_.pop_front();
                rxShiftBusy_=true;
                rxTimeLeft_=frameNanoseconds();
            }
            if(elapsed<rxTimeLeft_) {
                rxTimeLeft_-=elapsed;
                return;
            }
            elapsed-=rxTimeLeft_;
            rxShiftBusy_=false;
            rxTimeLeft_=0;
            if(rxHoldingFull_)errors_|=0x10; // receive overrun, newest wins
            rxHolding_=rxShift_;
            errors_|=rxShiftErrors_;
            rxHoldingFull_=true;
            if(!elapsed)return;
        }
    }
    void publishHostOutput(BYTE value) {
        const bool wasEmpty=output_.empty();
        output_.push_back(value);
        if(wasEmpty && hostOutputWake_)hostOutputWake_();
    }
    std::uint64_t hostControlRevision_=0;
    std::function<void()> hostOutputWake_;
    bool transmitterEmpty() const {
        return baudRateUnlocked() ? (!txShiftBusy_ && !txHoldingFull_ &&
               (!physicalTxClock_ || output_.empty())) : output_.empty();
    }
    struct RxByte {BYTE value,errors;};
    std::deque<RxByte> input_;
    std::deque<BYTE> output_;
    BYTE mode_=0,command_=0,sync1_=0,sync2_=0,errors_=0;
    BYTE txHolding_=0,txShift_=0,rxHolding_=0,rxShift_=0,rxShiftErrors_=0;
    ControlPhase phase_=ControlPhase::Mode;
    bool txIrqEnabled_=true,cts_=true,dsr_=true,dcd_=true;
    bool requireCarrierAndDsr_=false;
    bool syncDetected_=false;
    bool txHoldingFull_=false,txShiftBusy_=false,rxHoldingFull_=false,rxShiftBusy_=false;
    unsigned baud_=0,clockHz_=0;
    bool physicalTxClock_=false;
    std::atomic<bool> clockConfigured_{false};
    std::atomic<BYTE> publishedIrq_{0};
    std::uint64_t txTimeLeft_=0,rxTimeLeft_=0;
};
