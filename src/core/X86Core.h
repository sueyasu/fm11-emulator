#pragma once
#include "CpuCore.h"
#include "X86Bus.h"
#include <array>
#include <cstdint>
#include <cstddef>

// Instruction-level Intel 8088 / NEC V20 core, including V20 8080 mode.
// The core owns CPU state only; all external transactions go through X86Bus.
class X86Core final : public CpuCore {
public:
    X86Core(X86Bus& bus,CpuType variant);
    void reset() override;
    void executeOne() override;
    std::uint32_t pc() const override;
    void irq() override;
    void nmi() override;
    CpuType type() const override {return variant_;}
    std::uint64_t lastExecutionCycles() const override {return lastCycles_;}
    WORD ip() const {return ip_;}
    WORD cs() const {return segments_[1];}
    WORD flags() const {return flags_;}
    WORD reg(unsigned i) const {return regs_.at(i);}
    WORD segment(unsigned i) const {return segments_.at(i);}
    // Isolated single-instruction conformance tests only: no guest reset,
    // interrupts, firmware or I/O devices are involved.
    void setConformanceState(const std::array<WORD,8>& regs,
                             const std::array<WORD,4>& segments,
                             WORD ip,WORD flags) {
        regs_=regs;
        segments_=segments;
        ip_=ip;
        flags_=flags;
        halted_=false;
        emulation8080_=false;
        interruptModeDepth_=0;
        fault_=nullptr;
        irqInhibit_=0;
        segmentOverride_=-1;
        timingRepeatActive_=false;
        idleHintPrefix_=idleHint_=false;
    }
    // A one-shot host scheduling hint, never an architectural CPU state.
    bool takeIdleHint() {
        const bool hint=idleHint_;
        idleHint_=false;
        return hint && !fault_ && !halted_ && !emulation8080_ && !irqInhibit_ &&
               (flags_&0x0300)==0x0200 && !bus_.interruptPending();
    }
    bool halted() const {return halted_ || fault_;}
    const char* faultReason() const {return fault_;}
    // Match executeOne(): an inhibited boundary must still execute once
    // to retire the interrupt shadow.
    bool waitingForInterrupt() const {
        return fault_ || (halted_ && !irqInhibit_ &&
            (!(flags_&0x0200) || !bus_.interruptPending()));
    }
    bool emulation8080() const {return emulation8080_;}
private:
    std::uint32_t physical(WORD seg,WORD off) const;
    // CPU operand accesses (as distinct from instruction fetches).
    BYTE readData8(std::uint32_t address) const;
    void writeData8(std::uint32_t address, BYTE value);
    BYTE readPort8(WORD port) const;
    void writePort8(WORD port, BYTE value);
    BYTE fetch8();
    WORD fetch16();
    void interrupt(BYTE vector);
    void guestFault(const char* reason) noexcept;
    void push16(WORD value);
    WORD pop16();
    struct Operand {
        BYTE reg=0;
        BYTE index=0;
        BYTE segment=0;
        WORD offset=0;
        std::uint32_t address=0;
        bool registerOperand=false;
    };
    Operand decodeModRm();
    BYTE getReg8(unsigned index) const;
    void setReg8(unsigned index,BYTE value);
    BYTE read8(const Operand& op) const;
    WORD read16(const Operand& op) const;
    void write8(const Operand& op,BYTE value);
    void write16(const Operand& op,WORD value);
    void setArithmeticFlags(unsigned lhs,unsigned rhs,unsigned result,unsigned bits,bool subtract);
    void setLogicFlags(unsigned result,unsigned bits);
    bool jumpCondition(unsigned code) const;
    unsigned alu(unsigned operation,unsigned lhs,unsigned rhs,unsigned bits);
    unsigned readOperand(const Operand& op,unsigned bits) const;
    void writeOperand(const Operand& op,unsigned bits,unsigned value);
    unsigned incDec(unsigned lhs,unsigned bits,bool decrement);
    unsigned getReg(unsigned index,unsigned bits) const;
    void setReg(unsigned index,unsigned bits,unsigned value);
    void executeAluModRm(BYTE opcode);
    unsigned shiftRotate(unsigned operation,unsigned value,unsigned bits,unsigned count);
    X86Bus& bus_;
    CpuType variant_;
    std::uint64_t lastCycles_=0;
    bool timingModRmMemory_=false;
    unsigned timingEaCycles_=0;
    unsigned timingShiftCount_=0;
    unsigned timingModRmExtension_=0;
    unsigned timingMultiplyCycles_=0;
    unsigned timingSignedMultiplyCycles_=0;
    unsigned timingDivideCycles_=0;
    bool timingRepeatActive_=false;
    std::array<WORD,8> regs_{};
    std::array<WORD,4> segments_{}; // ES, CS, SS, DS
    WORD ip_=0;
    WORD flags_=0x0002;
    bool idleHintPrefix_=false, idleHint_=false;
    bool halted_=false;
    bool emulation8080_=false;
    enum class ModeFrame : BYTE { NativeInterrupt, EmulationInterrupt, Brkem };
    // Native 8088 needs no mode frames. V20 bookkeeping is bounded
    // by the maximum number of disjoint six-byte frames in a 64KiB stack.
    std::array<ModeFrame,65536/6> interruptModeStack_{};
    std::size_t interruptModeDepth_=0;
    const char* fault_=nullptr;
    unsigned irqInhibit_=0;
    int segmentOverride_=-1; // -1: default, otherwise ES/CS/SS/DS
};
