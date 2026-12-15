// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <memory>

namespace fm11 {
class Six09Bus {
public:
    virtual ~Six09Bus() = default;
    virtual std::uint8_t read(std::uint16_t address) = 0;
    virtual void write(std::uint16_t address, std::uint8_t value) = 0;
    // VMA-invalid cycles must not invoke ordinary I/O callbacks.
    // Opcode dummy reads can be observed separately by a hardware adapter.
    virtual void dummy(std::uint16_t, bool) {}
};
enum class Six09Model { MC6809, HD6309 };
enum class Six09Wait { Running, Sync, Cwai, Fault };
struct Six09Registers {
    std::uint16_t pc=0, s=0, u=0, x=0, y=0, v=0xffff;
    std::uint8_t a=0, b=0, e=0, f=0, dp=0, cc=0, md=0;
    std::uint16_t d() const { return std::uint16_t((a<<8)|b); }
    std::uint16_t w() const { return std::uint16_t((e<<8)|f); }
    std::uint32_t q() const { return (std::uint32_t(d())<<16)|w(); }
};
struct Six09Step {
    unsigned cycles=0;
    bool boundary=true;
    Six09Wait wait=Six09Wait::Running;
    std::uint16_t interrupt=0;
};
class Six09Engine;
class Six09Core {
public:
    Six09Core(Six09Bus&, Six09Model);
    ~Six09Core();
    Six09Core(const Six09Core&)=delete;
    Six09Core& operator=(const Six09Core&)=delete;
    void reset();
    Six09Registers registers() const;
    // Same visible PC/CC as registers(), including suspended TFM.
    std::uint16_t programCounter() const noexcept;
    std::uint8_t conditionCode() const noexcept;
    // Debug/test injection is only permitted at a completed boundary.
    void setRegisters(const Six09Registers&);
    void setInterruptLines(bool irq,bool firq);
    void setIrq(bool);
    void setFirq(bool);
    void setNmi(bool);
    bool atBoundary() const;
    bool interruptPending() const;
    Six09Wait waitState() const;
    // Run until an instruction boundary, wait, or cycle budget yield.
    // A multi-cycle micro-operation may exceed the requested budget.
    Six09Step step(unsigned budget=64);
private:
    std::unique_ptr<Six09Engine> engine_;
};
}
