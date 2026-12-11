#pragma once
#include "DisplaySubsystem.h"
#include "Cpu6x09.h"
#include <cstdint>
#include <atomic>
#include <functional>
#include <utility>

// The display CPU is a separate MC6809 with its own address space, not
// another main CPU card. All memory cycles reach the display subsystem.
class DisplayCpu6809 final : public Cpu6x09 {
public:
    explicit DisplayCpu6809(DisplaySubsystem& display):Cpu6x09(false),display_(display) {}
    BYTE read(WORD address) override {
        const BYTE value=display_.readMemory(address);
        if(address==0xafe0 && (value&1))readyWait_=true;
        if(idleTraceEnabled_) {
            // READY reads arm the wait latch; other device reads
            // are also conservatively excluded from heuristic idle scans.
            if(address>=0xa000 && address<0xb000)
                idleTraceUnsafe_=true;
            idleTraceReads_^=(std::uint64_t(address)<<8)|value;
            idleTraceReads_*=1099511628211ULL;
        }
        if(memoryAccessObserver_)memoryAccessObserver_(address,false,value);
        return value;
    }
    void write(WORD address,BYTE value) override {
        if(idleTraceEnabled_)idleTraceUnsafe_=true;
        display_.writeMemory(address,value);
        if(address==0xafe0 && (value&1))readyWait_=true;
        if(memoryAccessObserver_)memoryAccessObserver_(address,true,value);
    }
    void setMemoryAccessObserver(std::function<void(WORD,bool,BYTE)> fn) {
        memoryAccessObserver_=std::move(fn);
    }
    void set6309Enabled(bool enabled) {selectModel(enabled);}
    bool is6309Enabled() const {return isEnhanced();}
    void resetCpu() {
        readyWait_=false;
        resetEngine();
        nmiPhaseNs_=0;
        nmiPending_=false;
        keyboardTickPending_=false;
        interruptActivity_=0;
    }
    void setInstructionObserver(std::function<void(std::uint16_t)> fn) {instructionObserver_=std::move(fn);}
    // Exactly one timebase owner: deterministic scheduler or realtime
    // timer worker. Reset only after both workers are quiescent.
    // Only the mask and pending latches cross threads.
    static constexpr std::uint64_t nmiPeriodNs=20000000;
    bool advanceNmiTime(std::uint64_t ns) {
        const auto sum=nmiPhaseNs_+ns%nmiPeriodNs;
        const auto ticks=ns/nmiPeriodNs+sum/nmiPeriodNs;
        nmiPhaseNs_=sum%nmiPeriodNs;
        // Reset masks the source until the first AFE0 write. Hardware
        // HALT delays delivery, but does not stop the periodic source.
        // MC6809/MC6809E Programming Manual 1.11.10.1 and 1.11.13:
        // NMI is edge-sensitive and latched during HALT, not a FIFO.
        // Coalesce all unserviced edges while retaining source phase.
        if(ticks && !display_.nmiMask()) {
            // Notify only when at least one independent latch transitions
            // from idle to pending. HALT can leave NMI pending while the
            // keyboard scan latch is consumed and rearmed every period.
            const bool keyboardNew=!keyboardTickPending_.exchange(true,std::memory_order_acq_rel);
            const bool nmiNew=!nmiPending_.exchange(true,std::memory_order_acq_rel);
            return keyboardNew || nmiNew;
        }
        return false;
    }
    // Called only by the current timebase owner, like advanceNmiTime.
    std::uint64_t nextNmiEventNanoseconds() const {
        return nmiPeriodNs-nmiPhaseNs_;
    }
    // CPU-owner-only activity counter: interrupt handlers can return
    // to the idle BRA without executing a foreground scan.
    std::uint64_t interruptActivity() const {return interruptActivity_;}
    bool nmiPending() const {return nmiPending_.load(std::memory_order_acquire);}
    // Called under the display bus lock when FD05 asserts external HALT.
    void clearReadyWait() {readyWait_=false;}
    // Inspect under the display bus lock, at an instruction boundary.
    bool readyWaiting() const {return readyWait_ && atBoundary();}
    bool executeOne() {
        // Keyboard scanning is a peripheral operation, not a sub-CPU
        // instruction. Keep it running even with the CPU held in HALT.
        if(keyboardTickPending_.load(std::memory_order_acquire) &&
           keyboardTickPending_.exchange(false,std::memory_order_acq_rel))
            display_.processKeyCode();
        if(display_.haltRequested())return false;
        const bool irq=display_.subIrqPending();
        const bool firq=display_.subFirqPending();
        const bool nmi=nmiPending_.load(std::memory_order_acquire) && !display_.nmiMask();
        // v128's AFE0 READY wait is released by a raw interrupt request,
        // even if the CPU masks that interrupt. HALT has priority and
        // must not consume a pending NMI. Never manufacture an interrupt
        // or alter the architectural SYNC/CWAI state.
        if(readyWait_ && atBoundary()) {
            if(!irq && !firq && !nmi)return false;
            readyWait_=false;
        }
        setInterruptLines(irq,firq);
        // Most instructions have no pending NMI. Avoid a locked RMW in
        // that case; the exchange still atomically consumes a pending edge.
        if(nmiPending_.load(std::memory_order_acquire) && !display_.nmiMask() &&
           nmiPending_.exchange(false,std::memory_order_acq_rel)) {
            latchNmi();
        }
        if(instructionObserver_ && atBoundary())instructionObserver_(programCounter());
        display_.beginCpuInstruction(programCounter());
        fm11::Six09Step result;
        try {
            result=stepEngine();
        } catch(...) {
            display_.endCpuInstruction();
            throw;
        }
        if(result.interrupt)++interruptActivity_;
        display_.endCpuInstruction();
        return result.cycles!=0;
    }
    void enableIdleTrace(bool enabled) {idleTraceEnabled_=enabled;}
    void beginIdleTrace() {idleTraceUnsafe_=false;idleTraceReads_=14695981039346656037ULL;}
    bool idleTraceUnsafe() const {return idleTraceUnsafe_;}
    std::uint64_t idleTraceReads() const {return idleTraceReads_;}
    std::uint16_t pc() const {return programCounter();}
private:
    bool readyWait_=false;
    bool idleTraceEnabled_=false,idleTraceUnsafe_=false;
    std::uint64_t idleTraceReads_=0;
    std::uint64_t nmiPhaseNs_=0;
    std::uint64_t interruptActivity_=0;
    std::atomic<bool> nmiPending_{false};
    std::atomic<bool> keyboardTickPending_{false};
    DisplaySubsystem& display_;
    std::function<void(WORD,bool,BYTE)> memoryAccessObserver_;
    std::function<void(std::uint16_t)> instructionObserver_;
};
