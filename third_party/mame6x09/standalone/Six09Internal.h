// license:BSD-3-Clause
// Derived from MAME m6809/hd6309 at 824aea80301f1f13802a9b32c36d37f4fbdc85e4.
// Copyright holders: Nathan Woods, Tim Lindner, John Butler; see upstream notices.
// FM-11 standalone adaptation; no MAME device framework dependencies.
#pragma once
#include "Six09Core.h"
#include <cassert>
#include <cstdint>
#include <stdexcept>
#include <climits>
#include <limits>
namespace fm11 {
using std::uint8_t; using std::uint16_t; using std::uint32_t;
using std::int8_t; using std::int16_t; using std::int32_t;
static_assert(CHAR_BIT==8);
union PAIR16 {
    uint16_t w;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    struct { uint8_t h,l; } b;
#else
    struct { uint8_t l,h; } b;
#endif
};
// Only decoder invariant failures use this type; bus exceptions propagate.
struct Six09DecodeFault {};
[[noreturn]] inline void fatalerror(const char*) { throw Six09DecodeFault{}; }
template<class T> constexpr bool BIT(T v,unsigned n) { return (v>>n)&1; }
constexpr int INPUT_LINE_NMI=2, M6809_IRQ_LINE=0, M6809_FIRQ_LINE=1;
constexpr int ASSERT_LINE=1, CLEAR_LINE=0;
#define UNEXPECTED(x) (x)
#define ATTR_FORCE_INLINE
class Six09Engine {
public:
    explicit Six09Engine(Six09Bus& bus):bus_(bus) {}
    virtual ~Six09Engine()=default;
    virtual void execute_one();
    virtual bool is_6809() { return true; }
    virtual void reset();
    virtual Six09Registers registers() const;
    uint16_t programCounter() const noexcept {return tfm_active_?m_ppc.w:m_pc.w;}
    uint8_t conditionCode() const noexcept {return m_cc;}
    virtual void setRegisters(const Six09Registers&);
    virtual Six09Step step(unsigned budget);
    Six09Wait waitState() const { return wait_; }
    bool interruptPending() {return wait_!=Six09Wait::Fault && get_pending_interrupt()!=0;}
    bool atBoundary() const {return m_state==0 && !waiting();}
    void setInterruptLines(bool irq,bool firq) {m_irq_line=irq;m_firq_line=firq;}
    void setIrq(bool level) {m_irq_line=level;}
    void setFirq(bool level) {m_firq_line=level;}
    void setNmi(bool level) {
        if(level && !m_nmi_line && m_lds_encountered)m_nmi_asserted=true;
        m_nmi_line=level;
    }
protected:
    // Shared step prologue/epilogue; the continuation policy is model-local.
    bool beginStep(unsigned budget);
    Six09Step finishStep(unsigned budget) const;
    void containDecodeFault() noexcept {
        m_state=0;tfm_active_=restart_irq_=false;wait_=Six09Wait::Fault;
    }
    Six09Bus& bus_;
    Six09Wait wait_=Six09Wait::Running;
    int wait_unused_=0;
    bool tfm_active_=false, restart_irq_=false;
    void yield_tfm() {if(m_icount>0){wait_unused_=m_icount;m_icount=0;}}
    bool waiting() const {return wait_!=Six09Wait::Running;}
    uint32_t m_state=0;
    bool m_cond=false, m_free_run=false;
    void debugger_instruction_hook(uint16_t) {}
    void debugger_exception_hook(int) {}
    uint16_t interrupt_=0;
    void standard_irq_callback(int line,uint16_t) {
        interrupt_=line==INPUT_LINE_NMI?VECTOR_NMI:line==M6809_FIRQ_LINE?VECTOR_FIRQ:VECTOR_IRQ;
    }
    void m_lic_func(int) {}
    void m_syncack_write_func(int level) {wait_=level?Six09Wait::Sync:Six09Wait::Running;}
    void debugger_wait_hook() {}
	// addressing modes
	enum
	{
		ADDRESSING_MODE_IMMEDIATE   = 0,
		ADDRESSING_MODE_EA          = 1,
		ADDRESSING_MODE_REGISTER_A  = 2,
		ADDRESSING_MODE_REGISTER_B  = 3,
		ADDRESSING_MODE_REGISTER_D  = 4
	};

	// flag bits in the cc register
	enum
	{
		CC_C        = 0x01,         // Carry
		CC_V        = 0x02,         // Overflow
		CC_Z        = 0x04,         // Zero
		CC_N        = 0x08,         // Negative
		CC_I        = 0x10,         // Inhibit IRQ
		CC_H        = 0x20,         // Half (auxiliary) carry
		CC_F        = 0x40,         // Inhibit FIRQ
		CC_E        = 0x80          // Entire state pushed
	};

	// flag combinations
	enum
	{
		CC_VC   = CC_V | CC_C,
		CC_ZC   = CC_Z | CC_C,
		CC_NZ   = CC_N | CC_Z,
		CC_NZC  = CC_N | CC_Z | CC_C,
		CC_NZV  = CC_N | CC_Z | CC_V,
		CC_NZVC = CC_N | CC_Z | CC_V | CC_C,
		CC_HNZVC = CC_H | CC_N | CC_Z | CC_V | CC_C
	};

	// interrupt vectors
	enum
	{
		VECTOR_SWI3         = 0xFFF2,
		VECTOR_SWI2         = 0xFFF4,
		VECTOR_FIRQ         = 0xFFF6,
		VECTOR_IRQ          = 0xFFF8,
		VECTOR_SWI          = 0xFFFA,
		VECTOR_NMI          = 0xFFFC,
		VECTOR_RESET_FFFE   = 0xFFFE
	};

	// exception numbers for debugger
	enum
	{
		EXCEPTION_SWI   = 1,
		EXCEPTION_SWI2  = 2,
		EXCEPTION_SWI3  = 3,
		EXCEPTION_XFIRQ = 4,
		EXCEPTION_XRES  = 5
	};

	union M6809Q
	{
		#if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ != __ORDER_BIG_ENDIAN__
			union
			{
				struct { uint8_t f, e, b, a; };
				struct { uint16_t w, d; };
			} r;
			struct { PAIR16 w, d; } p;
		#else
			union
			{
				struct { uint8_t a, b, e, f; };
				struct { uint16_t d, w; };
			} r;
			struct { PAIR16 d, w; } p;
		#endif
		uint32_t q;
	};


	// CPU registers
	PAIR16                      m_pc;               // program counter
	PAIR16                      m_ppc;              // previous program counter
	M6809Q                      m_q;                // accumulator a and b (plus e and f on 6309)
	PAIR16                      m_x, m_y;           // index registers
	PAIR16                      m_u, m_s;           // stack pointers
	uint8_t                     m_dp;               // direct page register
	uint8_t                     m_cc;
	PAIR16                      m_temp;
	uint8_t                     m_opcode;

	// other internal state
	uint8_t *                   m_reg8;
	PAIR16 *                    m_reg16;
	int                         m_reg;
	bool                        m_nmi_line;
	bool                        m_nmi_asserted;
	bool                        m_firq_line;
	bool                        m_irq_line;
	bool                        m_lds_encountered;
	int                         m_icount;
	int                         m_addressing_mode;
	PAIR16                      m_ea;                 // effective address

	// eat cycles
	inline void eat(int cycles)                              { m_icount -= cycles; }
	void eat_remaining();

	// read a byte from given memory location
	inline uint8_t read_memory(uint16_t address)             { eat(1); return bus_.read(address); }

	// write a byte to given memory location
	inline void write_memory(uint16_t address, uint8_t data) { eat(1); bus_.write(address, data); }

	// read_opcode() is like read_memory() except it is used for reading opcodes. In  the case of a system
	// with memory mapped I/O, this function can be used  to greatly speed up emulation.
	inline uint8_t read_opcode(uint16_t address)             { eat(1); return bus_.read(address); }

	// read_opcode_arg() is identical to read_opcode() except it is used for reading opcode  arguments. This
	// difference can be used to support systems that use different encoding mechanisms for opcodes
	// and opcode arguments.
	inline uint8_t read_opcode_arg(uint16_t address)         { eat(1); return bus_.read(address); }

	// read_opcode() and bump the program counter
	inline uint8_t read_opcode()                             { return read_opcode(m_pc.w++); }
	inline uint8_t read_opcode_arg()                         { return read_opcode_arg(m_pc.w++); }
	inline void dummy_read_opcode_arg(uint16_t delta)        { eat(1); bus_.dummy(uint16_t(m_pc.w + delta), true); }
	inline void dummy_vma(int count)                         { eat(count); for(int i=0; i != count; i++) bus_.dummy(0xffff, false); }

	// state stack - implemented as a uint32_t
	void push_state(uint16_t state)                 { m_state = (m_state << 9) | state; }
	uint16_t pop_state()                            { uint16_t result = m_state & 0x1ff; m_state >>= 9; return result; }
	void reset_state()                              { m_state = 1; }

	// effective address reading/writing
	uint8_t read_ea()                               { return read_memory(m_ea.w); }
	void write_ea(uint8_t data)                     { write_memory(m_ea.w, data); }
	void set_ea(uint16_t ea)                        { m_ea.w = ea; m_addressing_mode = ADDRESSING_MODE_EA; }
	void set_ea_h(uint8_t ea_h)                     { m_ea.b.h = ea_h; }
	void set_ea_l(uint8_t ea_l)                     { m_ea.b.l = ea_l; m_addressing_mode = ADDRESSING_MODE_EA; }

	// operand reading/writing
	uint8_t read_operand();
	uint8_t read_operand(int ordinal);
	uint8_t read_vector(int ordinal);
	void write_operand(uint8_t data);
	void write_operand(int ordinal, uint8_t data);

	// instructions
	void daa();
	void mul();

	// miscellaneous
	void nop()                                      { }
	template<class T> T rotate_right(T value);
	template<class T> uint32_t rotate_left(T value);
	void set_a()                                    { m_addressing_mode = ADDRESSING_MODE_REGISTER_A; }
	void set_b()                                    { m_addressing_mode = ADDRESSING_MODE_REGISTER_B; }
	void set_d()                                    { m_addressing_mode = ADDRESSING_MODE_REGISTER_D; }
	void set_imm()                                  { m_addressing_mode = ADDRESSING_MODE_IMMEDIATE; }
	void set_regop8(uint8_t &reg)                   { m_reg8 = &reg; m_reg16 = nullptr; }
	void set_regop16(PAIR16 &reg)                   { m_reg16 = &reg; m_reg8 = nullptr; }
	uint8_t &regop8()                               { if(!m_reg8)fatalerror("missing byte register"); return *m_reg8; }
	PAIR16 &regop16()                               { if(!m_reg16)fatalerror("missing word register"); return *m_reg16; }
	bool is_register_register_op_16_bit()           { return m_reg16 != nullptr; }
	bool add8_sets_h()                              { return true; }
	virtual bool hd6309_native_mode()               { return false; }

	// index reg
	uint16_t &ireg();

	// flags
	template<class T> T set_flags(uint8_t mask, T a, T b, uint32_t r);
	template<class T> T set_flags(uint8_t mask, T r);

	// branch conditions
	inline bool cond_hi() { return !(m_cc & CC_ZC); }                                                // BHI/BLS
	inline bool cond_cc() { return !(m_cc & CC_C); }                                                 // BCC/BCS
	inline bool cond_ne() { return !(m_cc & CC_Z); }                                                 // BNE/BEQ
	inline bool cond_vc() { return !(m_cc & CC_V); }                                                 // BVC/BVS
	inline bool cond_pl() { return !(m_cc & CC_N); }                                                 // BPL/BMI
	inline bool cond_ge() { return (m_cc & CC_N ? true : false) == (m_cc & CC_V ? true : false); }   // BGE/BLT
	inline bool cond_gt() { return cond_ge() && !(m_cc & CC_Z); }                                    // BGT/BLE
	inline void set_cond(bool cond)  { m_cond = cond; }
	inline bool branch_taken()       { return m_cond; }

	// interrupt registers
	bool firq_saves_entire_state()      { return false; }
	uint16_t partial_state_registers()  { return 0x81; }
	uint16_t entire_state_registers()   { return 0xFF; }

	// miscellaneous
	inline uint16_t read_tfr_exg_816_register(uint8_t reg);
	inline uint16_t read_exg_168_register(uint8_t reg);
	inline void write_exgtfr_register(uint8_t reg, uint16_t value);
	bool is_register_addressing_mode();
	bool is_ea_addressing_mode() { return m_addressing_mode == ADDRESSING_MODE_EA; }
	uint16_t get_pending_interrupt();
	void log_illegal();
};
class Six09Enhanced final : public Six09Engine {
public:
    explicit Six09Enhanced(Six09Bus& bus):Six09Engine(bus) {}
    Six09Step step(unsigned budget) override;
    bool is_6809() override {return false;}
    bool hd6309_native_mode() override {return m_md & 1;}
    void reset() override;
    Six09Registers registers() const override;
    void setRegisters(const Six09Registers&) override;
private:
	// addressing modes
	enum
	{
		ADDRESSING_MODE_REGISTER_E = 5,
		ADDRESSING_MODE_REGISTER_F = 6,
		ADDRESSING_MODE_REGISTER_W = 7,
		ADDRESSING_MODE_REGISTER_X = 8,
		ADDRESSING_MODE_REGISTER_Y = 9,
		ADDRESSING_MODE_REGISTER_U = 10,
		ADDRESSING_MODE_REGISTER_S = 11,
		ADDRESSING_MODE_REGISTER_CC = 12,
		ADDRESSING_MODE_REGISTER_DP = 13,
		ADDRESSING_MODE_REGISTER_PC = 14,
		ADDRESSING_MODE_REGISTER_V = 15,
		ADDRESSING_MODE_ZERO = 16
	};

	// interrupt vectors
	enum
	{
		VECTOR_ILLEGAL = 0xFFF0
	};

	// CPU registers
	PAIR16 m_v;
	uint8_t m_md;

	// other state
	uint8_t m_temp_im;

	// operand reading/writing
	uint8_t read_operand();
	uint8_t read_operand(int ordinal);
	void write_operand(uint8_t data);
	void write_operand(int ordinal, uint8_t data);

	// interrupt registers
	bool firq_saves_entire_state() { return m_md & 0x02; }
	uint16_t entire_state_registers() { return hd6309_native_mode() ? 0x3FF : 0xFF; }

	// bit tests
	uint8_t &bittest_register();
	bool bittest_source();
	bool bittest_dest();
	void bittest_set(bool result);

	// complex instructions
	void muld();
	bool divq();
	bool divd();

	// miscellaneous
	void set_e() { m_addressing_mode = ADDRESSING_MODE_REGISTER_E; }
	void set_f() { m_addressing_mode = ADDRESSING_MODE_REGISTER_F; }
	void set_w() { m_addressing_mode = ADDRESSING_MODE_REGISTER_W; }
	uint16_t read_exgtfr_register(uint8_t reg);
	void write_exgtfr_register(uint8_t reg, uint16_t value);
	bool tfr_read(uint8_t opcode, uint8_t arg, uint8_t &data);
	bool tfr_write(uint8_t opcode, uint8_t arg, uint8_t data);
    void undo_tfm_read(uint8_t opcode,uint8_t arg);
	bool add8_sets_h() { return (m_opcode & 0xFE) != 0x30; }
	void register_register_op();

	void execute_one() override;
};
inline bool Six09Engine::beginStep(unsigned budget) {
    if(!budget || budget>unsigned(std::numeric_limits<int>::max()/2))
        throw std::invalid_argument("invalid 6x09 cycle budget");
    if(wait_==Six09Wait::Fault)return false;
    if(wait_==Six09Wait::Sync && !m_nmi_asserted && !m_irq_line && !m_firq_line)
        return false;
    if(wait_==Six09Wait::Cwai && !get_pending_interrupt())
        return false;
    m_icount=int(budget);wait_unused_=0;interrupt_=0;restart_irq_=false;
    return true;
}
inline Six09Step Six09Engine::finishStep(unsigned budget) const {
    return {unsigned(int(budget)-m_icount-wait_unused_),m_state==0 && !waiting(),wait_,interrupt_};
}

}
