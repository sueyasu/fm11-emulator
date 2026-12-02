// SPDX-License-Identifier: MIT
#pragma once
#include "Six09Core.h"
#include "portable_types.h"
#include <memory>

class Cpu6x09 : public fm11::Six09Bus {
public:
    using WaitState=fm11::Six09Wait;
    explicit Cpu6x09(bool enhanced=false):enhanced_(enhanced) {}
    void selectModel(bool enhanced) {
        if(enhanced_!=enhanced){enhanced_=enhanced;engine_.reset();last_={};}
    }
    bool isEnhanced() const {return enhanced_;}
    void resetEngine() {engine_=std::make_unique<fm11::Six09Core>(*this,enhanced_?fm11::Six09Model::HD6309:fm11::Six09Model::MC6809);last_={};}
    fm11::Six09Registers registers() const {return engine_?engine_->registers():fm11::Six09Registers{};}
    std::uint16_t programCounter() const noexcept {return engine_?engine_->programCounter():0;}
    std::uint8_t conditionCode() const noexcept {return engine_?engine_->conditionCode():0;}
    void setRegisters(const fm11::Six09Registers& r) {ensure();engine_->setRegisters(r);}
    // The core changes its wait state only during reset/step. Keep the
    // returned state in last_ instead of crossing the core API twice per instruction.
    WaitState waitState() const noexcept {return last_.wait;}
    bool atBoundary() const {return !engine_||engine_->atBoundary();}
    unsigned lastCycles() const {return last_.cycles;}
    void setInterruptLines(bool irq,bool firq) {ensure();engine_->setInterruptLines(irq,firq);}
    void latchNmi() {ensure();engine_->setNmi(true);engine_->setNmi(false);}
    fm11::Six09Step stepEngine(unsigned budget=64) {
        ensure();const auto previous=last_.wait;
        last_=engine_->step(budget);
        // A completed SYNC wake is not a foreground instruction. Continue
        // with the next instruction/interrupt in the same board step.
        if(previous==WaitState::Sync && last_.boundary && !last_.interrupt) {
            const auto wakeCycles=last_.cycles;last_=engine_->step(budget);last_.cycles+=wakeCycles;
        }
        return last_;
    }
    fm11::Six09Step pulseInterrupt(unsigned vector) {
        ensure();const auto cc=conditionCode();
        if((vector==0xfff8 && (cc&0x10))||(vector==0xfff6 && (cc&0x40)))return {};
        if(vector==0xfffc)latchNmi();
        else setInterruptLines(vector==0xfff8,vector==0xfff6);
        // NMI may be inhibited before the system stack has been initialized.
        if(!engine_->interruptPending())return {};
        auto result=stepEngine();setInterruptLines(false,false);return result;
    }
private:
    void ensure(){if(!engine_)resetEngine();}
    bool enhanced_;
    std::unique_ptr<fm11::Six09Core> engine_;
    fm11::Six09Step last_{};
};
