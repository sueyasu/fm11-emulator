#pragma once
#include "portable_types.h"
#include <cstdint>
// The upstream C header intentionally uses anonymous structs, a supported
// GCC/Clang C++ extension. Keep the vendored file unmodified and retain
// pedantic diagnostics for all FM-11 code outside this include.
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#include "../../third_party/chips/z80.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

// Instruction boundary adapter for the independently licensed chips Z80.
class Z80Core {
public:
    Z80Core();
    virtual ~Z80Core() = default;
    void resetCpu();
    void executeInstruction();
    void requestIrq();
    void requestNmi();
    WORD instructionPC() const;
    void setPC(WORD address);
    bool halted() const { return fault_ || (pins_ & Z80_HALT) != 0; }
    bool faulted() const {return fault_;}
    std::uint64_t lastCycles() const { return cycles_; }
    z80_t& state() { return cpu_; }
    const z80_t& state() const { return cpu_; }
    BYTE interruptVector = 0xff;
    virtual BYTE readMemory(WORD address);
    virtual void writeMemory(WORD address, BYTE value);
    virtual BYTE readPort(WORD address);
    virtual void writePort(WORD address, BYTE value);
    WORD readWord(WORD address) {
        const BYTE lo = readMemory(address);
        return WORD(lo | (WORD(readMemory(WORD(address+1))) << 8));
    }
    BYTE* memory = nullptr;
private:
    void tick();
    void serviceBus();
    void runToBoundary();
    void interrupt(std::uint64_t signal);
    z80_t cpu_{};
    std::uint64_t pins_ = 0;
    std::uint64_t cycles_ = 0;
    bool boundary_ = false;
    bool inhibitIrq_ = false;
    bool fault_ = false;
    // More than an entire address space of prefixes cannot be a
    // useful single instruction. Bound host work at each call.
    static constexpr std::uint64_t kBoundaryBudget=4u*65536u+64u;
};
