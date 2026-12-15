#define CHIPS_IMPL
#include "Z80Core.h"

Z80Core::Z80Core() { resetCpu(); }

void Z80Core::resetCpu() {
    pins_ = z80_reset(&cpu_);
    // Preserve the FM-11 emulator's deterministic reset register values.
    // Real hardware does not specify all general register reset values.
    cpu_.af = cpu_.bc = cpu_.de = cpu_.hl = 0;
    cpu_.af2 = cpu_.bc2 = cpu_.de2 = cpu_.hl2 = 0;
    cpu_.ix = cpu_.iy = cpu_.sp = cpu_.wz = 0;
    interruptVector = 0xff;
    cycles_ = 0;
    fault_ = false;
    boundary_ = false;
    inhibitIrq_ = false;
}

WORD Z80Core::instructionPC() const {
    return boundary_ ? Z80_GET_ADDR(pins_) : cpu_.pc;
}

void Z80Core::setPC(WORD address) {
    pins_ = z80_prefetch(&cpu_, address);
    boundary_ = false;
    inhibitIrq_ = false;
}

BYTE Z80Core::readMemory(WORD address) { return memory ? memory[address] : 0xff; }
void Z80Core::writeMemory(WORD address, BYTE value) { if(memory) memory[address] = value; }
BYTE Z80Core::readPort(WORD) { return 0xff; }
void Z80Core::writePort(WORD, BYTE) {}

void Z80Core::serviceBus() {
    const WORD address = Z80_GET_ADDR(pins_);
    if (pins_ & Z80_MREQ) {
        if (pins_ & Z80_RD) {
            const BYTE value = readMemory(address);
            Z80_SET_DATA(pins_, value);
        } else if (pins_ & Z80_WR) {
            writeMemory(address, Z80_GET_DATA(pins_));
        }
    } else if (pins_ & Z80_IORQ) {
        if (pins_ & Z80_M1) {
            Z80_SET_DATA(pins_, interruptVector);
        } else if (pins_ & Z80_RD) {
            const BYTE value = readPort(address);
            Z80_SET_DATA(pins_, value);
        } else if (pins_ & Z80_WR) {
            writePort(address, Z80_GET_DATA(pins_));
        }
    }
}

void Z80Core::tick() {
    serviceBus();
    pins_ = z80_tick(&cpu_, pins_);
}

void Z80Core::runToBoundary() {
    cycles_ = 0;
    do {
        tick();
        ++cycles_;
    } while (!z80_opdone(&cpu_) && cycles_<kBoundaryBudget);
    boundary_ = z80_opdone(&cpu_);
    if(!boundary_)fault_=true;
}

void Z80Core::executeInstruction() {
    if(fault_) {cycles_=0;return;}
    // chips overlaps the next opcode fetch with the preceding instruction.
    // Defer servicing that fetch until the next call: another FM-11 CPU may
    // own the shared bus after the instruction just completed.
    if (!boundary_) {
        tick();
        boundary_ = true;
    }
    // Record the instruction's actual M1 fetches, not extra guest reads.
    // DD/FD may precede EI; ED and CB select different opcode spaces.
    cycles_ = 0;
    bool base = true;
    bool ei = false;
    do {
        serviceBus();
        if (base && (pins_ & (Z80_M1|Z80_MREQ|Z80_RD)) ==
                    (Z80_M1|Z80_MREQ|Z80_RD)) {
            const BYTE op = Z80_GET_DATA(pins_);
            if (op == 0xcb || op == 0xed) base = false;
            else if (op != 0xdd && op != 0xfd) {
                ei = op == 0xfb;
                base = false;
            }
        }
        pins_ = z80_tick(&cpu_, pins_);
        ++cycles_;
    } while (!z80_opdone(&cpu_) && cycles_<kBoundaryBudget);
    boundary_ = z80_opdone(&cpu_);
    if(!boundary_)fault_=true;
    inhibitIrq_ = ei;
}

void Z80Core::interrupt(std::uint64_t signal) {
    if(fault_)return;
    // Re-enter the upstream fetch boundary with the requested interrupt,
    // without performing the already scheduled ordinary opcode read.
    const WORD address = instructionPC();
    const bool wasHalted = halted();
    pins_ = z80_prefetch(&cpu_, address);
    if (wasHalted) pins_ |= Z80_HALT;
    cpu_.int_bits = signal;
    pins_ = z80_tick(&cpu_, pins_);
    boundary_ = false;
    runToBoundary();
    inhibitIrq_ = false;
}

void Z80Core::requestIrq() {
    if (cpu_.iff1 && !inhibitIrq_) interrupt(Z80_INT);
}

void Z80Core::requestNmi() { interrupt(Z80_NMI); }
