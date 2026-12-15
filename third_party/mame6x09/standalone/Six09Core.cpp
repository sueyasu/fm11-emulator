// license:BSD-3-Clause
// Derived from MAME m6809/hd6309 at 824aea80301f1f13802a9b32c36d37f4fbdc85e4.
// Copyright holders: Nathan Woods, Tim Lindner, John Butler; see upstream notices.
// FM-11 standalone adaptation; no MAME device framework dependencies.
#include "Six09Internal.h"
#include "Six09Inline.h"
#include <limits>
namespace fm11 {
uint16_t Six09Engine::read_tfr_exg_816_register(uint8_t reg)
{
	uint16_t result;

	switch(reg & 0x0F)
	{
		case  0: result = m_q.r.d;   break;  // D
		case  1: result = m_x.w;     break;  // X
		case  2: result = m_y.w;     break;  // Y
		case  3: result = m_u.w;     break;  // U
		case  4: result = m_s.w;     break;  // S
		case  5: result = m_pc.w;    break;  // PC
		case  8: result = ((uint16_t)0xff00) | m_q.r.a;   break;  // A
		case  9: result = ((uint16_t)0xff00) | m_q.r.b;   break;  // B
		case 10: result = ((uint16_t)m_cc) << 8 | m_cc;   break;  // CC
		case 11: result = ((uint16_t)m_dp) << 8 | m_dp;   break;  // DP
		default: result = 0xffff; break;
	}

	return result;
}


uint16_t Six09Engine::read_exg_168_register(uint8_t reg)
{
	uint16_t result;

	switch(reg & 0x0F)
	{
		case  0: result = m_q.r.d;   break;  // D
		case  1: result = m_x.w;     break;  // X
		case  2: result = m_y.w;     break;  // Y
		case  3: result = m_u.w;     break;  // U
		case  4: result = m_s.w;     break;  // S
		case  5: result = m_pc.w;    break;  // PC
		case  8: result = ((uint16_t)0xff00) | m_q.r.a;   break;  // A
		case  9: result = ((uint16_t)0xff00) | m_q.r.b;   break;  // B
		case 10: result = ((uint16_t)0xff00) | m_cc;   break;  // CC
		case 11: result = ((uint16_t)0xff00) | m_dp;   break;  // DP
		default: result = 0xffff; break;
	}

	return result;
}


//-------------------------------------------------
//  write_exgtfr_register
//-------------------------------------------------

void Six09Engine::write_exgtfr_register(uint8_t reg, uint16_t value)
{
	switch(reg & 0x0F)
	{
		case  0: m_q.r.d = value;    break;  // D
		case  1: m_x.w   = value;    break;  // X
		case  2: m_y.w   = value;    break;  // Y
		case  3: m_u.w   = value;    break;  // U
		case  4: m_s.w   = value;    break;  // S
		case  5: m_pc.w  = value;    break;  // PC
		case  8: m_q.r.a = (uint8_t)value; break;  // A
		case  9: m_q.r.b = (uint8_t)value; break;  // B
		case 10: m_cc    = (uint8_t)value; break;  // CC
		case 11: m_dp    = (uint8_t)value; break;  // DP
	}
}



void Six09Engine::log_illegal() {}
void Six09Engine::execute_one() {
    // Resume continuations locally, without returning through the
    // virtual dispatch in step(). This gate is also used for budget
    // exhaustion, wait states and the HD6309 TFM interrupt restart.
    do {
        switch(pop_state()) {
#include "fm11_m6809.hxx"
        }
fm11_dispatch_exit:
        ;
    } while((m_state!=0 || restart_irq_) && m_icount>0 && !waiting());
}
void Six09Engine::reset() {
    m_pc.w=m_ppc.w=m_s.w=m_u.w=m_x.w=m_y.w=m_temp.w=m_ea.w=0;
    m_q.q=0; m_dp=0; m_cc=CC_I|CC_F; m_opcode=0;
    m_reg8=nullptr; m_reg16=nullptr; m_reg=0;
    m_nmi_line=m_nmi_asserted=m_firq_line=m_irq_line=m_lds_encountered=false;
    m_state=0; tfm_active_=restart_irq_=false; m_cond=m_free_run=false; m_icount=0;
    m_addressing_mode=ADDRESSING_MODE_IMMEDIATE; wait_=Six09Wait::Running;
    // Read reset vector immediately, matching the FM-11 reset contract.
    const auto hi=bus_.read(VECTOR_RESET_FFFE);
    m_pc.w=uint16_t((uint16_t(hi)<<8)|bus_.read(0xffff));
}
Six09Registers Six09Engine::registers() const {
    Six09Registers r;
    r.pc=programCounter();r.s=m_s.w;r.u=m_u.w;r.x=m_x.w;r.y=m_y.w;
    r.a=m_q.r.a;r.b=m_q.r.b;r.dp=m_dp;r.cc=m_cc;
    return r;
}
void Six09Engine::setRegisters(const Six09Registers& r) {
    if(m_state || waiting())throw std::logic_error("register injection during suspended instruction");
    m_pc.w=r.pc;m_s.w=r.s;m_u.w=r.u;m_x.w=r.x;m_y.w=r.y;
    m_q.r.a=r.a;m_q.r.b=r.b;m_dp=r.dp;m_cc=r.cc;
    m_lds_encountered=true;
}
// Inline the shared bookkeeping into each model's step implementation.
// The HD6309 implementation lives in Six09Enhanced.cpp; these helpers
// are defined in Six09Internal.h so neither path needs extra calls.
Six09Step Six09Engine::step(unsigned budget) {
    if(!beginStep(budget))return {0,false,wait_};
    try {execute_one();}
    catch(const Six09DecodeFault&) {containDecodeFault();}
    return finishStep(budget);
}
Six09Core::Six09Core(Six09Bus& bus,Six09Model model) {
    if(model==Six09Model::HD6309)engine_=std::make_unique<Six09Enhanced>(bus);
    else engine_=std::make_unique<Six09Engine>(bus);
    engine_->reset();
}
Six09Core::~Six09Core()=default;
void Six09Core::reset(){engine_->reset();}
Six09Registers Six09Core::registers()const{return engine_->registers();}
std::uint16_t Six09Core::programCounter()const noexcept{return engine_->programCounter();}
std::uint8_t Six09Core::conditionCode()const noexcept{return engine_->conditionCode();}
void Six09Core::setRegisters(const Six09Registers& r){engine_->setRegisters(r);}
void Six09Core::setInterruptLines(bool irq,bool firq){engine_->setInterruptLines(irq,firq);}
void Six09Core::setIrq(bool v){engine_->setIrq(v);}
void Six09Core::setFirq(bool v){engine_->setFirq(v);}
void Six09Core::setNmi(bool v){engine_->setNmi(v);}
bool Six09Core::atBoundary()const{return engine_->atBoundary();}
bool Six09Core::interruptPending()const{return engine_->interruptPending();}
Six09Wait Six09Core::waitState()const{return engine_->waitState();}
Six09Step Six09Core::step(unsigned budget){return engine_->step(budget);}
}
