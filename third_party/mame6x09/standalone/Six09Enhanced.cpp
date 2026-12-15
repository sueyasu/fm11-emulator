// license:BSD-3-Clause
// Derived from MAME m6809/hd6309 at 824aea80301f1f13802a9b32c36d37f4fbdc85e4.
// Copyright holders: Nathan Woods, Tim Lindner, John Butler; see upstream notices.
// FM-11 standalone adaptation; no MAME device framework dependencies.
#include "Six09Internal.h"
#include "Six09Inline.h"
namespace fm11 {
inline uint8_t Six09Enhanced::read_operand()
{
	switch(m_addressing_mode)
	{
		case ADDRESSING_MODE_EA:            return read_memory(m_ea.w);
		case ADDRESSING_MODE_IMMEDIATE:     return read_opcode_arg();
		case ADDRESSING_MODE_REGISTER_A:    return m_q.r.a;
		case ADDRESSING_MODE_REGISTER_B:    return m_q.r.b;
		case ADDRESSING_MODE_REGISTER_E:    return m_q.r.e;
		case ADDRESSING_MODE_REGISTER_F:    return m_q.r.f;
		default:                            fatalerror("Unexpected");
	}
}


//-------------------------------------------------
//  read_operand
//-------------------------------------------------

inline uint8_t Six09Enhanced::read_operand(int ordinal)
{
	switch(m_addressing_mode)
	{
		case ADDRESSING_MODE_EA:            return read_memory(m_ea.w + ordinal);
		case ADDRESSING_MODE_IMMEDIATE:     return read_opcode_arg();
		case ADDRESSING_MODE_REGISTER_D:    return (ordinal & 1) ? m_q.r.b : m_q.r.a;
		case ADDRESSING_MODE_REGISTER_W:    return (ordinal & 1) ? m_q.r.f : m_q.r.e;
		case ADDRESSING_MODE_REGISTER_X:    return (ordinal & 1) ? m_x.b.l : m_x.b.h;
		case ADDRESSING_MODE_REGISTER_Y:    return (ordinal & 1) ? m_y.b.l : m_y.b.h;
		case ADDRESSING_MODE_REGISTER_U:    return (ordinal & 1) ? m_u.b.l : m_u.b.h;
		case ADDRESSING_MODE_REGISTER_S:    return (ordinal & 1) ? m_s.b.l : m_s.b.h;
		case ADDRESSING_MODE_REGISTER_V:    return (ordinal & 1) ? m_v.b.l : m_v.b.h;
		case ADDRESSING_MODE_REGISTER_PC:   return (ordinal & 1) ? m_pc.b.l : m_pc.b.h;
		case ADDRESSING_MODE_ZERO:          return 0x00;
		default:                            fatalerror("Unexpected");
	}
}


//-------------------------------------------------
//  write_operand
//-------------------------------------------------

inline void Six09Enhanced::write_operand(uint8_t data)
{
	switch(m_addressing_mode)
	{
		case ADDRESSING_MODE_EA:            write_memory(m_ea.w, data);     break;
		case ADDRESSING_MODE_REGISTER_A:    m_q.r.a = data;                 break;
		case ADDRESSING_MODE_REGISTER_B:    m_q.r.b = data;                 break;
		case ADDRESSING_MODE_REGISTER_E:    m_q.r.e = data;                 break;
		case ADDRESSING_MODE_REGISTER_F:    m_q.r.f = data;                 break;
		case ADDRESSING_MODE_ZERO:                                          break;
		default:                            fatalerror("Unexpected");
	}
}


//-------------------------------------------------
//  write_operand
//-------------------------------------------------

inline void Six09Enhanced::write_operand(int ordinal, uint8_t data)
{
	switch(m_addressing_mode)
	{
		case ADDRESSING_MODE_EA:            write_memory(m_ea.w + ordinal, data);               break;
		case ADDRESSING_MODE_REGISTER_D:    *((ordinal & 1) ? &m_q.r.b : &m_q.r.a) = data;      break;
		case ADDRESSING_MODE_REGISTER_W:    *((ordinal & 1) ? &m_q.r.f : &m_q.r.e) = data;      break;
		case ADDRESSING_MODE_REGISTER_X:    *((ordinal & 1) ? &m_x.b.l : &m_x.b.h) = data;      break;
		case ADDRESSING_MODE_REGISTER_Y:    *((ordinal & 1) ? &m_y.b.l : &m_y.b.h) = data;      break;
		case ADDRESSING_MODE_REGISTER_U:    *((ordinal & 1) ? &m_u.b.l : &m_u.b.h) = data;      break;
		case ADDRESSING_MODE_REGISTER_S:    *((ordinal & 1) ? &m_s.b.l : &m_s.b.h) = data;      break;
		case ADDRESSING_MODE_REGISTER_V:    *((ordinal & 1) ? &m_v.b.l : &m_v.b.h) = data;      break;
		case ADDRESSING_MODE_REGISTER_PC:   *((ordinal & 1) ? &m_pc.b.l : &m_pc.b.h) = data;    break;
		case ADDRESSING_MODE_ZERO:                                                              break;
		default:                            fatalerror("Unexpected");
	}
}


//-------------------------------------------------
//  bittest_register
//-------------------------------------------------

inline uint8_t &Six09Enhanced::bittest_register()
{
	switch(m_temp_im & 0xC0)
	{
		case 0x00:  return m_cc;
		case 0x40:  return m_q.r.a;
		case 0x80:  return m_q.r.b;
		default:    return m_temp.b.l;
	}
}


//-------------------------------------------------
//  bittest_source
//-------------------------------------------------

inline bool Six09Enhanced::bittest_source()
{
	return (m_temp.b.l & (1 << ((m_temp_im >> 3) & 0x07))) ? true : false;
}


//-------------------------------------------------
//  bittest_dest
//-------------------------------------------------

inline bool Six09Enhanced::bittest_dest()
{
	return (bittest_register() & (1 << ((m_temp_im >> 0) & 0x07))) ? true : false;
}


//-------------------------------------------------
//  bittest_set
//-------------------------------------------------

inline void Six09Enhanced::bittest_set(bool result)
{
	if (result)
		bittest_register() |= (1 << ((m_temp_im >> 0) & 0x07));
	else
		bittest_register() &= ~(1 << ((m_temp_im >> 0) & 0x07));
	eat(1);
}


//-------------------------------------------------
//  read_exgtfr_register
//-------------------------------------------------

inline uint16_t Six09Enhanced::read_exgtfr_register(uint8_t reg)
{
	uint16_t result = 0;

	switch(reg & 0x0F)
	{
		case  0: result = m_q.r.d;                           break;  // D
		case  1: result = m_x.w;                             break;  // X
		case  2: result = m_y.w;                             break;  // Y
		case  3: result = m_u.w;                             break;  // U
		case  4: result = m_s.w;                             break;  // S
		case  5: result = m_pc.w;                            break;  // PC
		case  6: result = m_q.r.w;                           break;  // W
		case  7: result = m_v.w;                             break;  // V
		case  8: result = ((uint16_t) m_q.r.a) << 8 | m_q.r.a; break;  // A
		case  9: result = ((uint16_t) m_q.r.b) << 8 | m_q.r.b; break;  // B
		case 10: result = ((uint16_t) m_cc) << 8 | m_cc;       break;  // CC
		case 11: result = ((uint16_t) m_dp) << 8 | m_dp;       break;  // DP
		case 12: result = 0;                                   break;  // 0
		case 13: result = 0;                                   break;  // 0
		case 14: result = ((uint16_t) m_q.r.e) << 8 | m_q.r.e; break;  // E
		case 15: result = ((uint16_t) m_q.r.f) << 8 | m_q.r.f; break;  // F
	}

	return result;
}



//-------------------------------------------------
//  write_exgtfr_register
//-------------------------------------------------

inline void Six09Enhanced::write_exgtfr_register(uint8_t reg, uint16_t value)
{
	switch(reg & 0x0F)
	{
		case  0: m_q.r.d = value;                break;  // D
		case  1: m_x.w   = value;                break;  // X
		case  2: m_y.w   = value;                break;  // Y
		case  3: m_u.w   = value;                break;  // U
		case  4: m_s.w   = value;                break;  // S
		case  5: m_pc.w  = value;                break;  // PC
		case  6: m_q.r.w = value;                break;  // W
		case  7: m_v.w   = value;                break;  // V
		case  8: m_q.r.a = (uint8_t) (value >> 8); break;  // A
		case  9: m_q.r.b = (uint8_t) (value >> 0); break;  // B
		case 10: m_cc    = (uint8_t) (value >> 0); break;  // CC
		case 11: m_dp    = (uint8_t) (value >> 8); break;  // DP
		case 12:                                   break;  // 0
		case 13:                                   break;  // 0
		case 14: m_q.r.e = (uint8_t) (value >> 8); break;  // E
		case 15: m_q.r.f = (uint8_t) (value >> 0); break;  // F
	}
}



//-------------------------------------------------
//  tfr_read
//-------------------------------------------------

inline bool Six09Enhanced::tfr_read(uint8_t opcode, uint8_t arg, uint8_t &data)
{
	PAIR16 *reg;

	switch(arg & 0xF0)
	{
		case 0x00:      reg = &m_q.p.d; break;
		case 0x10:      reg = &m_x; break;
		case 0x20:      reg = &m_y; break;
		case 0x30:      reg = &m_u; break;
		case 0x40:      reg = &m_s; break;
		default:        return false;
	}

	data = read_memory(reg->w);

	switch(opcode & 0x03)
	{
		case 0x00:  reg->w++;   break;  // TFM R0+,R1+
		case 0x01:  reg->w--;   break;  // TFM R0-,R1-
		case 0x02:  reg->w++;   break;  // TFM R0+,R1
		case 0x03:              break;  // TFM R0,R1+
	}

	return true;
}



//-------------------------------------------------
//  tfr_write
//-------------------------------------------------

// The source index update is speculative until the destination write.
// An interrupt in between must restart the bus read, not skip a byte.
void Six09Enhanced::undo_tfm_read(uint8_t opcode,uint8_t arg) {
    PAIR16* source=nullptr;
    switch(arg>>4) {
    case 0:source=&m_q.p.d;break;
    case 1:source=&m_x;break;
    case 2:source=&m_y;break;
    case 3:source=&m_u;break;
    case 4:source=&m_s;break;
    default:return;
    }
    switch(opcode&3) {
    case 0:case 2:--source->w;break;
    case 1:++source->w;break;
    default:break;
    }
}

inline bool Six09Enhanced::tfr_write(uint8_t opcode, uint8_t arg, uint8_t data)
{
	PAIR16 *reg;

	switch(arg & 0x0F)
	{
		case 0x00:      reg = &m_q.p.d; break;
		case 0x01:      reg = &m_x; break;
		case 0x02:      reg = &m_y; break;
		case 0x03:      reg = &m_u; break;
		case 0x04:      reg = &m_s; break;
		default:        return false;
	}

	write_memory(reg->w, data);

	switch(opcode & 0x03)
	{
		case 0x00:  reg->w++;   break;  // TFM R0+,R1+
		case 0x01:  reg->w--;   break;  // TFM R0-,R1-
		case 0x02:              break;  // TFM R0+,R1
		case 0x03:  reg->w++;   break;  // TFM R0,R1+
	}

	return true;
}



//-------------------------------------------------
//  register_register_op
//-------------------------------------------------

void Six09Enhanced::register_register_op()
{
	uint8_t operand = read_opcode_arg();

	// if the 8/16 bit values are mismatched, we need to promote
	bool promote = ((operand & 0x80) ? true : false) != ((operand & 0x08) ? true : false);

	// we're using m_temp as "register 0"
	m_temp.w = 0;

	// set destination
	switch((operand >> 0) & 0x0F)
	{
		case  0: set_regop16(m_q.p.d);                                              break;  // D
		case  1: set_regop16(m_x);                                                  break;  // X
		case  2: set_regop16(m_y);                                                  break;  // Y
		case  3: set_regop16(m_u);                                                  break;  // U
		case  4: set_regop16(m_s);                                                  break;  // S
		case  5: set_regop16(m_pc);                                                 break;  // PC
		case  6: set_regop16(m_q.p.w);                                              break;  // W
		case  7: set_regop16(m_v);                                                  break;  // V
		case  8: if (promote) set_regop16(m_q.p.d); else set_regop8(m_q.r.a);       break;  // A
		case  9: if (promote) set_regop16(m_q.p.d); else set_regop8(m_q.r.b);       break;  // B
		case 10: if (promote) set_regop16(m_temp);  else set_regop8(m_cc);          break;  // CC
		case 11: if (promote) set_regop16(m_temp);  else set_regop8(m_dp);          break;  // DP
		case 12: if (promote) set_regop16(m_temp);  else set_regop8(m_temp.b.l);    break;  // 0
		case 13: if (promote) set_regop16(m_temp);  else set_regop8(m_temp.b.l);    break;  // 0
		case 14: if (promote) set_regop16(m_q.p.w); else set_regop8(m_q.r.e);       break;  // E
		case 15: if (promote) set_regop16(m_q.p.w); else set_regop8(m_q.r.f);       break;  // F
	}

	// set source
	switch((operand >> 4) & 0x0F)
	{
		case  0: m_addressing_mode = ADDRESSING_MODE_REGISTER_D;                                        break;  // D
		case  1: m_addressing_mode = ADDRESSING_MODE_REGISTER_X;                                        break;  // X
		case  2: m_addressing_mode = ADDRESSING_MODE_REGISTER_Y;                                        break;  // Y
		case  3: m_addressing_mode = ADDRESSING_MODE_REGISTER_U;                                        break;  // U
		case  4: m_addressing_mode = ADDRESSING_MODE_REGISTER_S;                                        break;  // S
		case  5: m_addressing_mode = ADDRESSING_MODE_REGISTER_PC;                                       break;  // PC
		case  6: m_addressing_mode = ADDRESSING_MODE_REGISTER_W;                                        break;  // W
		case  7: m_addressing_mode = ADDRESSING_MODE_REGISTER_V;                                        break;  // V
		case  8: m_addressing_mode = promote ? ADDRESSING_MODE_REGISTER_D : ADDRESSING_MODE_REGISTER_A; break;  // A
		case  9: m_addressing_mode = promote ? ADDRESSING_MODE_REGISTER_D : ADDRESSING_MODE_REGISTER_B; break;  // B
		case 10: m_addressing_mode = promote ? ADDRESSING_MODE_ZERO : ADDRESSING_MODE_REGISTER_CC;      break;  // CC
		case 11: m_addressing_mode = promote ? ADDRESSING_MODE_ZERO : ADDRESSING_MODE_REGISTER_DP;      break;  // DP
		case 12: m_addressing_mode = ADDRESSING_MODE_ZERO;                                              break;  // 0
		case 13: m_addressing_mode = ADDRESSING_MODE_ZERO;                                              break;  // 0
		case 14: m_addressing_mode = promote ? ADDRESSING_MODE_REGISTER_W : ADDRESSING_MODE_REGISTER_E; break;  // E
		case 15: m_addressing_mode = promote ? ADDRESSING_MODE_REGISTER_W : ADDRESSING_MODE_REGISTER_F; break;  // F
	}

	// eat a single CPU cycle
	eat(1);
}

//-------------------------------------------------
//  muld - (Q := D * operand)
//-------------------------------------------------

void Six09Enhanced::muld()
{
	// Hardware measurements: 24 internal cycles, plus two if either
	// input is negative. Z tests the high word, not the whole product.
	const int16_t lhs = static_cast<int16_t>(m_q.r.d);
	const int16_t rhs = static_cast<int16_t>(m_temp.w);
	m_q.q = static_cast<uint32_t>(int32_t(lhs) * int32_t(rhs));
	set_flags<uint16_t>(CC_NZ, m_q.r.d);
	m_cc &= ~CC_VC;
	eat(24 + ((lhs < 0 || rhs < 0) ? 2 : 0));
}


//-------------------------------------------------
//  divq - (D := Q / operand; W := Q % operand)
//-------------------------------------------------

bool Six09Enhanced::divq()
{
	// Immediate: 36 total (4 fetch + 32 internal); memory operand:
	// 30 internal cycles plus the actual addressing/operand fetch.
	int target_cycles = m_addressing_mode == ADDRESSING_MODE_IMMEDIATE ? 32 : 30;

	// check for divide by zero
	if (m_temp.w == 0)
	{
		// SOFTWARE_INTERRUPT accounts for 18/20 additional cycles.
		// DIVQ's zero-divisor total is base minus 10/8 respectively.
		m_cc = (m_cc & ~(CC_N | CC_Z | CC_V)) | CC_N | CC_Z;
		eat(target_cycles - 28);
		return false;
	}

	uint32_t tmp1 = m_q.q;
	uint16_t tmp2 = m_temp.w;

	bool nsign = false;
	bool vsign = false;

	if ((tmp1 >> 31) & 1)
	{
		tmp1 = ~tmp1 + 1;
		m_q.q = tmp1;
		nsign = true;
		target_cycles += 1; // negative dividend: +1 cycle
	}

	if ((tmp2 >> 15) & 1)
	{
		tmp2 = ~tmp2 + 1;
		vsign = true;
		target_cycles += 1; // negative divisor: +1 cycle
	}

	uint32_t quotient  = tmp1 / tmp2;
	uint16_t remainder = tmp1 % tmp2;

	m_cc &= ~(CC_N | CC_Z | CC_V | CC_C);

	if ((quotient >> 16) != 0)
	{
		// range (hard) overflow
		m_cc |= CC_V;
		if (nsign)
		{
			m_cc |= CC_N;
		}
		target_cycles -= 21; // range overflow
		eat(target_cycles);
		return true;
	}

	if (nsign)
	{
		remainder = ~remainder + 1;
	}

	if (nsign != vsign)
	{
		uint32_t new_quotient = ~quotient + 1;
		if ((new_quotient & 0x8000) && !(quotient & 0x8000))
		{
			quotient = new_quotient;
		}
	}

	m_q.r.d = remainder;
	m_q.r.w = quotient & 0xffffff;

	if (m_q.r.w & 1)
	{
		m_cc |= CC_C;
	}

	// check for 2's complement (soft) overflow
	if ((((quotient >> 31) ^ (m_q.r.w >> 15)) & 1) == 0)
	{
		if (m_q.r.w == 0)     m_cc |= CC_Z;
		if (m_q.r.w & 0x8000)  m_cc |= CC_N;
	}
	else
	{
		m_cc |= CC_V; // DIVQ soft overflow: N clear, no timing deduction
	}

	eat(target_cycles);
	return true;
}


//-------------------------------------------------
//  divd - (D := D / operand; W := D % operand)
//-------------------------------------------------

bool Six09Enhanced::divd()
{
	// Immediate: 25 total (3 fetch + 22 internal). Memory modes
	// already account for their addressing and operand bus cycles.
	int target_cycles = 22;

	// check for divide by zero
	if (m_temp.b.l == 0)
	{
		// Include exception entry in the measured instruction total.
		// The shared trap path adds 18 emulation or 20 native cycles.
		m_cc = (m_cc & ~(CC_N | CC_Z | CC_V)) | CC_Z;
		eat(2);
		return false;
	}

	uint16_t tmp1 = m_q.r.d;
	uint8_t  tmp2 = m_temp.b.l;

	bool nsign = false;  // dividend sign
	bool vsign = false;  // divisor sign

	if ((tmp1 >> 15) & 1)
	{
		tmp1 = ~tmp1 + 1;
		m_q.r.d = tmp1;
		nsign = true;
		target_cycles += 1; // negative dividend: +1 cycle
	}

	if ((tmp2 >> 7) & 1)
	{
		tmp2 = ~tmp2 + 1;
		vsign = true;
		target_cycles += 1; // negative divisor: +1 cycle
	}

	uint16_t quotient  = tmp1 / tmp2;
	uint8_t  remainder = tmp1 % tmp2;

	m_cc &= ~(CC_N | CC_Z | CC_V | CC_C);

	if ((quotient >> 8) != 0)
	{
		// range (hard) overflow
		m_cc |= CC_V;
		if (nsign)
		{
			m_cc |= CC_N;
		}
		target_cycles -= 13; // range overflow: -13 cycles
		eat(target_cycles);
		return true;
	}

	if (nsign)
	{
		remainder = ~remainder + 1;
	}

	if (nsign != vsign)
	{
		uint16_t new_quotient = ~quotient + 1;
		if ((new_quotient & 0x80) && !(quotient & 0x80))
		{
			quotient = new_quotient;
		}
	}

	m_q.r.a = remainder;
	m_q.r.b = quotient & 0xff;

	if (m_q.r.b & 1)
	{
		m_cc |= CC_C;
	}

	// check for 2's complement (soft) overflow
	if ((((quotient >> 15) ^ (m_q.r.b >> 7)) & 1) == 0)
	{
		if (m_q.r.b == 0)     m_cc |= CC_Z;
		if (m_q.r.b & 0x80)  m_cc |= CC_N;
	}
	else
	{
		m_cc |= (CC_N | CC_V);
		target_cycles -= 1; // 2's complement overflow: -1 cycle
	}

	eat(target_cycles);
	return true;
}



void Six09Enhanced::execute_one() {
    switch(pop_state()) {
#include "fm11_hd6309.hxx"
    }
}

Six09Step Six09Enhanced::step(unsigned budget) {
    if(!beginStep(budget))return {0,false,wait_};
    // Preserve the measured faster external continuation policy.
    try {
        do {
            execute_one();
        } while((m_state!=0 || restart_irq_) && m_icount>0 && !waiting());
    } catch(const Six09DecodeFault&) {containDecodeFault();}
    return finishStep(budget);
}
void Six09Enhanced::reset() {
    Six09Engine::reset();m_v.w=0xffff;m_md=0;m_temp_im=0;
}
Six09Registers Six09Enhanced::registers() const {
    auto r=Six09Engine::registers();
    r.v=m_v.w;r.md=m_md;r.e=m_q.r.e;r.f=m_q.r.f;return r;
}
void Six09Enhanced::setRegisters(const Six09Registers& r) {
    Six09Engine::setRegisters(r);
    m_v.w=r.v;m_md=r.md;m_q.r.e=r.e;m_q.r.f=r.f;
}
}
