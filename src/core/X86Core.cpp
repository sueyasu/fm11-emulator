#include "X86Core.h"
#include <stdexcept>
#include <algorithm>
#include <utility>

X86Core::X86Core(X86Bus& bus,CpuType variant):bus_(bus),variant_(variant){reset();}
void X86Core::reset()
{
    regs_.fill(0);
    segments_.fill(0);
    // 8088/V20 reset entry: physical address FFFF0h (CS:IP=FFFF:0000).
    segments_[1]=0xffff;
    ip_=0;
    flags_=0x0002;
    lastCycles_=0;
    halted_=false;
    idleHintPrefix_=idleHint_=false;
    emulation8080_=false;
    interruptModeDepth_=0;
    fault_=nullptr;
    irqInhibit_=0;
    segmentOverride_=-1;
    timingRepeatActive_=false;
}
std::uint32_t X86Core::physical(WORD seg,WORD off) const
{
    return ((std::uint32_t(seg)<<4)+off)&0xfffff;
}
std::uint32_t X86Core::pc() const
{
    return physical(segments_[1],ip_);
}
BYTE X86Core::readData8(std::uint32_t address) const
{
    return bus_.readMemory(address);
}
void X86Core::writeData8(std::uint32_t address,BYTE value)
{
    bus_.writeMemory(address,value);
}
BYTE X86Core::readPort8(WORD port) const
{
    return bus_.readIo(port);
}
void X86Core::writePort8(WORD port,BYTE value)
{
    bus_.writeIo(port,value);
}
BYTE X86Core::fetch8()
{
    const BYTE result=bus_.readMemory(physical(segments_[1],ip_));
    ++ip_;
    return result;
}
WORD X86Core::fetch16()
{
    const WORD lo=fetch8();
    return WORD(lo|(WORD(fetch8())<<8));
}
void X86Core::push16(WORD value)
{
    regs_[4]=WORD(regs_[4]-2);
    const auto addr=physical(segments_[2],regs_[4]);
    writeData8(addr,BYTE(value));
    writeData8(physical(segments_[2],WORD(regs_[4]+1)),BYTE(value>>8));
}
WORD X86Core::pop16()
{
    const auto addr=physical(segments_[2],regs_[4]);
    const WORD value=WORD(readData8(addr)|(WORD(readData8(physical(segments_[2],WORD(regs_[4]+1))))<<8));
    regs_[4]=WORD(regs_[4]+2);
    return value;
}
void X86Core::guestFault(const char* reason) noexcept
{
    fault_=reason;
    halted_=true;
    idleHintPrefix_=idleHint_=false;
    timingRepeatActive_=false;
    if(!lastCycles_)lastCycles_=1;
}
void X86Core::interrupt(BYTE vector)
{
    if(fault_)return;
    idleHintPrefix_=idleHint_=false;
    timingRepeatActive_=false;
    
    if(variant_==CpuType::NECV20) {
        if(interruptModeDepth_==interruptModeStack_.size()) {
            guestFault("V20 interrupt mode stack exhausted");
            return;
        }
        interruptModeStack_[interruptModeDepth_++]=emulation8080_
            ? ModeFrame::EmulationInterrupt : ModeFrame::NativeInterrupt;
    }
    emulation8080_=false; // NEC interrupt handlers execute native V20 code.
    push16(flags_);
    push16(segments_[1]);
    push16(ip_);
    flags_ &= WORD(~0x0300);
    const std::uint32_t address=std::uint32_t(vector)*4;
    ip_=WORD(readData8(address)|(WORD(readData8(address+1))<<8));
    segments_[1]=WORD(readData8(address+2)|(WORD(readData8(address+3))<<8));
    halted_=false;
}
void X86Core::irq()
{
    // External IRQ requests enter the PIC. Delivery takes place at the
    // next instruction boundary, using the PIC-programmed vector.
    bus_.requestIrq(0);
}
void X86Core::nmi()
{
    interrupt(2);
    // NMI interrupt recognition and entry, including vector fetch.
    lastCycles_=variant_==CpuType::I8088?50u:0u;
}
X86Core::Operand X86Core::decodeModRm()
{
    const BYTE modrm=fetch8();
    const unsigned mod=modrm>>6, rm=modrm&7;
    Operand op{};
    op.reg=BYTE((modrm>>3)&7);
    timingModRmExtension_=op.reg;
    if(mod==3) {op.registerOperand=true;op.index=BYTE(rm);return op;}
    timingModRmMemory_=true;
    // Intel 8086/8088 effective-address cycles (before memory transfers).
    // BX+SI and BP+DI are one clock faster than BX+DI and BP+SI.
    static constexpr unsigned eaBase[8]={7,8,8,7,5,5,5,5};
    timingEaCycles_=(mod==0 && rm==6) ? 6u
                    : eaBase[rm]+(mod==0 ? 0u : 4u);
    WORD base=0;
    bool stack=false;
    switch(rm) {
    case 0:base=WORD(regs_[3]+regs_[6]);break; // BX+SI
    case 1:base=WORD(regs_[3]+regs_[7]);break; // BX+DI
    case 2:base=WORD(regs_[5]+regs_[6]);stack=true;break; // BP+SI
    case 3:base=WORD(regs_[5]+regs_[7]);stack=true;break; // BP+DI
    case 4:base=regs_[6];break; // SI
    case 5:base=regs_[7];break; // DI
    case 6:
        if(mod==0) base=fetch16();
        else {base=regs_[5];stack=true;}
        break; // disp16 or BP
    case 7:base=regs_[3];break; // BX
    }
    if(mod==1) base=WORD(base+static_cast<std::int8_t>(fetch8()));
    if(mod==2) base=WORD(base+fetch16());
    const unsigned segment=segmentOverride_>=0 ? unsigned(segmentOverride_) : (stack?2u:3u);
    op.address=physical(segments_[segment],base);
    op.offset=base;
    op.segment=BYTE(segment);
    return op;
}
BYTE X86Core::getReg8(unsigned index) const
{
    const WORD value=regs_[index&3];
    return index<4 ? BYTE(value) : BYTE(value>>8);
}
void X86Core::setReg8(unsigned index,BYTE value)
{
    WORD& r=regs_[index&3];
    r=index<4 ? WORD((r&0xff00)|value) : WORD((r&0x00ff)|(WORD(value)<<8));
}
BYTE X86Core::read8(const Operand& op) const
{
    return op.registerOperand ? getReg8(op.index) : readData8(op.address);
}
WORD X86Core::read16(const Operand& op) const
{
    if(op.registerOperand)return regs_[op.index];
    const BYTE lo=readData8(op.address);
    const BYTE hi=readData8(physical(segments_[op.segment],WORD(op.offset+1)));
    return WORD(lo|(WORD(hi)<<8));
}
void X86Core::write8(const Operand& op,BYTE value)
{
    if(op.registerOperand)setReg8(op.index,value);
    else writeData8(op.address,value);
}
void X86Core::write16(const Operand& op,WORD value)
{
    if(op.registerOperand){regs_[op.index]=value;return;}
    writeData8(op.address,BYTE(value));
    writeData8(physical(segments_[op.segment],WORD(op.offset+1)),BYTE(value>>8));
}
namespace {
constexpr WORD CF=0x0001, PF=0x0004, AF=0x0010, ZF=0x0040;
constexpr WORD SF=0x0080, OF=0x0800;
bool parityEven(BYTE value) {
    value ^= BYTE(value>>4);
    value ^= BYTE(value>>2);
    value ^= BYTE(value>>1);
    return (value&1)==0;
}
}
void X86Core::setArithmeticFlags(unsigned lhs,unsigned rhs,
                                              unsigned result,unsigned bits,bool subtract)
{
    const unsigned mask=bits==8?0xffu:0xffffu;
    const unsigned sign=bits==8?0x80u:0x8000u;
    const unsigned out=result&mask;
    flags_ &= WORD(~(CF|PF|AF|ZF|SF|OF));
    if(subtract ? lhs<rhs : result>mask) flags_|=CF;
    if(((lhs^rhs^out)&0x10u)!=0)flags_|=AF;
    if(out==0)flags_|=ZF;
    if((out&sign)!=0)flags_|=SF;
    if(parityEven(BYTE(out)))flags_|=PF;
    if(subtract ? (((lhs^rhs)&(lhs^out)&sign)!=0)
                : (((~(lhs^rhs))&(lhs^out)&sign)!=0))flags_|=OF;
}
void X86Core::setLogicFlags(unsigned result,unsigned bits)
{
    const unsigned sign=bits==8?0x80u:0x8000u;
    const unsigned mask=bits==8?0xffu:0xffffu;
    const unsigned out=result&mask;
    flags_ &= WORD(~(CF|PF|AF|ZF|SF|OF));
    if(out==0)flags_|=ZF;
    if(out&sign)flags_|=SF;
    if(parityEven(BYTE(out)))flags_|=PF;
}
unsigned X86Core::alu(unsigned operation,unsigned lhs,unsigned rhs,unsigned bits)
{
    const unsigned mask=bits==8?0xffu:0xffffu;
    lhs&=mask;rhs&=mask;
    unsigned result=lhs;
    switch(operation&7) {
    case 0: // ADD
        result=lhs+rhs;
        setArithmeticFlags(lhs,rhs,result,bits,false);
        break;
    case 1: // OR
        result=lhs|rhs;setLogicFlags(result,bits);break;
    case 2: { // ADC
        const unsigned carry=(flags_&CF)?1u:0u;
        result=lhs+rhs+carry;
        // AF and OF must use the original RHS, not RHS+carry:
        // e.g. 00h+0Fh+CF => 10h sets AF.
        setArithmeticFlags(lhs,rhs,result,bits,false);
        break;
    }
    case 3: { // SBB
        const unsigned carry=(flags_&CF)?1u:0u;
        result=(lhs-rhs-carry)&mask;
        // AF and OF use the unmodified RHS. For CF the incoming
        // borrow must also be included, including lhs == rhs.
        setArithmeticFlags(lhs,rhs,result,bits,true);
        if(lhs<rhs+carry)flags_|=CF;
        else flags_&=WORD(~CF);
        break;
    }
    case 4:result=lhs&rhs;setLogicFlags(result,bits);break;
    case 5:result=(lhs-rhs)&mask;setArithmeticFlags(lhs,rhs,result,bits,true);break;
    case 6:result=lhs^rhs;setLogicFlags(result,bits);break;
    case 7:result=(lhs-rhs)&mask;setArithmeticFlags(lhs,rhs,result,bits,true);break;
    }
    return result&mask;
}
unsigned X86Core::readOperand(const Operand& op,unsigned bits) const
{
    return bits==8?read8(op):read16(op);
}
void X86Core::writeOperand(const Operand& op,unsigned bits,unsigned value)
{
    if(bits==8)write8(op,BYTE(value));
    else write16(op,WORD(value));
}
unsigned X86Core::incDec(unsigned lhs,unsigned bits,bool decrement)
{
    const unsigned mask=bits==8?0xffu:0xffffu;
    const unsigned result=decrement?((lhs-1u)&mask):(lhs+1u);
    const bool carry=(flags_&CF)!=0;
    setArithmeticFlags(lhs,1,result,bits,decrement);
    if(carry)flags_|=CF;else flags_&=WORD(~CF);
    return result&mask;
}
unsigned X86Core::getReg(unsigned index,unsigned bits) const
{
    return bits==8?getReg8(index):regs_[index];
}
void X86Core::setReg(unsigned index,unsigned bits,unsigned value)
{
    if(bits==8)setReg8(index,BYTE(value));
    else regs_[index]=WORD(value);
}
void X86Core::executeAluModRm(BYTE opcode)
{
    const auto op=decodeModRm();
    const unsigned bits=(opcode&1)?16u:8u;
    const bool destinationReg=(opcode&2)!=0;
    const unsigned lhs=destinationReg?getReg(op.reg,bits):readOperand(op,bits);
    const unsigned rhs=destinationReg?readOperand(op,bits):getReg(op.reg,bits);
    const unsigned operation=(opcode>>3)&7;
    const unsigned result=alu(operation,lhs,rhs,bits);
    if(operation!=7) {
        if(destinationReg)setReg(op.reg,bits,result);
        else writeOperand(op,bits,result);
    }
}
unsigned X86Core::shiftRotate(unsigned operation,unsigned value,
                                               unsigned bits,unsigned count)
{
    const unsigned mask=bits==8?0xffu:0xffffu;
    const unsigned sign=bits==8?0x80u:0x8000u;
    value&=mask;
    if(count==0)return value; // An 8088 does not mask CL; zero leaves flags intact.
    const unsigned original=value;
    bool carry=(flags_&CF)!=0;
    for(unsigned n=0;n<count;++n) {
        switch(operation&7) {
        case 0: // ROL
            carry=(value&sign)!=0;
            value=((value<<1)|unsigned(carry))&mask;
            break;
        case 1: // ROR
            carry=(value&1)!=0;
            value=(value>>1)|(carry?sign:0);
            break;
        case 2: { // RCL
            const bool next=(value&sign)!=0;
            value=((value<<1)|unsigned(carry))&mask;
            carry=next;
            break;
        }
        case 3: { // RCR
            const bool next=(value&1)!=0;
            value=(value>>1)|(carry?sign:0);
            carry=next;
            break;
        }
        case 4: case 6: // SHL/SAL
            carry=(value&sign)!=0;
            value=(value<<1)&mask;
            break;
        case 5: // SHR
            carry=(value&1)!=0;
            value>>=1;
            break;
        case 7: // SAR
            carry=(value&1)!=0;
            value=(value>>1)|(value&sign);
            break;
        }
    }
    flags_=WORD((flags_&~CF)|(carry?CF:0));
    if(count==1) {
        bool overflow=false;
        switch(operation&7) {
        case 0: case 2: case 4: case 6:
            overflow=((value&sign)!=0)!=carry;
            break;
        case 1: case 3:
            overflow=((value&sign)!=0)!=((value&(sign>>1))!=0);
            break;
        case 5: overflow=(original&sign)!=0;break;
        case 7: overflow=false;break;
        }
        flags_=WORD((flags_&~OF)|(overflow?OF:0));
    } // OF undefined for count > 1; preserve its prior value.
    if((operation&7)>=4) {
        // Shift result updates SF/ZF/PF. AF is undefined, left untouched.
        flags_&=WORD(~(SF|ZF|PF));
        if(value&sign)flags_|=SF;
        if(value==0)flags_|=ZF;
        if(parityEven(BYTE(value)))flags_|=PF;
    }
    return value;
}
bool X86Core::jumpCondition(unsigned code) const
{
    const bool cf=(flags_&CF)!=0,zf=(flags_&ZF)!=0;
    const bool sf=(flags_&SF)!=0,of=(flags_&OF)!=0,pf=(flags_&PF)!=0;
    switch(code&15) {
    case 0:return of;case 1:return !of;
    case 2:return cf;case 3:return !cf;
    case 4:return zf;case 5:return !zf;
    case 6:return cf||zf;case 7:return !cf&&!zf;
    case 8:return sf;case 9:return !sf;
    case 10:return pf;case 11:return !pf;
    case 12:return sf!=of;case 13:return sf==of;
    case 14:return zf||(sf!=of);case 15:return !zf&&(sf==of);
    }
    return false;
}
// Coarse timing DB in CPU clock cycles. This deliberately excludes 8088
// prefetch-queue stalls, bus wait states, and detailed V20 microtiming.
// A single shared approximation is enough to run system timers; it is not
// a cycle-accurate benchmark. Unsupported opcodes stop the guest CPU in executeOne.
namespace {
std::array<unsigned,256> make8088Cycles() {
    std::array<unsigned,256> t{};
    t.fill(4); // typical short instruction fallback
    for(unsigned op=0x00;op<=0x3b;++op)
        if((op&7)<=3)t[op]=3; // ALU: register case; memory adds below
    for(unsigned op=0x40;op<=0x4f;++op)t[op]=3;
    for(unsigned op=0x50;op<=0x57;++op)t[op]=15;
    for(unsigned op=0x58;op<=0x5f;++op)t[op]=12;
    // 8088 decodes 60h-6Fh as aliases of 70h-7Fh: both Jcc
    // families are 4 clocks not taken, 16 clocks taken.
    // Explicitly classify the aliases instead of inheriting t.fill(4).
    for(unsigned op=0x60;op<=0x7f;++op)t[op]=4; // untaken conditional
    for(unsigned op=0x90;op<=0x97;++op)t[op]=3;
    for(unsigned op=0xb0;op<=0xbf;++op)t[op]=4;
    for(unsigned op=0xa4;op<=0xaf;++op)t[op]=14;
    t[0x90]=3; t[0xf4]=2; t[0x9b]=3;
    t[0xf5]=2;t[0xf8]=2;t[0xf9]=2;
    t[0xfa]=2;t[0xfb]=2;t[0xfc]=2;t[0xfd]=2;
    t[0x98]=2;t[0x99]=5;
    t[0xe8]=19;t[0xc3]=20;t[0xcb]=18;
    t[0xeb]=15;t[0xe9]=15;t[0xea]=15;
    t[0xcc]=72;t[0xcd]=71;t[0xcf]=44;
    t[0x06]=14;t[0x0e]=14;t[0x16]=14;t[0x1e]=14;
    t[0x07]=12;t[0x17]=12;t[0x1f]=12;
    t[0x88]=3;t[0x89]=3;t[0x8a]=3;t[0x8b]=3;t[0x8c]=3;t[0x8e]=3;
    t[0xc6]=4;t[0xc7]=4;t[0x80]=4;t[0x81]=4;t[0x83]=4;
    t[0xec]=8;t[0xed]=8;t[0xee]=8;t[0xef]=8;
    // Specific four-clock cases come AFTER the broad A4h-AFh
    // baseline so TEST A8h/A9h cannot be overwritten with 14.
    for(unsigned operation=0;operation<8;++operation) {
        t[operation*8+4]=4; // AL,imm8
        t[operation*8+5]=4; // AX,imm16
    }
    t[0xa8]=4; t[0xa9]=4; // TEST accumulator, immediate
    return t;
}
const std::array<unsigned,256> k8088Cycles=make8088Cycles();
std::array<unsigned,256> makeV20Cycles() {
    auto t=make8088Cycles();
    // V20 generally executes simple native instructions faster. Exact
    // per-opcode and prefetch behavior remains outside this model.
    for(auto& clocks:t)clocks=clocks>3 ? (clocks*3+3)/4 : clocks;
    // V20 execution-unit clocks, NEC uPD70108 manual Table 2-8.
    // Unclassified instructions retain the previous provisional values.
    for(unsigned op=0x40;op<=0x4f;++op)t[op]=2;
    for(unsigned op=0x50;op<=0x5f;++op)t[op]=12;
    for(unsigned op=0x70;op<=0x7f;++op)t[op]=4;
    for(unsigned op=0xb0;op<=0xbf;++op)t[op]=4;
    for(unsigned op=0;op<8;++op){t[op*8+4]=4;t[op*8+5]=4;}
    t[0x90]=3;
    t[0x98]=2;t[0x99]=4;
    t[0x27]=7;t[0x2f]=7;
    t[0x37]=3;t[0x3f]=3;
    t[0x9e]=3;t[0x9f]=2;
    t[0x9c]=12;t[0x9d]=12;
    t[0x06]=12;t[0x0e]=12;t[0x16]=12;t[0x1e]=12;
    t[0x07]=12;t[0x17]=12;t[0x1f]=12;
    t[0xa8]=4;t[0xa9]=4;
    t[0xa0]=10;t[0xa1]=14;t[0xa2]=9;t[0xa3]=13;
    t[0xe4]=9;t[0xe5]=13;t[0xec]=8;t[0xed]=12;
    t[0xe6]=8;t[0xe7]=12;t[0xee]=8;t[0xef]=12;
    t[0xe8]=20;t[0x9a]=29;
    t[0xe9]=13;t[0xeb]=12;t[0xea]=15;
    t[0xc3]=19;t[0xcb]=29;t[0xc2]=24;t[0xca]=32;
    t[0xce]=3;t[0xf4]=2;
    t[0xf5]=2;t[0xf8]=2;t[0xf9]=2;
    t[0xfa]=2;t[0xfb]=2;t[0xfc]=2;t[0xfd]=2;
    return t;
}
const std::array<unsigned,256> kV20Cycles=makeV20Cycles();

// The V20 8080-emulation interpreter previously returned four CPU
// clocks for virtually every opcode. This is an intentionally coarse
// instruction-level estimate based on the decoded V20 microcode
// paths 348h-3FFh, NOT Intel 8080 T-states or measured V20 cycles.
// Values allow for the micro-operations and byte bus transfers
// (V20 has an 8-bit bus), including approximate decode/BIU cost.
// Variable-flow instructions are finalized in the 8080 interpreter.
std::array<unsigned,256> makeV20EmulationCycles() {
    std::array<unsigned,256> t{};
    t.fill(4); // rare/unclassified cases; not a claim of accuracy
    for(unsigned op=0x00;op<=0x38;op+=8)t[op]=3; // 8080 NOP aliases
    for(unsigned op=0x40;op<=0x7f;++op) {
        if(op==0x76) {t[op]=3;continue;} // HLT
        t[op]=((op&7)==6 || ((op>>3)&7)==6)?9u:5u;
    }
    for(unsigned op=0x80;op<=0xbf;++op)t[op]=(op&7)==6?9u:5u;
    for(unsigned r=0;r<8;++r) {
        t[8*r+4]=r==6?13u:5u; // INR
        t[8*r+5]=r==6?13u:5u; // DCR
        t[8*r+6]=r==6?10u:5u; // MVI
    }
    for(unsigned r=0;r<4;++r) {
        t[0x01+16*r]=7;  // LXI
        t[0x03+16*r]=4;  // INX
        t[0x0b+16*r]=4;  // DCX
        t[0x09+16*r]=5;  // DAD
        t[0xc1+16*r]=15; // POP, including PSW
        t[0xc5+16*r]=15; // PUSH, including PSW
    }
    // The 8080 Ccc/Rcc/Jcc encodings share three selector masks.
    for(unsigned cc=0;cc<8;++cc) {
        t[0xc0+8*cc]=6; // Rcc not taken
        t[0xc2+8*cc]=8; // Jcc not taken
        t[0xc4+8*cc]=8; // Ccc not taken
        t[0xc7+8*cc]=18; // RST n
    }
    for(unsigned i=0;i<8;++i)t[0xc6+8*i]=5; // ALU immediate
    t[0x02]=9;t[0x12]=9; // STAX
    t[0x0a]=9;t[0x1a]=9; // LDAX
    t[0x22]=18;t[0x2a]=18; // SHLD/LHLD
    t[0x32]=13;t[0x3a]=13; // STA/LDA
    t[0x07]=6;t[0x0f]=6;t[0x17]=6;t[0x1f]=6; // rotates
    t[0x27]=6;t[0x2f]=4; // DAA/CMA
    t[0x37]=3;t[0x3f]=3; // STC/CMC
    t[0xe3]=20;t[0xeb]=5; // XTHL/XCHG
    t[0xe9]=8;t[0xf9]=3; // PCHL/SPHL
    t[0xc3]=12;t[0xcb]=12; // JMP and alias
    t[0xcd]=22;t[0xdd]=22;t[0xfd]=22; // CALL and aliases
    t[0xc9]=17;t[0xd9]=17; // RET and alias
    t[0xd3]=12;t[0xdb]=12; // OUT/IN
    t[0xfb]=3;t[0xf3]=3; // EI/DI
    // ED xx is mode control, not an ordinary 8080 instruction.
    // Its two concrete forms receive their own explicit estimates.
    t[0xed]=4;
    return t;
}
const std::array<unsigned,256> kV20EmulationCycles=makeV20EmulationCycles();
}
void X86Core::executeOne()
{
    if(fault_) {lastCycles_=0;return;}
    const bool idlePrefix=idleHintPrefix_;
    idleHintPrefix_=idleHint_=false;
    lastCycles_=0;
    timingModRmMemory_=false;
    timingEaCycles_=0;
    timingShiftCount_=0;
    timingModRmExtension_=0;
    timingMultiplyCycles_=0;
    timingSignedMultiplyCycles_=0;
    timingDivideCycles_=0;
    // 8088 recognizes maskable IRQs at instruction boundaries. STI and
    // MOV SS defer recognition until the following instruction completes.
    const bool inhibited=irqInhibit_!=0;
    if(irqInhibit_!=0)--irqInhibit_;
    if(!inhibited && (flags_&0x0200) && bus_.interruptPending()) {
        interrupt(bus_.acknowledgeInterrupt());
        if(variant_==CpuType::I8088)lastCycles_=61;
        return;
    }
    if(halted_)return;
    if(emulation8080_) {
        const BYTE instruction=fetch8();
        lastCycles_=kV20EmulationCycles[instruction];
        // On the 8080 these unused opcodes behave as one-byte NOPs.
        // They must not consume an immediate operand or alter flags.
        if(instruction==0x00 || instruction==0x08 || instruction==0x10 ||
           instruction==0x18 || instruction==0x20 || instruction==0x28 ||
           instruction==0x30 || instruction==0x38)return;
        if(instruction==0xed) {
            const BYTE subopcode=fetch8();
            if(subopcode==0xed) { // CALLN imm8: invoke native interrupt routine
                lastCycles_=42; // microcoded entry plus interrupt frame
                const BYTE vector=fetch8();
                interrupt(vector);
                return;
            }
            if(subopcode==0xfd) { // RETEM: restore the native frame
                lastCycles_=28; // microcoded return plus frame restore
                if((interruptModeDepth_==0) ||
                   interruptModeStack_[interruptModeDepth_-1]!=ModeFrame::Brkem)
                    return guestFault("RETEM without matching BRKEM");
                ip_=pop16();
                segments_[1]=pop16();
                flags_=WORD(pop16()|0x0002);
                emulation8080_=false;
                --interruptModeDepth_;
                return;
            }
            return guestFault("NEC V20 8080 mode instruction not implemented");
        }
        if(instruction==0x76) {halted_=true;return;} // 8080 HLT
        // NEC maps A=AL, B/C=CH/CL, D/E=DH/DL, H/L=BH/BL,
        // and the 8080 stack pointer to BP. The 8080 data segment is DS.
        const auto readReg=[&](unsigned index)->BYTE {
            switch(index&7u) {
            case 0:return getReg8(5); // B=CH
            case 1:return getReg8(1); // C=CL
            case 2:return getReg8(6); // D=DH
            case 3:return getReg8(2); // E=DL
            case 4:return getReg8(7); // H=BH
            case 5:return getReg8(3); // L=BL
            case 6:return readData8(physical(segments_[3],regs_[3]));
            default:return getReg8(0); // A=AL
            }
        };
        const auto writeReg=[&](unsigned index,BYTE value) {
            switch(index&7u) {
            case 0:setReg8(5,value);break;
            case 1:setReg8(1,value);break;
            case 2:setReg8(6,value);break;
            case 3:setReg8(2,value);break;
            case 4:setReg8(7,value);break;
            case 5:setReg8(3,value);break;
            case 6:writeData8(physical(segments_[3],regs_[3]),value);break;
            default:setReg8(0,value);break;
            }
        };
        // 8080 arithmetic flags map S/Z/AC/P/C to SF/ZF/AF/PF/CF.
        // The 8080 does not define the x86 overflow flag.
        const auto update8080=[&](unsigned lhs,unsigned rhs,unsigned result,
                              bool subtract,bool carryIn) {
            const BYTE out=BYTE(result);
            flags_=WORD(flags_&~(CF|PF|AF|ZF|SF));
            if(subtract ? lhs<(rhs+unsigned(carryIn))
                        : result>255u)flags_|=CF;
            // Intel 8080 compatibility: AC indicates carry out of bit 3,
            // i.e. NO half-borrow for subtraction (unlike native x86 AF).
            // V20 emulation-mode silicon behavior awaits reference data.
            const unsigned lowLhs=lhs&0x0fu,lowRhs=rhs&0x0fu;
            const bool auxiliary=subtract
                ? lowLhs>=(lowRhs+unsigned(carryIn))
                : (lowLhs+lowRhs+unsigned(carryIn))>0x0fu;
            if(auxiliary)flags_|=AF;
            if(out==0)flags_|=ZF;
            if(out&0x80)flags_|=SF;
            if(parityEven(out))flags_|=PF;
        };
        const auto arithmetic=[&](unsigned op,BYTE rhs) {
            const unsigned lhs=getReg8(0);
            const unsigned incoming=(flags_&CF)?1u:0u;
            unsigned out=lhs;
            switch(op) {
            case 0:case 1: { // ADD / ADC
                const unsigned carry=op==1?incoming:0u;
                out=lhs+rhs+carry;
                update8080(lhs,rhs,out,false,carry!=0);
                break;
            }
            case 2:case 3:case 7: { // SUB / SBB / CMP
                const unsigned borrow=op==3?incoming:0u;
                out=(lhs-rhs-borrow)&255u;
                update8080(lhs,rhs,out,true,borrow!=0);
                break;
            }
            case 4: // ANA
                out=lhs&rhs;
                flags_=WORD(flags_&~(CF|PF|AF|ZF|SF));
                if((lhs|rhs)&0x08u)flags_|=AF; // 8080 ANA: OR of operand bit 3
                if(out==0)flags_|=ZF;
                if(out&0x80)flags_|=SF;
                if(parityEven(BYTE(out)))flags_|=PF;
                break;
            case 5:case 6: // XRA / ORA
                out=op==5?(lhs^rhs):(lhs|rhs);
                flags_=WORD(flags_&~(CF|PF|AF|ZF|SF));
                if(out==0)flags_|=ZF;
                if(out&0x80)flags_|=SF;
                if(parityEven(BYTE(out)))flags_|=PF;
                break;
            }
            if(op!=7)setReg8(0,BYTE(out));
        };
        if((instruction&0xc0)==0x80) {
            arithmetic((instruction>>3)&7u,readReg(instruction&7u));
            return;
        }
        if((instruction&0xc7)==0x04 || (instruction&0xc7)==0x05) {
            const unsigned index=(instruction>>3)&7u;
            const BYTE lhs=readReg(index);
            const bool decrement=(instruction&1u)!=0;
            const unsigned result=decrement ? unsigned(BYTE(lhs-1u))
                                            : unsigned(BYTE(lhs+1u));
            const bool oldCarry=(flags_&CF)!=0;
            update8080(lhs,1u,result,decrement,false);
            if(oldCarry)flags_|=CF;
            else flags_&=WORD(~CF);
            writeReg(index,BYTE(result));
            return;
        }
        if((instruction&0xc0)==0x40) { // MOV r,r / MOV r,M / MOV M,r
            writeReg((instruction>>3)&7u,readReg(instruction&7u));
            return;
        }
        if((instruction&0xc7)==0x06) { // MVI r,imm8
            const BYTE value=fetch8();
            writeReg((instruction>>3)&7u,value);
            return;
        }
        if((instruction&0xcf)==0x01) { // LXI B,D,H,SP
            const WORD value=fetch16();
            switch((instruction>>4)&3u) {
            case 0:regs_[1]=value;break; // BC=CX
            case 1:regs_[2]=value;break; // DE=DX
            case 2:regs_[3]=value;break; // HL=BX
            case 3:regs_[5]=value;break; // SP=BP
            }
            return;
        }
        // 8080 stack lives at DS:BP; the native-mode interrupt frame
        // remains on SS:SP so RETEM can restore it independently.
        const auto push8080=[&](WORD value) {
            regs_[5]=WORD(regs_[5]-2);
            writeData8(physical(segments_[3],regs_[5]),BYTE(value));
            writeData8(physical(segments_[3],WORD(regs_[5]+1)),BYTE(value>>8));
        };
        const auto pop8080=[&]()->WORD {
            const WORD lo=readData8(physical(segments_[3],regs_[5]));
            const WORD hi=readData8(physical(segments_[3],WORD(regs_[5]+1)));
            regs_[5]=WORD(regs_[5]+2);
            return WORD(lo|(hi<<8));
        };
        const auto condition8080=[&](unsigned cc)->bool {
            switch(cc&7u) {
            case 0:return (flags_&ZF)==0; // NZ
            case 1:return (flags_&ZF)!=0; // Z
            case 2:return (flags_&CF)==0; // NC
            case 3:return (flags_&CF)!=0; // C
            case 4:return (flags_&PF)==0; // PO
            case 5:return (flags_&PF)!=0; // PE
            case 6:return (flags_&SF)==0; // P
            default:return (flags_&SF)!=0; // M
            }
        };
        if((instruction&0xc7)==0xc2) { // Jcc addr
            const WORD target=fetch16();
            if(condition8080(instruction>>3)) {
                lastCycles_=13; // taken: extra PC write and queue flush
                ip_=target;
            }
            return;
        }
        if((instruction&0xc7)==0xc4) { // Ccc addr
            const WORD target=fetch16();
            if(condition8080(instruction>>3)) {
                lastCycles_=22; // taken: stack write + control transfer
                push8080(ip_);
                ip_=target;
            }
            return;
        }
        if((instruction&0xc7)==0xc0) { // Rcc
            if(condition8080(instruction>>3)) {
                lastCycles_=17; // taken: stack read + control transfer
                ip_=pop8080();
            }
            return;
        }
        if((instruction&0xc7)==0xc7) { // RST n
            push8080(ip_);
            ip_=WORD(instruction&0x38);
            return;
        }
        if((instruction&0xcf)==0xc5) { // PUSH B/D/H/PSW
            const unsigned pair=(instruction>>4)&3u;
            WORD value=0;
            if(pair==0)value=regs_[1];
            else if(pair==1)value=regs_[2];
            else if(pair==2)value=regs_[3];
            else {
                const BYTE f=BYTE((flags_&(SF|ZF|AF|PF|CF))|0x02);
                value=WORD((WORD(getReg8(0))<<8)|f);
            }
            push8080(value);
            return;
        }
        if((instruction&0xcf)==0xc1) { // POP B/D/H/PSW
            const unsigned pair=(instruction>>4)&3u;
            const WORD value=pop8080();
            if(pair==0)regs_[1]=value;
            else if(pair==1)regs_[2]=value;
            else if(pair==2)regs_[3]=value;
            else {
                setReg8(0,BYTE(value>>8));
                // PSW supplies only 8080 S/Z/AC/P/C; keep native
                // control flags and force the reserved x86 FLAGS bit.
                flags_=WORD((flags_&~(SF|ZF|AF|PF|CF))|
                            (value&(SF|ZF|AF|PF|CF))|0x0002);
            }
            return;
        }
        if((instruction&0xcf)==0x03 || (instruction&0xcf)==0x0b) {
            const unsigned pair=(instruction>>4)&3u;
            WORD& target=regs_[pair==3?5u:(pair==2?3u:pair==1?2u:1u)];
            target=WORD(target+((instruction&8u)?-1:1)); // INX/DCX
            return;
        }
        if((instruction&0xcf)==0x09) { // DAD rp: HL += rp; only CY changes
            const unsigned pair=(instruction>>4)&3u;
            const WORD rhs=regs_[pair==3?5u:(pair==2?3u:pair==1?2u:1u)];
            const unsigned result=unsigned(regs_[3])+rhs;
            regs_[3]=WORD(result);
            flags_=WORD((flags_&~CF)|((result>0xffffu)?CF:0));
            return;
        }
        switch(instruction) {
        case 0xeb: { // XCHG D,H
            const WORD temp=regs_[2];
            regs_[2]=regs_[3];
            regs_[3]=temp;
            return;
        }
        case 0xe3: { // XTHL: exchange HL with word at 8080 SP
            const WORD offset=regs_[5];
            const BYTE lo=readData8(physical(segments_[3],offset));
            const BYTE hi=readData8(physical(segments_[3],WORD(offset+1)));
            writeData8(physical(segments_[3],offset),BYTE(regs_[3]));
            writeData8(physical(segments_[3],WORD(offset+1)),BYTE(regs_[3]>>8));
            regs_[3]=WORD(lo|(WORD(hi)<<8));
            return;
        }
        case 0x07: case 0x0f: case 0x17: case 0x1f: {
            const BYTE value=getReg8(0);
            const bool oldCarry=(flags_&CF)!=0;
            bool carry=false;
            BYTE result=0;
            switch(instruction) {
            case 0x07: carry=(value&0x80)!=0;result=BYTE((value<<1)|BYTE(carry));break; // RLC
            case 0x0f: carry=(value&1)!=0;result=BYTE((value>>1)|(carry?0x80:0));break; // RRC
            case 0x17: carry=(value&0x80)!=0;result=BYTE((value<<1)|BYTE(oldCarry));break; // RAL
            default: carry=(value&1)!=0;result=BYTE((value>>1)|(oldCarry?0x80:0));break; // RAR
            }
            setReg8(0,result);
            flags_=WORD((flags_&~CF)|(carry?CF:0));
            return;
        }
        case 0x27: { // 8080 DAA: decimal-adjust AL after BCD addition
            const unsigned original=getReg8(0);
            const bool oldCarry=(flags_&CF)!=0;
            const bool oldAux=(flags_&AF)!=0;
            unsigned correction=0;
            if((original&0x0f)>9 || oldAux)correction|=0x06;
            const bool highAdjust=original>0x99 || oldCarry;
            if(highAdjust)correction|=0x60;
            const unsigned sum=original+correction;
            const BYTE adjusted=BYTE(sum);
            flags_=WORD(flags_&~(CF|AF|ZF|SF|PF));
            if(highAdjust)flags_|=CF;
            if(((original^sum^correction)&0x10u)!=0)flags_|=AF;
            if(adjusted==0)flags_|=ZF;
            if(adjusted&0x80)flags_|=SF;
            if(parityEven(adjusted))flags_|=PF;
            setReg8(0,adjusted);
            return;
        }
        case 0x2f: setReg8(0,BYTE(~getReg8(0)));return; // CMA
        case 0x37: flags_|=CF;return; // STC
        case 0x3f: flags_^=CF;return; // CMC
        case 0xdb: { // IN port: 8080 immediate 8-bit port, result in A
            const BYTE port=fetch8();
            setReg8(0,readPort8(port));
            return;
        }
        case 0xd3: { // OUT port: 8080 immediate 8-bit port, value from A
            const BYTE port=fetch8();
            writePort8(port,getReg8(0));
            return;
        }
        case 0xfb: flags_|=0x0200;irqInhibit_=1;return; // EI: next instruction completes before IRQ
        case 0xf3: flags_&=WORD(~0x0200);return; // DI
        case 0xc3: case 0xcb: ip_=fetch16();return; // JMP and 8080 alias
        case 0xcd: case 0xdd: case 0xfd: { // CALL and 8080 aliases
            const WORD target=fetch16();
            push8080(ip_);
            ip_=target;
            return;
        }
        case 0xc9: case 0xd9: ip_=pop8080();return; // RET and 8080 alias
        case 0xe9: ip_=regs_[3];return; // PCHL
        case 0xf9: regs_[5]=regs_[3];return; // SPHL
        case 0xc6: arithmetic(0,fetch8());return;
        case 0xce: arithmetic(1,fetch8());return;
        case 0xd6: arithmetic(2,fetch8());return;
        case 0xde: arithmetic(3,fetch8());return;
        case 0xe6: arithmetic(4,fetch8());return;
        case 0xee: arithmetic(5,fetch8());return;
        case 0xf6: arithmetic(6,fetch8());return;
        case 0xfe: arithmetic(7,fetch8());return;
        case 0x02: case 0x12: { // STAX B / STAX D
            const WORD off=regs_[instruction==0x02?1u:2u];
            writeData8(physical(segments_[3],off),getReg8(0));
            return;
        }
        case 0x0a: case 0x1a: { // LDAX B / LDAX D
            const WORD off=regs_[instruction==0x0a?1u:2u];
            setReg8(0,readData8(physical(segments_[3],off)));
            return;
        }
        case 0x22: { // SHLD addr
            const WORD off=fetch16();
            writeData8(physical(segments_[3],off),BYTE(regs_[3]));
            writeData8(physical(segments_[3],WORD(off+1)),BYTE(regs_[3]>>8));
            return;
        }
        case 0x2a: { // LHLD addr
            const WORD off=fetch16();
            const BYTE lo=readData8(physical(segments_[3],off));
            const BYTE hi=readData8(physical(segments_[3],WORD(off+1)));
            regs_[3]=WORD(lo|(WORD(hi)<<8));
            return;
        }
        case 0x32: // STA addr
            writeData8(physical(segments_[3],fetch16()),getReg8(0));
            return;
        case 0x3a: // LDA addr
            setReg8(0,readData8(physical(segments_[3],fetch16())));
            return;
        default:
            return guestFault("NEC V20 8080 mode instruction not implemented");
        }
    }
    const WORD opAddress=ip_;
    segmentOverride_=-1;
    BYTE repeat=0;
    bool lockPrefix=false;
    BYTE opcode=0;
    unsigned prefixCount=0;
    while(true) {
        opcode=fetch8();
        if(opcode==0xf2 || opcode==0xf3)repeat=opcode;
        else if((opcode==0x64 || opcode==0x65) && variant_==CpuType::NECV20)
            repeat=opcode;
        else if(opcode==0xf0)lockPrefix=true;
        else if(opcode==0x26)segmentOverride_=0;
        else if(opcode==0x2e)segmentOverride_=1;
        else if(opcode==0x36)segmentOverride_=2;
        else if(opcode==0x3e)segmentOverride_=3;
        else break;
        if(++prefixCount>=15)return guestFault("too many 8088 prefixes");
    }
    lastCycles_=(variant_==CpuType::NECV20 ? kV20Cycles : k8088Cycles)[opcode];
    lastCycles_+=2*prefixCount; // approximate prefix decoding overhead
    if(variant_==CpuType::I8088) {
        // Intel 8088 instruction-level best-case timing; bus prefetch and
        // external WAIT remain outside the instruction scheduler.
        unsigned clocks=0;
        switch(opcode) {
        case 0x9a: clocks=36;break; // CALL far immediate
        case 0xc2: case 0xc0: clocks=24;break; // RET near imm
        case 0xc3: case 0xc1: clocks=20;break; // RET near
        case 0xca: case 0xc8: clocks=34;break; // RET far imm
        case 0xcb: case 0xc9: clocks=33;break; // RET far
        case 0x9c: clocks=14;break; // PUSHF
        case 0x9d: clocks=12;break; // POPF
        case 0x0f: clocks=12;break; // POP CS (8088 undocumented)
        case 0xa0: case 0xa2: clocks=14;break; // 8088 MOV direct byte memory
        case 0xa1: case 0xa3: clocks=14;break; // 8088 MOV direct word memory
        case 0xd7: clocks=11;break; // XLAT
        case 0xe4: case 0xe5: case 0xe6: case 0xe7: clocks=14;break;
        case 0xec: case 0xed: case 0xee: case 0xef: clocks=12;break;
        case 0x9b: clocks=4;break; // WAIT
        case 0x9e: clocks=4;break; // SAHF
        case 0x9f: clocks=4;break; // LAHF
        case 0xea: case 0xe9: case 0xeb: clocks=15;break;
        case 0x27: case 0x2f: clocks=4;break;
        case 0x37: case 0x3f: clocks=8;break;
        case 0xd4: clocks=83;break;
        case 0xd5: clocks=60;break;
        default:break;
        }
        if(clocks)lastCycles_=clocks+2*prefixCount;
    }
    struct TimingFinalize {
        X86Core& cpu;
        BYTE opcode;
        unsigned prefixes;
        ~TimingFinalize() {
            if(cpu.variant_==CpuType::NECV20) {
                // V20 Table 2-8 gives full instruction clocks for
                // an 8-bit bus: unlike 8088, do not add Intel EA.
                const unsigned prefix=2u*prefixes;
                const bool memory=cpu.timingModRmMemory_;
                const bool word=(opcode&1u)!=0;
                const unsigned ext=cpu.timingModRmExtension_;
                if(opcode<=0x3b && (opcode&7)<=3 && (opcode&4)==0) {
                    const bool cmp=(opcode&0x38)==0x38;
                    const bool regDest=(opcode&2)!=0;
                    cpu.lastCycles_=prefix+(memory
                        ? ((cmp||regDest)?(word?15u:11u):(word?24u:16u))
                        :2u);
                    return;
                }
                if(opcode>=0x80 && opcode<=0x83) {
                    const bool wide=opcode==0x81 || opcode==0x83;
                    const bool cmp=ext==7;
                    cpu.lastCycles_=prefix+(memory
                        ? (cmp?(wide?17u:13u):(wide?26u:18u))
                        :4u);
                    return;
                }
                if(opcode>=0x88 && opcode<=0x8b) {
                    cpu.lastCycles_=prefix+(memory
                        ? ((opcode&2)?(word?15u:11u):(word?13u:9u))
                        :2u);
                    return;
                }
                if(opcode==0x84 || opcode==0x85) {
                    // NEC V20 TEST r/m,reg: 2 register,
                    // 10/14 memory clocks (byte/word).
                    cpu.lastCycles_=prefix+(memory?(word?14u:10u):2u);
                    return;
                }
                if((opcode==0xf6 || opcode==0xf7) && ext<=1) {
                    // TEST r/m,imm: 4 register, 11/15 memory.
                    cpu.lastCycles_=prefix+(memory?(word?15u:11u):4u);
                    return;
                }
                if(opcode==0x8c || opcode==0x8e) {
                    cpu.lastCycles_=prefix+(memory
                        ? (opcode==0x8c?14u:15u):2u);
                    return;
                }
                if(opcode==0xc6 || opcode==0xc7) {
                    cpu.lastCycles_=prefix+(memory?(word?15u:11u):4u);
                    return;
                }
                if(opcode==0xc4 || opcode==0xc5) {
                    cpu.lastCycles_=prefix+26u;
                    return;
                }
                if(opcode==0x8d) {
                    cpu.lastCycles_=prefix+4u;
                    return;
                }
                if((opcode>=0xd0 && opcode<=0xd3) ||
                   opcode==0xc0 || opcode==0xc1) {
                    // V20 ROL/ROR/RCL/RCR/SHL/SHR/SAR:
                    // one-bit: reg=6, memory=16/24 clocks.
                    // CL or immediate: reg=7+n, mem=19/27+n.
                    // n is the unmasked V20 shift count.
                    const bool single=(opcode==0xd0 || opcode==0xd1);
                    const unsigned n=cpu.timingShiftCount_;
                    cpu.lastCycles_=prefix+(single
                        ? (memory?(word?24u:16u):6u)
                        : (memory?(word?27u:19u)+n:7u+n));
                    return;
                }
                if(opcode==0xfe && ext<=1) {
                    cpu.lastCycles_=prefix+(memory?16u:2u);
                    return;
                }
                if(opcode==0xff && ext<=1) {
                    cpu.lastCycles_=prefix+(memory?24u:2u);
                    return;
                }
                if((opcode==0xf6 || opcode==0xf7) &&
                   (ext==2 || ext==3)) {
                    cpu.lastCycles_=prefix+(memory
                        ? (word?24u:16u):2u);
                    return;
                }
                // For still-unclassified V20 instructions, fall
                // through to the original provisional ModR/M memory
                // adjustment below. Do not change their old behavior.
            }
            if(cpu.variant_==CpuType::I8088) {
                // Keep instruction execution and timing accounting separate:
                // EA is charged once, byte transfers are included in the
                // per-instruction memory baseline, and an 8088 word memory
                // transfer needs a second 8-bit bus cycle (+4 clocks).
                const unsigned prefixCycles=2*prefixes;
                const bool memory=cpu.timingModRmMemory_;
                const unsigned ea=cpu.timingEaCycles_;
                const unsigned ext=cpu.timingModRmExtension_;
                if(opcode>=0x80 && opcode<=0x83) {
                    // The 8088 Group 1 timing entry is 4 clocks for
                    // registers, 23+EA for memory, including CMP and
                    // both byte/word variants. The reference value
                    // already accounts for its byte-wide bus; adding
                    // an inferred width penalty double counts cycles.
                    cpu.lastCycles_=prefixCycles+(memory?23u+ea:4u);
                    return;
                }
                if(opcode==0xf6 || opcode==0xf7) {
                    if(ext<=1) {
                        // F6/F7 TEST: the published 8088 memory
                        // timing is 11+EA for either operand width.
                        cpu.lastCycles_=prefixCycles+(memory?11u+ea:5u);
                        return;
                    }
                    if(ext==2 || ext==3) {
                        // NOT/NEG: 24+EA for both r/m8 and r/m16.
                        // The 8088-specific reference already includes
                        // the word transfer time.
                        cpu.lastCycles_=prefixCycles+(memory?24u+ea:3u);
                        return;
                    }
                    if(ext==4 && cpu.timingMultiplyCycles_!=0) {
                        // MUL is microcoded: account for the tested
                        // multiplier bits rather than a constant cost.
                        // Memory variants add six clocks plus EA.
                        cpu.lastCycles_=prefixCycles+cpu.timingMultiplyCycles_
                                        +(memory?6u+ea:0u);
                        return;
                    }
                    if(ext==5 && cpu.timingSignedMultiplyCycles_!=0) {
                        cpu.lastCycles_=prefixCycles+cpu.timingSignedMultiplyCycles_
                                       +(memory?6u+ea:0u);
                        return;
                    }
                    if((ext==6 || ext==7) && cpu.timingDivideCycles_!=0) {
                        cpu.lastCycles_=prefixCycles+cpu.timingDivideCycles_
                                       +(memory?6u+ea:0u);
                        return;
                    }
                    // Divide-error exceptions still need hardware trace
                    // characterization: they deliberately retain the
                    // previous approximate exception path here.
                }
                if(opcode==0xfe && ext<=1) {
                    cpu.lastCycles_=prefixCycles+(memory?23u+ea:3u);
                    return;
                }
                if(opcode==0xff) {
                    unsigned clocks=0;
                    switch(ext) {
                    case 0: case 1: clocks=memory?23u+ea:3u;break;
                    case 2: clocks=memory?29u+ea:24u;break; // near indirect CALL
                    case 3: clocks=53u+ea;break;
                    case 4: clocks=memory?18u+ea:11u;break;
                    case 5: clocks=24u+ea;break;
                    case 6: case 7: clocks=memory?24u+ea:15u;break;
                    }
                    cpu.lastCycles_=prefixCycles+clocks;
                    return;
                }
                if(opcode==0x8f && ext==0) {
                    cpu.lastCycles_=prefixCycles+(memory?25u+ea:12u);
                    return;
                }
                if(opcode==0x8d) {
                    cpu.lastCycles_=prefixCycles+2u+ea;
                    return;
                }
                if(opcode==0xc4 || opcode==0xc5) {
                    cpu.lastCycles_=prefixCycles+24u+ea;
                    return;
                }
                if(opcode==0x84 || opcode==0x85) {
                    // The Intel 8088-specific opcode table lists
                    // TEST r/m8,r8 and TEST r/m16,r16 alike:
                    // 3 clocks (register), 13+EA (memory).
                    cpu.lastCycles_=prefixCycles+(memory?13u+ea:3u);
                    return;
                }
                if(opcode==0x86 || opcode==0x87) {
                    // The 8088-specific XCHG table likewise gives
                    // 4 register or 25+EA memory clocks for either
                    // operand width. Do not use 8086 byte timings.
                    cpu.lastCycles_=prefixCycles+(memory?25u+ea:4u);
                    return;
                }
                if(opcode>=0xd0 && opcode<=0xd3) {
                    const bool word=(opcode&1)!=0;
                    const bool variable=(opcode&2)!=0;
                    const unsigned count=cpu.timingShiftCount_;
                    // 8088 word memory RMW needs two additional byte bus
                    // transfers versus the 8086 reference timing table.
                    // Published 8088 Group 2 timings use the
                    // same reference cycle totals for byte and word:
                    // memory by 1 = 23+EA; by CL = 28+EA+4*CL.
                    // Do not double-count word memory bus transfers.
                    (void)word;
                    cpu.lastCycles_=prefixCycles+(variable
                        ? (memory ? 28u+ea+4u*count : 8u+4u*count)
                        : (memory ? 23u+ea : 2u));
                    return;
                }
                if(opcode>=0xd8 && opcode<=0xdf) {
                    // ESC instruction handoff: register form consumes
                    // no data bus cycle; memory form includes EA time.
                    // The 8087 itself is not emulated here.
                    cpu.lastCycles_=prefixCycles+
                        (memory?12u+ea:2u);
                    return;
                }
                if(opcode>=0x88 && opcode<=0x8b) {
                    // Published 8088 MOV clocks are 13+EA for
                    // memory destination and 12+EA for memory source
                    // for both byte and word forms.
                    cpu.lastCycles_=prefixCycles+(memory
                        ? ((opcode&2)?12u:13u)+ea : 2u);
                    return;
                }
                if(opcode==0x8c || opcode==0x8e) {
                    // 8088-specific reference clocks already include
                    // the word transfer: MOV r/m16,Sreg = 13+EA,
                    // MOV Sreg,r/m16 = 12+EA; register forms = 2.
                    cpu.lastCycles_=prefixCycles+(memory
                        ? (opcode==0x8c?13u:12u)+ea : 2u);
                    return;
                }
                if(opcode==0xc6 || opcode==0xc7) {
                    cpu.lastCycles_=prefixCycles+(memory ? 14u+ea : 4u);
                    return;
                }
                if(opcode<=0x3b && (opcode&7)<=3 && (opcode&4)==0) {
                    const bool word=(opcode&1)!=0;
                    const bool destReg=(opcode&2)!=0;
                    const bool cmp=(opcode&0x38)==0x38;
                    // Intel 8088 timing table: every r/m,reg form
                    // (including CMP) is 24+EA for memory; reg,r/m
                    // is 13+EA. These published 8088 totals already
                    // include the word-bus behavior, so do not add
                    // an unverified per-byte supplement here.
                    (void)word;
                    (void)cmp;
                    cpu.lastCycles_=prefixCycles+(memory
                        ? (destReg?13u:24u)+ea : 3u);
                    return;
                }
            }
            // Not yet reference-classified: retain the previous estimate.
            if(cpu.timingModRmMemory_)
                cpu.lastCycles_+=cpu.variant_==CpuType::I8088?8:5;
        }
    } timingFinalize{*this,opcode,prefixCount};
    // The emulated bus executes one instruction at a time; LOCK imposes
    // no additional atomicity until concurrent bus masters are modeled.
    (void)lockPrefix;
    const bool ioString=variant_==CpuType::NECV20 && opcode>=0x6c && opcode<=0x6f;
    const bool stringOp=ioString || (opcode>=0xa4 && opcode<=0xa7) || (opcode>=0xaa && opcode<=0xaf);
    if(variant_==CpuType::I8088 && !stringOp)timingRepeatActive_=false;
    // Both 8088 and V20 permit REP/REPNE on F6/F7 group
    // arithmetic. REP-prefixed IDIV negates the quotient without
    // repeating. On V20, REPNC/REPC (64h/65h) are valid with all
    // string instructions, including MOVS/LODS/STOS and INS/OUTS.
    const bool repGroup3=(opcode==0xf6 || opcode==0xf7);
    if(repeat && !stringOp && !repGroup3)
        return guestFault("unsupported REP opcode");
    // Intel 8088's undocumented 60h..6Fh Jcc aliases must be
    // dispatched before the switch: 60h/61h/68h..6Fh also have
    // explicit NEC V20 cases that otherwise throw for an 8088.
    if(variant_==CpuType::I8088 && opcode>=0x60 && opcode<=0x6f) {
        const auto displacement=static_cast<std::int8_t>(fetch8());
        if(jumpCondition(opcode&15)) {
            
            ip_=WORD(ip_+displacement);
            lastCycles_+=12;
        }
        return;
    }
    switch(opcode) {
    case 0x6c: case 0x6d: case 0x6e: case 0x6f: {
        if(variant_!=CpuType::NECV20)
            return guestFault("opcode requires NEC V20");
        const bool word=(opcode&1)!=0;
        const bool input=(opcode&2)==0;
        const WORD delta=WORD((flags_&0x0400) ? (word?-2:-1) : (word?2:1));
        if(repeat && regs_[1]==0) {lastCycles_=2*prefixCount+2;break;}
        const WORD port=regs_[2];
        if(input) {
            const WORD value=word
                ? WORD(readPort8(port)|(WORD(readPort8(WORD(port+1)))<<8))
                : readPort8(port);
            const WORD offset=regs_[7];
            writeData8(physical(segments_[0],offset),BYTE(value));
            if(word)writeData8(physical(segments_[0],WORD(offset+1)),BYTE(value>>8));
            regs_[7]=WORD(offset+delta);
        } else {
            const WORD offset=regs_[6];
            const WORD segment=segments_[segmentOverride_>=0
                ? unsigned(segmentOverride_):3u];
            const WORD value=word
                ? WORD(readData8(physical(segment,offset)) |
                    (WORD(readData8(physical(segment,WORD(offset+1))))<<8))
                : readData8(physical(segment,offset));
            writePort8(port,BYTE(value));
            if(word)writePort8(WORD(port+1),BYTE(value>>8));
            regs_[6]=WORD(offset+delta);
        }
        if(repeat) {
            regs_[1]=WORD(regs_[1]-1);
            // V20 64h/65h on INS/OUTS behave as ordinary REP:
            // unlike CMPS/SCAS, no comparison updates carry to test.
            // All prefixes continue until CX is exhausted.
            if(regs_[1]!=0)ip_=opAddress;
        }
        break;
    }
    case 0xa4: case 0xa5: case 0xa6: case 0xa7:
    case 0xaa: case 0xab: case 0xac: case 0xad:
    case 0xae: case 0xaf: {
        const bool word=(opcode&1)!=0;
        const WORD delta=WORD((flags_&0x0400)?(word?-2:-1):(word?2:1));
        if(repeat && regs_[1]==0) {
            if(variant_==CpuType::I8088) {
                // REP setup is nine clocks even when CX is zero.
                // The REP prefix itself is included; preserve the
                // two-clock cost of any other accepted prefixes.
                lastCycles_=9u+2u*(prefixCount-1u);
                timingRepeatActive_=false;
            } else lastCycles_=2*prefixCount+2;
            break;
        }
        const bool mov=opcode==0xa4 || opcode==0xa5;
        const bool cmp=opcode==0xa6 || opcode==0xa7;
        const bool stos=opcode==0xaa || opcode==0xab;
        const bool lods=opcode==0xac || opcode==0xad;
        const bool scas=opcode==0xae || opcode==0xaf;
        const auto readString=[&](WORD segment,WORD offset)->WORD {
            const BYTE lo=readData8(physical(segment,offset));
            if(!word)return lo;
            return WORD(lo|(WORD(readData8(physical(segment,WORD(offset+1))))<<8));
        };
        const auto writeString=[&](WORD segment,WORD offset,WORD value) {
            writeData8(physical(segment,offset),BYTE(value));
            if(word)writeData8(physical(segment,WORD(offset+1)),BYTE(value>>8));
        };
        WORD source=0,destination=0;
        if(mov || cmp || lods) {
            source=readString(segments_[segmentOverride_>=0?unsigned(segmentOverride_):3u],regs_[6]);
            regs_[6]=WORD(regs_[6]+delta);
        }
        if(cmp || scas)destination=readString(segments_[0],regs_[7]);
        if(mov)writeString(segments_[0],regs_[7],source);
        if(stos)writeString(segments_[0],regs_[7],regs_[0]);
        if(lods)regs_[0]=word?source:WORD((regs_[0]&0xff00)|BYTE(source));
        if(cmp)alu(7,source,destination,word?16:8);
        if(scas)alu(7,word?regs_[0]:BYTE(regs_[0]),destination,word?16:8);
        if(mov || cmp || stos || scas)regs_[7]=WORD(regs_[7]+delta);
        if(repeat) {
            regs_[1]=WORD(regs_[1]-1);
            // REP is executed one iteration per executeOne(), so the DB
            // base represents one iteration, not the whole CX count.
            const bool carryRepeat=repeat==0x64 || repeat==0x65;
            // Carry-conditional repeats apply to comparison strings.
            // With MOVS/STOS/LODS, 64h/65h behave as ordinary REP.
            const bool continueRepeat=(cmp || scas)
                ? (carryRepeat
                    ? (((flags_&CF)!=0)==(repeat==0x65))
                    : (((flags_&ZF)!=0)==(repeat==0xf3)))
                : true;
            if(regs_[1]!=0 && continueRepeat)ip_=opAddress;
        }
        if(variant_==CpuType::I8088) {
            // REP is one iteration per executeOne(). The documented
            // 9-clock REP setup is charged once, not at every rewind.
            // The 8088 word variants include the additional byte-bus
            // transfers for each source/destination word.
            static constexpr unsigned normal[12]={
                18,26,22,30,11,15,12,16,15,19,0,0
            };
            static constexpr unsigned perRepeat[12]={
                17,25,22,30,10,14,13,17,15,19,0,0
            };
            unsigned index=0;
            switch(opcode) {
            case 0xa4:index=0;break;case 0xa5:index=1;break;
            case 0xa6:index=2;break;case 0xa7:index=3;break;
            case 0xaa:index=4;break;case 0xab:index=5;break;
            case 0xac:index=6;break;case 0xad:index=7;break;
            case 0xae:index=8;break;case 0xaf:index=9;break;
            }
            // Prefix overhead for segment override/LOCK remains separate;
            // the REP byte is covered by the documented setup cost.
            const unsigned extraPrefix=2*(prefixCount-(repeat?1u:0u));
            lastCycles_=extraPrefix+(repeat
                ? perRepeat[index]+(timingRepeatActive_?0u:9u)
                : normal[index]);
            timingRepeatActive_=repeat && ip_==opAddress;
        }
        break;
    }
    // Arithmetic/logic immediate-to-accumulator encodings have the pattern
    // 00xxx10w: AL/AX selected by w, operation selected by bits 5..3.
    case 0x04: case 0x05: case 0x0c: case 0x0d:
    case 0x14: case 0x15: case 0x1c: case 0x1d:
    case 0x24: case 0x25: case 0x2c: case 0x2d:
    case 0x34: case 0x35: case 0x3c: case 0x3d: {
        const bool word=(opcode&1)!=0;
        const unsigned immediate=word?fetch16():fetch8();
        const unsigned lhs=word?regs_[0]:getReg8(0);
        const unsigned operation=(opcode>>3)&7;
        const unsigned value=alu(operation,lhs,immediate,word?16:8);
        if(operation!=7) {
            if(word)regs_[0]=WORD(value);
            else setReg8(0,BYTE(value));
        }
        break;
    }
    case 0x27: case 0x2f: { // DAA/DAS: decimal adjust AL
        const unsigned original=getReg8(0);
        const bool oldAf=(flags_&AF)!=0, oldCf=(flags_&CF)!=0;
        const bool subtract=opcode==0x2f;
        const bool adjustLow=(original&15)>9 || oldAf;
        unsigned result=original;
        if(adjustLow)result=subtract?(result-6u)&255u:(result+6u)&255u;
        // Intel's 8086 DAA/DAS high-digit adjustment is based on
        // the original AL, not the value after the low-digit correction.
        // Original 8088 DAA/DAS microcode tests the pre-adjust AL
        // against 9Fh; values 9Ah..9Fh must not force a high adjust.
        const bool adjustHigh=original>0x9f || oldCf;
        if(adjustHigh)result=subtract?(result-0x60u)&255u:(result+0x60u)&255u;
        flags_=WORD(flags_&~(CF|AF|SF|ZF|PF));
        if(adjustLow)flags_|=AF;
        if(adjustHigh)flags_|=CF;
        if(result&0x80)flags_|=SF;
        if(result==0)flags_|=ZF;
        if(parityEven(BYTE(result)))flags_|=PF;
        setReg8(0,BYTE(result));
        break;
    }
    case 0x37: case 0x3f: { // AAA/AAS: unpacked decimal correction
        const bool adjust=(getReg8(0)&15)>9 || (flags_&AF);
        if(adjust) {
            // AL adjustment and AH increment/decrement are separate
            // byte operations. A 16-bit AX addition double-counts a
            // carry from AL (e.g. AAA on AX=72FFh).
            const BYTE al=BYTE(getReg8(0)+(opcode==0x37?6:-6));
            const BYTE ah=BYTE(getReg8(4)+(opcode==0x37?1:-1));
            regs_[0]=WORD((unsigned(ah)<<8)|unsigned(al));
            flags_|=WORD(AF|CF);
        } else flags_&=WORD(~(AF|CF));
        setReg8(0,BYTE(getReg8(0)&15));
        break;
    }
    case 0xd4: { // AAM imm8 (normally 0Ah); divisor zero faults
        const unsigned base=fetch8();
        if(base==0){interrupt(0);break;}
        const unsigned original=getReg8(0);
        regs_[0]=WORD(((original/base)<<8)|(original%base));
        flags_=WORD(flags_&~(SF|ZF|PF));
        if(getReg8(0)&0x80)flags_|=SF;
        if(getReg8(0)==0)flags_|=ZF;
        if(parityEven(getReg8(0)))flags_|=PF;
        break;
    }
    case 0xd5: { // AAD imm8 (normally 0Ah)
        const unsigned encodedBase=fetch8();
        // NEC V20 uses decimal radix 10 for AAD irrespective of the
        // encoded immediate; 8088 uses the immediate as radix.
        const unsigned base=variant_==CpuType::NECV20?10u:encodedBase;
        const unsigned result=(getReg8(4)*base+getReg8(0))&255u;
        regs_[0]=WORD(result); // AH = 0
        flags_=WORD(flags_&~(SF|ZF|PF));
        if(result&0x80)flags_|=SF;
        if(result==0)flags_|=ZF;
        if(parityEven(BYTE(result)))flags_|=PF;
        break;
    }
    case 0x8f: { // POP r/m16 (group /0)
        const auto op=decodeModRm();
        if(op.reg!=0)return guestFault("invalid 8F opcode");
        // Decode effective address before popping. SP then advances before
        // writing; POP [SP] is not an 8086 addressing form.
        write16(op,pop16());
        break;
    }
    case 0x9a: { // CALL ptr16:16, immediate offset followed by segment
        const WORD offset=fetch16();
        const WORD segment=fetch16();
        const WORD returnCs=segments_[1],returnIp=ip_;
        push16(returnCs);
        push16(returnIp);
        
        segments_[1]=segment;
        ip_=offset;
        break;
    }
    case 0x9b: break; // WAIT: no 8087 or TEST pin in this CPU-card model
    case 0xcc: interrupt(3);break; // INT3
    case 0xce:
        if(flags_&OF) {
            interrupt(4);
            if(variant_==CpuType::I8088)lastCycles_=73+2*prefixCount;
        } else lastCycles_=(variant_==CpuType::I8088?4u:3u)+2*prefixCount;
        break; // INTO
    case 0x98: // CBW: sign-extend AL into AX (FLAGS unchanged)
        regs_[0]=WORD(static_cast<std::int16_t>(static_cast<std::int8_t>(BYTE(regs_[0]))));
        break;
    case 0x99: // CWD: sign-extend AX into DX:AX
        regs_[2]=(regs_[0]&0x8000)?0xffff:0;
        break;
    case 0xf8: flags_&=WORD(~0x0001);break; // CLC
    case 0xf9: flags_|=0x0001;break; // STC
    case 0xf5: flags_^=0x0001;break; // CMC
    case 0x9e: { // SAHF: AH -> SF,ZF,AF,PF,CF
        constexpr WORD mask=0x00d5;
        flags_=WORD((flags_&~mask)|(regs_[0]>>8&mask)|0x0002);
        break;
    }
    case 0x9f: // LAHF: SF,ZF,AF,PF,CF and reserved bit 1 -> AH
        setReg8(4,BYTE(flags_));
        break;
    case 0xe0: case 0xe1: case 0xe2: { // LOOPNE, LOOPE, LOOP
        const auto displacement=static_cast<std::int8_t>(fetch8());
        regs_[1]=WORD(regs_[1]-1);
        const bool zf=(flags_&0x0040)!=0;
        const bool taken=regs_[1]!=0 && (opcode==0xe2 || (opcode==0xe1?zf:!zf));
        if(taken) {
            
            ip_=WORD(ip_+displacement);
        }
        if(variant_==CpuType::I8088)
            lastCycles_=2*prefixCount+(opcode==0xe2
                ? (taken?17u:5u) : (taken?18u:6u));
        else lastCycles_=2*prefixCount+(opcode==0xe2
            ? (taken?13u:5u) : (taken?14u:5u));
        break;
    }
    case 0xe3: { // JCXZ, no decrement
        const auto displacement=static_cast<std::int8_t>(fetch8());
        const bool taken=regs_[1]==0;
        if(taken) {
            
            ip_=WORD(ip_+displacement);
        }
        if(variant_==CpuType::I8088)
            lastCycles_=2*prefixCount+(taken?18u:6u);
        else lastCycles_=2*prefixCount+(taken?13u:5u);
        break;
    }
    case 0xd0: case 0xd1: case 0xd2: case 0xd3: {
        // Group 2: /0..7 ROL/ROR/RCL/RCR/SHL/SHR/SAL/SAR.
        const auto op=decodeModRm();
        const unsigned bits=(opcode&1)?16u:8u;
        const unsigned count=(opcode&2)?getReg8(1):1u; // CL or implicit 1
        timingShiftCount_=count;
        if(count!=0) {
            const unsigned value=shiftRotate(op.reg,readOperand(op,bits),bits,count);
            writeOperand(op,bits,value);
        }
        break;
    }
    case 0xf6: case 0xf7: {
        // Group 3, width selected by opcode bit 0.
        const auto op=decodeModRm();
        const unsigned bits=(opcode&1)?16u:8u;
        const unsigned mask=bits==8?0xffu:0xffffu;
        const unsigned operand=readOperand(op,bits);
        switch(op.reg) {
        case 0: case 1: { // TEST (8086 also aliases /1)
            const unsigned immediate=bits==8?fetch8():fetch16();
            setLogicFlags(operand&immediate,bits);
            break;
        }
        case 2: writeOperand(op,bits,(~operand)&mask);break; // NOT
        case 3: { // NEG: zero minus operand
            const unsigned result=(-operand)&mask;
            setArithmeticFlags(0,operand,result,bits,true);
            writeOperand(op,bits,result);
            break;
        }
        case 4: { // MUL: unsigned
            if(variant_==CpuType::I8088) {
                // CORX in the original 8086/8088 microcode performs one
                // conditional add per multiplier bit. The short branch
                // is one clock slower when the add is performed. The
                // published register timings span 70-77 / 118-133.
                // This is a bounded microcode-derived approximation:
                // exact instruction boundary and queue interaction
                // still require hardware trace validation.
                const unsigned multiplier=bits==8?getReg8(0):regs_[0];
                const unsigned variableMask=bits==8?0x7fu:0x7fffu;
                unsigned testedBits=multiplier&variableMask;
                unsigned additions=0;
                while(testedBits) {
                    additions+=testedBits&1u;
                    testedBits>>=1;
                }
                timingMultiplyCycles_=(bits==8?70u:118u)+additions;
            }
            if(bits==8) {
                const unsigned product=getReg8(0)*operand;
                regs_[0]=WORD(product);
                flags_=WORD((flags_&~(CF|OF))|((product>0xff)?(CF|OF):0));
            } else {
                const std::uint32_t product=std::uint32_t(regs_[0])*operand;
                regs_[0]=WORD(product);
                regs_[2]=WORD(product>>16);
                flags_=WORD((flags_&~(CF|OF))|((regs_[2]!=0)?(CF|OF):0));
            }
            break;
        }
        case 5: { // IMUL: signed
            if(variant_==CpuType::I8088) {
                // PREIMUL takes the absolute values of both signed
                // operands before invoking the shared CORX loop.
                // Account for conditional adds and sign corrections.
                // Bounded timing estimate, NOT an exact microcode trace.
                const int ax=bits==8
                    ? int(static_cast<std::int8_t>(getReg8(0)))
                    : int(static_cast<std::int16_t>(regs_[0]));
                const int source=bits==8
                    ? int(static_cast<std::int8_t>(BYTE(operand)))
                    : int(static_cast<std::int16_t>(WORD(operand)));
                unsigned magnitude=unsigned(ax<0?-ax:ax);
                const unsigned mask=bits==8?0x7fu:0x7fffu;
                unsigned tested=magnitude&mask;
                unsigned additions=0;
                while(tested){additions+=tested&1u;tested>>=1;}
                const unsigned signCost=(ax<0?3u:0u)
                    +(source<0?3u:0u)+((ax<0)!=(source<0)?3u:0u);
                timingSignedMultiplyCycles_=(bits==8?80u:128u)
                    +additions+signCost;
            }
            if(bits==8) {
                const int product=int(static_cast<std::int8_t>(getReg8(0)))*
                                  int(static_cast<std::int8_t>(BYTE(operand)));
                regs_[0]=WORD(product);
                const bool overflow=product < -128 || product > 127;
                flags_=WORD((flags_&~(CF|OF))|(overflow?(CF|OF):0));
            } else {
                const std::int32_t product=
                    std::int32_t(static_cast<std::int16_t>(regs_[0]))*
                    std::int32_t(static_cast<std::int16_t>(WORD(operand)));
                regs_[0]=WORD(product);
                regs_[2]=WORD(std::uint32_t(product)>>16);
                const bool overflow=product < -32768 || product > 32767;
                flags_=WORD((flags_&~(CF|OF))|(overflow?(CF|OF):0));
            }
            break;
        }
        case 6: { // DIV
            if(operand==0){interrupt(0);break;}
            if(bits==8) {
                const unsigned quotient=regs_[0]/operand;
                if(quotient>0xff){interrupt(0);break;}
                const unsigned remainder=regs_[0]%operand;
                if(variant_==CpuType::I8088) {
                    unsigned q=quotient,ones=0;
                    while(q){ones+=q&1u;q>>=1;}
                    timingDivideCycles_=80u+ones;
                }
                regs_[0]=WORD((remainder<<8)|quotient);
            } else {
                const std::uint32_t dividend=(std::uint32_t(regs_[2])<<16)|regs_[0];
                const std::uint32_t quotient=dividend/operand;
                if(quotient>0xffff){interrupt(0);break;}
                if(variant_==CpuType::I8088) {
                    unsigned q=quotient,ones=0;
                    while(q){ones+=q&1u;q>>=1;}
                    timingDivideCycles_=144u+ones;
                }
                regs_[0]=WORD(quotient);
                regs_[2]=WORD(dividend%operand);
            }
            break;
        }
        case 7: { // IDIV; INT 0 on zero divisor or quotient overflow
            if(operand==0){interrupt(0);break;}
            if(bits==8) {
                const int dividend=static_cast<std::int16_t>(regs_[0]);
                const int divisor=static_cast<std::int8_t>(BYTE(operand));
                const int rawQuotient=dividend/divisor;
                const int quotient=variant_==CpuType::I8088 && repeat
                    ? -rawQuotient : rawQuotient;
                // Intel 8088 raises INT 0 for -128 (not just values
                // outside signed 8-bit range). Later CPUs allow -128.
                const int minimum=variant_==CpuType::I8088?-127:-128;
                if(quotient < minimum || quotient > 127){interrupt(0);break;}
                const int remainder=dividend%divisor;
                if(variant_==CpuType::I8088) {
                    unsigned q=unsigned(quotient<0?-quotient:quotient);
                    unsigned ones=0;
                    while(q){ones+=q&1u;q>>=1;}
                    const unsigned signCost=(dividend<0?2u:0u)
                        +(divisor<0?1u:0u);
                    timingDivideCycles_=101u+ones+signCost;
                }
                regs_[0]=WORD((unsigned(BYTE(remainder))<<8)|BYTE(quotient));
            } else {
                const std::uint32_t raw=(std::uint32_t(regs_[2])<<16)|regs_[0];
                const std::int64_t dividend=static_cast<std::int32_t>(raw);
                const std::int64_t divisor=static_cast<std::int16_t>(WORD(operand));
                const std::int64_t rawQuotient=dividend/divisor;
                const std::int64_t quotient=variant_==CpuType::I8088 && repeat
                    ? -rawQuotient : rawQuotient;
                // The original 8088 also faults at the minimum
                // signed 16-bit quotient (-32768).
                const std::int64_t minimum=variant_==CpuType::I8088?-32767:-32768;
                if(quotient < minimum || quotient > 32767){interrupt(0);break;}
                if(variant_==CpuType::I8088) {
                    unsigned q=unsigned(quotient<0?-quotient:quotient);
                    unsigned ones=0;
                    while(q){ones+=q&1u;q>>=1;}
                    const unsigned signCost=(dividend<0?2u:0u)
                        +(divisor<0?1u:0u);
                    timingDivideCycles_=165u+ones+signCost;
                }
                regs_[0]=WORD(quotient);
                regs_[2]=WORD(dividend%divisor);
            }
            break;
        }
        }
        break;
    }
    case 0xff: {
        // Group 5: /0 INC /1 DEC /2 near CALL /3 far CALL,
        //          /4 near JMP /5 far JMP /6 PUSH.
        const auto op=decodeModRm();
        // Intel 8088 and NEC V20 both decode FF /7 as a PUSH r/m16
        // alias of FF /6 (confirmed by the hardware reference suites).
        if(op.reg==0 || op.reg==1) {
            writeOperand(op,16,incDec(readOperand(op,16),16,op.reg==1));
        } else if(op.reg==3 || op.reg==5) {
            if(op.registerOperand)return guestFault("far indirect pointer requires memory");
            const WORD offset=read16(op);
            const WORD segment=WORD(readData8(physical(segments_[op.segment],WORD(op.offset+2))) |
                (WORD(readData8(physical(segments_[op.segment],WORD(op.offset+3))))<<8));
            if(op.reg==3) {
                const WORD returnCs=segments_[1],returnIp=ip_;
                push16(returnCs);
                push16(returnIp);
            }
            
            segments_[1]=segment;
            ip_=offset;
        } else {
            const WORD target=read16(op);
            if(op.reg==2) {
                push16(ip_);
                
                ip_=target;
            } else if(op.reg==4) {
                
                ip_=target;
            } else { // /6 PUSH r/m16
                // FF /6 with a register SP operand follows PUSH SP (54h)
                // on 8088; memory operands push their read value.
                push16(op.registerOperand && op.index==4
                    ? WORD(regs_[4]-2) : target);
            }
        }
        break;
    }
    case 0xfe: {
        const auto op=decodeModRm();
        if(op.reg>1)return guestFault("invalid FE opcode");
        writeOperand(op,8,incDec(readOperand(op,8),8,op.reg==1));
        break;
    }
    case 0x80: case 0x81: case 0x82: case 0x83: {
        const auto op=decodeModRm();
        const unsigned bits=(opcode==0x81 || opcode==0x83)?16u:8u;
        const unsigned immediate=opcode==0x81 ? fetch16() :
            opcode==0x83 ? WORD(static_cast<std::int8_t>(fetch8())) : fetch8();
        const unsigned result=alu(op.reg,readOperand(op,bits),immediate,bits);
        if(op.reg!=7)writeOperand(op,bits,result);
        break;
    }
    case 0xa0: { // MOV AL,moffs8 (DS)
        const WORD off=fetch16();
        setReg8(0,readData8(physical(segments_[segmentOverride_>=0?unsigned(segmentOverride_):3u],off)));
        break;
    }
    case 0xa1: { // MOV AX,moffs16
        const WORD off=fetch16();
        const BYTE lo=readData8(physical(segments_[segmentOverride_>=0?unsigned(segmentOverride_):3u],off));
        const BYTE hi=readData8(physical(segments_[segmentOverride_>=0?unsigned(segmentOverride_):3u],WORD(off+1)));
        regs_[0]=WORD(lo|(WORD(hi)<<8));
        break;
    }
    case 0xa2: { // MOV moffs8,AL
        const WORD off=fetch16();
        writeData8(physical(segments_[segmentOverride_>=0?unsigned(segmentOverride_):3u],off),getReg8(0));
        break;
    }
    case 0xa3: { // MOV moffs16,AX
        const WORD off=fetch16();
        writeData8(physical(segments_[segmentOverride_>=0?unsigned(segmentOverride_):3u],off),BYTE(regs_[0]));
        writeData8(physical(segments_[segmentOverride_>=0?unsigned(segmentOverride_):3u],WORD(off+1)),BYTE(regs_[0]>>8));
        break;
    }
    case 0xc4: case 0xc5: { // LES/LDS r16,m16:16
        const auto op=decodeModRm();
        if(op.registerOperand)return guestFault("LDS/LES requires memory pointer");
        const WORD off=read16(op);
        const WORD segOff=WORD(op.offset+2);
        const WORD segment=WORD(readData8(physical(segments_[op.segment],segOff)) |
            (WORD(readData8(physical(segments_[op.segment],WORD(segOff+1))))<<8));
        regs_[op.reg]=off;
        segments_[opcode==0xc4?0:3]=segment;
        break;
    }
    case 0xd7: { // XLAT: AL = byte at DS:[BX+AL], source segment overridable
        const WORD off=WORD(regs_[3]+getReg8(0));
        const unsigned seg=segmentOverride_>=0?unsigned(segmentOverride_):3u;
        setReg8(0,readData8(physical(segments_[seg],off)));
        break;
    }
    case 0x8d: { // LEA r16,m - register operand is invalid
        const auto op=decodeModRm();
        if(op.registerOperand)return guestFault("invalid LEA register operand");
        regs_[op.reg]=op.offset;
        break;
    }
    case 0x84: case 0x85: { // TEST r/m,reg - flags only
        const auto op=decodeModRm();
        const unsigned result=opcode==0x84
            ? (read8(op)&getReg8(op.reg))
            : (read16(op)&regs_[op.reg]);
        setLogicFlags(result,opcode==0x84?8:16);
        break;
    }
    case 0xa8: setLogicFlags(getReg8(0)&fetch8(),8);break; // TEST AL,imm8
    case 0xa9: setLogicFlags(regs_[0]&fetch16(),16);break; // TEST AX,imm16
    case 0x86: case 0x87: { // XCHG r/m,reg
        const auto op=decodeModRm();
        // Exact unprefixed 87 DB / 87 D2: XCHG BX,BX / XCHG DX,DX.
        // Both instructions still execute normally. Only a consecutive
        // pair with interrupts enabled can request a host-side yield.
        if(opcode==0x87 && prefixCount==0 && op.registerOperand &&
           (flags_&0x0300)==0x0200 && !inhibited) {
            idleHintPrefix_=op.reg==3 && op.index==3;
            idleHint_=idlePrefix && op.reg==2 && op.index==2;
        }
        if(opcode==0x86) {
            const BYTE old=read8(op);
            write8(op,getReg8(op.reg));
            setReg8(op.reg,old);
        } else {
            const WORD old=read16(op);
            write16(op,regs_[op.reg]);
            regs_[op.reg]=old;
        }
        break;
    }
    case 0x88: {auto op=decodeModRm();write8(op,getReg8(op.reg));break;} // MOV r/m8,r8
    case 0x89: {auto op=decodeModRm();write16(op,regs_[op.reg]);break;} // MOV r/m16,r16
    case 0x8a: {auto op=decodeModRm();setReg8(op.reg,read8(op));break;} // MOV r8,r/m8
    case 0x8b: {auto op=decodeModRm();regs_[op.reg]=read16(op);break;} // MOV r16,r/m16
    case 0xc6: { // MOV r/m8,imm8; 8088 ignores the ModR/M.reg extension
        const auto op=decodeModRm();
        // Intel 8088 and NEC V20 both ignore the extension field for
        // MOV immediate, including the /1../7 alias encodings.
        write8(op,fetch8());
        break;
    }
    case 0xc7: { // MOV r/m16,imm16; /1../7 are 8088 undocumented aliases
        const auto op=decodeModRm();
        // See C6h: the V20 also accepts all ModR/M.reg encodings.
        write16(op,fetch16());
        break;
    }
    case 0x8c: { // MOV r/m16,Sreg
        const auto op=decodeModRm();
        // 8086/8088 decodes only the low two bits of ModR/M.reg.
        // /4../7 are aliases of ES/CS/SS/DS (/0../3).
        write16(op,segments_[op.reg&3u]);
        break;
    }
    case 0x8e: { // MOV Sreg,r/m16
        const auto op=decodeModRm();
        const unsigned segment=op.reg&3u;
        // Original 8088 also permits MOV CS,r/m16, unlike later x86 CPUs.
        const WORD value=read16(op);
        segments_[segment]=value;
        if(segment==2)irqInhibit_=1;
        break;
    }
    // 8088 I/O instructions: immediate ports are zero-extended to 16 bits.
    // Word accesses use two successive byte ports (including FFFF->0000).
    case 0xe4: setReg8(0,readPort8(fetch8()));break; // IN AL,imm8
    case 0xe5: { // IN AX,imm8
        const WORD port=fetch8();
        regs_[0]=WORD(readPort8(port) |
                      (WORD(readPort8(WORD(port+1)))<<8));
        break;
    }
    case 0xec: setReg8(0,readPort8(regs_[2]));break; // IN AL,DX
    case 0xed: { // IN AX,DX
        const WORD port=regs_[2];
        regs_[0]=WORD(readPort8(port) |
                      (WORD(readPort8(WORD(port+1)))<<8));
        break;
    }
    case 0xe6: { // OUT imm8,AL
        const WORD port=fetch8();
        writePort8(port,getReg8(0));
        break;
    }
    case 0xe7: { // OUT imm8,AX
        const WORD port=fetch8();
        writePort8(port,BYTE(regs_[0]));
        writePort8(WORD(port+1),BYTE(regs_[0]>>8));
        break;
    }
    case 0xee: writePort8(regs_[2],getReg8(0));break; // OUT DX,AL
    case 0xef: { // OUT DX,AX
        const WORD port=regs_[2];
        writePort8(port,BYTE(regs_[0]));
        writePort8(WORD(port+1),BYTE(regs_[0]>>8));
        break;
    }
    // Intel 8088 register-only flag instructions: CLC/STC/CMC are
    // 2 clocks; CLI/STI/CLD/STD are also 2. No prefix surcharge
    // is modeled, and V20 timing must be characterized separately.
    case 0xd6: // Intel 8088 undocumented SALC: AL=CF ? FFh : 00h
        if(variant_!=CpuType::I8088)
            return guestFault("SALC requires Intel 8088");
        setReg8(0,(flags_&CF)?0xff:0x00); // FLAGS are unchanged
        lastCycles_=2+2*prefixCount;
        break;
    case 0x90: // NOP
        break;
    case 0xf4: // HLT
        halted_=true;
        break;
    case 0xfa: flags_ &= WORD(~0x0200);break; // CLI
    case 0xfb: flags_ |= 0x0200;irqInhibit_=1;break; // STI
    case 0xfc: flags_ &= WORD(~0x0400);break; // CLD
    case 0xfd: flags_ |= 0x0400;break; // STD
    case 0xea: { // JMP far ptr16:16
        const WORD off=fetch16(),seg=fetch16();
        
        ip_=off;segments_[1]=seg;
        break;
    }
    case 0xeb: { // JMP rel8
        const auto disp=static_cast<std::int8_t>(fetch8());
         // Even JMP +0 discards prefetched bytes.
        ip_=WORD(ip_+disp);
        break;
    }
    case 0xe9: { // JMP rel16
        const WORD disp=fetch16();
        
        ip_=WORD(ip_+disp);
        break;
    }
    case 0xcd: interrupt(fetch8());break; // INT imm8
    case 0xcf: // IRET
        
        ip_=pop16();
        segments_[1]=pop16();
        flags_=WORD(pop16()|0x0002);
        if(!(interruptModeDepth_==0)) {
            if(interruptModeStack_[interruptModeDepth_-1]==ModeFrame::Brkem)
                return guestFault("IRET cannot unwind BRKEM frame");
            emulation8080_=interruptModeStack_[interruptModeDepth_-1]==ModeFrame::EmulationInterrupt;
            --interruptModeDepth_;
        }
        break;
    case 0x9c: push16(flags_);break; // PUSHF
    case 0x9d: flags_=WORD(pop16()|0x0002);break; // POPF
    case 0xe8: { // CALL rel16
        const WORD offset=fetch16();
        push16(ip_);
        
        ip_=WORD(ip_+offset);
        if(variant_==CpuType::I8088)lastCycles_=2*prefixCount+23;
        break;
    }
    case 0xc1: // V20 Group 2 imm8 word; Intel 8088 alias of RET near
        if(variant_==CpuType::NECV20) {
            const auto op=decodeModRm();
            const unsigned count=fetch8();
            timingShiftCount_=count;
            if(count!=0)
                writeOperand(op,16,shiftRotate(op.reg,readOperand(op,16),16,count));
            break;
        }
        [[fallthrough]];
    case 0xc3: ip_=pop16();break; // RET near
    case 0xcb: ip_=pop16();segments_[1]=pop16();break; // RET far
    case 0xc0: // V20 Group 2 imm8 byte; Intel 8088 alias of RET imm16
        if(variant_==CpuType::NECV20) {
            const auto op=decodeModRm();
            const unsigned count=fetch8();
            timingShiftCount_=count;
            if(count!=0)
                writeOperand(op,8,shiftRotate(op.reg,readOperand(op,8),8,count));
            break;
        }
        [[fallthrough]];
    case 0xc2: { const WORD adjustment=fetch16(); ip_=pop16();regs_[4]=WORD(regs_[4]+adjustment);break; }
    case 0xca: { const WORD adjustment=fetch16(); ip_=pop16();segments_[1]=pop16();regs_[4]=WORD(regs_[4]+adjustment);break; }
    case 0x0f: { // POP CS on 8088; V20 bit manipulation escape
        if(variant_==CpuType::I8088) {
            
            segments_[1]=pop16();
            break;
        }
        const BYTE ext=fetch8();
        if(ext==0xff) { // BRKEM imm8: INT-style transfer into 8080 mode
            const BYTE vector=fetch8();
            interrupt(vector);
            if(fault_)return;
            interruptModeStack_[interruptModeDepth_-1]=ModeFrame::Brkem;
            emulation8080_=true;
            break;
        }
        if(ext==0x31 || ext==0x33 || ext==0x39 || ext==0x3b) {
            // NEC V20 INS/EXT. The ModR/M byte encodes 8-bit registers,
            // not a memory effective address: r/m selects the start bit
            // register, reg selects the bit length register (/0 for imm4).
            const BYTE spec=fetch8();
            if((spec&0xc0)!=0xc0)
                return guestFault("NEC INS/EXT requires register operands");
            const unsigned startReg=spec&7u;
            const unsigned lengthReg=(spec>>3)&7u;
            const bool immediate=(ext&8u)!=0;
            // The immediate form ignores ModR/M.reg; real V20 test
            // encodings use all eight values, not solely /0.
            const unsigned count=((immediate?fetch8():getReg8(lengthReg))&15u)+1u;
            const unsigned start=getReg8(startReg)&15u;
            const bool insert=(ext==0x31 || ext==0x39);
            const WORD seg=segments_[insert ? 0u :
                (segmentOverride_>=0 ? unsigned(segmentOverride_) : 3u)];
            const WORD origin=regs_[insert ? 7u : 6u];
            const unsigned end=start+count;
            // INS updates the bit-index register before sampling AX.
            // When the index lives in AL or AH this ordering changes
            // the bits inserted into ES:DI (verified against V20 tests).
            if(insert)setReg8(startReg,BYTE(end&15u));
            unsigned value=insert ? regs_[0] : 0u;
            for(unsigned bit=0;bit<count;++bit) {
                const unsigned position=start+bit;
                const WORD offset=WORD(origin+position/8u);
                const auto address=physical(seg,offset);
                const unsigned mask=1u<<(position&7u);
                const BYTE current=readData8(address);
                if(insert) {
                    const BYTE changed=(value&(1u<<bit))
                        ? BYTE(current|mask) : BYTE(current&~mask);
                    writeData8(address,changed);
                } else if(current&mask) {
                    value|=1u<<bit;
                }
            }
            if(!insert)regs_[0]=WORD(value);
            // Bit offsets 0..15 span one 16-bit word. Advance the
            // byte index by two only after crossing a word boundary,
            // keeping the four-bit bit position for the next field.
            regs_[insert ? 7u : 6u]=WORD(origin+2u*(end/16u));
            if(!insert)setReg8(startReg,BYTE(end&15u));
            // FLAGS are unaffected by INS/EXT.
            break;
        }
        if(ext==0x20 || ext==0x22 || ext==0x26) {
            // NEC V20 packed-BCD string operations: ADD4S, SUB4S, CMP4S.
            // CL counts digits, not bytes. SI, DI and CL do not change.
            // The source segment can be overridden, the destination stays ES.
            const unsigned digits=getReg8(1);
            const unsigned bytes=(digits+1u)/2u;
            const WORD sourceSegment=segments_[segmentOverride_>=0
                ? unsigned(segmentOverride_) : 3u];
            const WORD targetSegment=segments_[0];
            bool carry=false;
            bool auxCarry=false;
            bool zeroFlag=false;
            for(unsigned index=0;index<bytes;++index) {
                const WORD sourceOffset=WORD(regs_[6]+index);
                const WORD targetOffset=WORD(regs_[7]+index);
                const BYTE src=readData8(physical(sourceSegment,sourceOffset));
                const BYTE dst=readData8(physical(targetSegment,targetOffset));
                // Hardware performs a binary ADC/SBB followed by a
                // decimal-adjust (DAA/DAS). Independent base-ten
                // nibble arithmetic gives different answers for the
                // arbitrary (non-BCD) bytes in the reference suite.
                const bool subtract=ext!=0x20;
                const unsigned rawWide=subtract
                    ? (unsigned(dst)-unsigned(src)-unsigned(carry))
                    : (unsigned(dst)+unsigned(src)+unsigned(carry));
                const BYTE raw=BYTE(rawWide);
                const bool binaryCarry=subtract
                    ? (unsigned(dst)<unsigned(src)+unsigned(carry))
                    : (rawWide>0xffu);
                const bool binaryAux=subtract
                    ? ((unsigned(dst)&15u)<((unsigned(src)&15u)+unsigned(carry)))
                    : (((unsigned(dst)&15u)+(unsigned(src)&15u)+unsigned(carry))>15u);
                // NEC's decimal adjust threshold changes when AF was
                // set by the underlying binary operation.
                const unsigned threshold=binaryAux?0x9fu:0x99u;
                const bool adjustLow=(raw&15u)>9u || binaryAux;
                const bool adjustHigh=raw>threshold || binaryCarry;
                BYTE adjusted=raw;
                if(adjustLow)
                    adjusted=BYTE(subtract?unsigned(adjusted)-6u
                                          :unsigned(adjusted)+6u);
                if(adjustHigh)
                    adjusted=BYTE(subtract?unsigned(adjusted)-0x60u
                                          :unsigned(adjusted)+0x60u);
                // The V20 updates ZF from the binary ADD result
                // before decimal adjustment; SUB4S/CMP4S clear it.
                zeroFlag=ext==0x20 && raw==0 && !binaryCarry;
                carry=adjustHigh;
                auxCarry=adjustLow;
                if(ext!=0x26)
                    writeData8(physical(targetSegment,targetOffset),adjusted);
            }
            if(bytes!=0) {
                // V20 instruction flags: decimal carry and the last
                // iteration's zero result are observable. Other status
                // flags are undefined and masked by test metadata.
                flags_=WORD(flags_&~(CF|ZF|AF));
                if(carry)flags_|=CF;
                if(zeroFlag)flags_|=ZF;
                if(auxCarry)flags_|=AF;
            }
            // NEC Table 2-8: ADD4S/SUB4S/CMP4S = 19*m + 7,
            // where m is the byte count (digits rounded up / 2).
            lastCycles_=2u*prefixCount+19u*bytes+7u;
            break;
        }
        if(ext==0x28 || ext==0x2a) { // NEC ROL4 / ROR4, r/m8
            const auto operand=decodeModRm();
            // The V20 ignores ModR/M.reg for ROL4/ROR4. The test suite
            // exercises all eight extension encodings.
            const BYTE oldValue=read8(operand);
            const BYTE al=getReg8(0);
            const BYTE low=BYTE(al&0x0f);
            const BYTE newValue=ext==0x28
                ? BYTE((unsigned(oldValue)<<4)|low)
                : BYTE((unsigned(low)<<4)|(oldValue>>4));
            const BYTE newLow=ext==0x28 ? BYTE(oldValue>>4)
                                          : BYTE(oldValue&0x0f);
            // If the operand is AL itself, the destination write changes
            // AL's upper nibble too. Do not restore the original upper
            // nibble afterward: that discards the just-written result.
            // For other operands the V20 upper AL nibble is unspecified;
            // retain its prior value as before.
            write8(operand,newValue);
            const BYTE upper=operand.registerOperand && operand.index==0
                ? BYTE(newValue&0xf0) : BYTE(al&0xf0);
            setReg8(0,BYTE(upper|newLow));
            // Neither operation modifies FLAGS.
            // Reference V20 clocks include the complete r/m transfer.
            lastCycles_=2u*prefixCount+(ext==0x28
                ? (operand.registerOperand?13u:28u)
                : (operand.registerOperand?17u:32u));
            // Prevent the generic V20 memory adjustment from
            // double-counting the operand transfer.
            timingModRmMemory_=false;
            break;
        }
        if(ext<0x10 || ext>0x1f)
            return guestFault("NEC V20 extended opcode not implemented");
        const unsigned operation=(ext>>1)&3; // TEST1, CLR1, SET1, NOT1
        const unsigned bits=(ext&1)?16u:8u;
        const auto operand=decodeModRm();
        // The V20 bit-operation decoder ignores the ModR/M.reg field.
        // The hardware-generated tests include /1../7 encodings.
        const unsigned bitIndex=((ext&8)?fetch8():getReg8(1))&(bits-1);
        const unsigned bitMask=1u<<bitIndex;
        const unsigned value=readOperand(operand,bits);
        if(operation==0) {
            if(ext&8u) {
                // TEST1 with an immediate computes the status flags
                // of a masked logical value; unlike CL-form TEST1,
                // the reference suite defines SF/PF (AF undefined).
                setLogicFlags(value&bitMask,bits);
            } else {
                // TEST1,CL defines CF/OF/ZF only.
                flags_&=WORD(~(CF|OF|ZF));
                if((value&bitMask)==0)flags_|=ZF;
            }
        } else {
            const unsigned updated=operation==1 ? (value&~bitMask)
                : operation==2 ? (value|bitMask) : (value^bitMask);
            writeOperand(operand,bits,updated);
        }
        // NEC Table 2-8: the four bit operations have different
        // execution times, including TEST1 (read-only).
        // Each pair is [CL form, immediate form].
        static constexpr unsigned regCl[4]={3,5,4,4};
        static constexpr unsigned regImm[4]={4,6,5,5};
        static constexpr unsigned byteCl[4]={8,14,13,13};
        static constexpr unsigned byteImm[4]={9,15,14,14};
        static constexpr unsigned wordCl[4]={12,22,21,21};
        static constexpr unsigned wordImm[4]={13,23,22,22};
        const bool immediate=(ext&8u)!=0;
        lastCycles_=2u*prefixCount+
            (operand.registerOperand
                ? (immediate?regImm[operation]:regCl[operation])
                : (bits==16
                    ? (immediate?wordImm[operation]:wordCl[operation])
                    : (immediate?byteImm[operation]:byteCl[operation])));
        timingModRmMemory_=false;
        break;
    }
    case 0xd8: case 0xd9: case 0xda: case 0xdb:
    case 0xdc: case 0xdd: case 0xde: case 0xdf: {
        // ESC is an 8087 coprocessor opcode. Consume ModR/M and any
        // displacement, but with no 8087 attached do not access operands.
        // Decode only: the future 8087 adapter will need the full operation.
        (void)decodeModRm();
        break;
    }
    case 0x60: { // NEC V20: PUSHA (80186-compatible)
        if(variant_!=CpuType::NECV20)
            return guestFault("opcode requires NEC V20");
        const WORD originalSp=regs_[4];
        for(unsigned index=0;index<8;++index)
            push16(index==4?originalSp:regs_[index]);
        break;
    }
    case 0x61: { // NEC V20: POPA; discard saved SP
        if(variant_!=CpuType::NECV20)
            return guestFault("opcode requires NEC V20");
        for(int index=7;index>=0;--index) {
            const WORD value=pop16();
            if(index!=4)regs_[unsigned(index)]=value;
        }
        break;
    }
    case 0x62: { // V20 BOUND
        if(variant_!=CpuType::NECV20)
            return guestFault("opcode requires NEC V20");
        const auto op=decodeModRm();
        if(op.registerOperand)
            return guestFault("V20 BOUND requires a memory operand");
        // Signed 16-bit index in ModR/M.reg, with inclusive lower
        // and upper signed bounds in two consecutive memory words.
        const auto index=static_cast<std::int16_t>(regs_[op.reg]);
        const auto lower=static_cast<std::int16_t>(read16(op));
        const WORD upperOffset=WORD(op.offset+2);
        const WORD upperValue=WORD(
            readData8(physical(segments_[op.segment],upperOffset)) |
            (WORD(readData8(physical(segments_[op.segment],
                                          WORD(upperOffset+1))))<<8));
        const auto upper=static_cast<std::int16_t>(upperValue);
        // V20 saves the post-instruction IP on a BOUND exception.
        if(index<lower || index>upper)interrupt(5);
        break;
    }
    case 0x63: { // V20 undocumented/undefined encoding
        if(variant_!=CpuType::NECV20)
            return guestFault("opcode requires NEC V20");
        // 63h consumes its ModR/M and displacement, but unlike 62h
        // does not perform the BOUND check or raise INT 5. The NEC
        // V20 hardware suite confirms that SP remains unchanged.
        (void)decodeModRm();
        break;
    }
    case 0x68: // NEC V20: PUSH imm16
        if(variant_!=CpuType::NECV20)
            return guestFault("opcode requires NEC V20");
        push16(fetch16());
        break;
    case 0x6a: // NEC V20: PUSH sign-extended imm8
        if(variant_!=CpuType::NECV20)
            return guestFault("opcode requires NEC V20");
        push16(WORD(static_cast<std::int8_t>(fetch8())));
        break;
    case 0x69: case 0x6b: { // NEC V20: signed IMUL r16,r/m16,imm
        if(variant_!=CpuType::NECV20)
            return guestFault("opcode requires NEC V20");
        const auto operand=decodeModRm();
        const std::int32_t source=static_cast<std::int16_t>(read16(operand));
        const std::int32_t immediate=opcode==0x69
            ? static_cast<std::int16_t>(fetch16())
            : static_cast<std::int8_t>(fetch8());
        const std::int32_t result=source*immediate;
        regs_[operand.reg]=WORD(result);
        const bool overflow=result<-32768 || result>32767;
        flags_=WORD(flags_&~(CF|OF));
        if(overflow)flags_|=WORD(CF|OF);
        break;
    }
    case 0xc8: { // 8088 alias of CAh (RETF imm16); NEC V20 ENTER
        if(variant_==CpuType::I8088) {
            const WORD adjustment=fetch16();
            
            ip_=pop16();
            segments_[1]=pop16();
            regs_[4]=WORD(regs_[4]+adjustment);
            break;
        }
        const WORD allocation=fetch16();
        const unsigned nesting=fetch8()&31u;
        push16(regs_[5]);
        const WORD frame=regs_[4];
        if(nesting>0) {
            WORD previous=regs_[5];
            for(unsigned i=1;i<nesting;++i) {
                previous=WORD(previous-2);
                const auto a=physical(segments_[2],previous);
                const WORD value=WORD(readData8(a)|
                    (WORD(readData8(physical(segments_[2],WORD(previous+1))))<<8));
                push16(value);
            }
            push16(frame);
        }
        regs_[5]=frame;
        regs_[4]=WORD(regs_[4]-allocation);
        break;
    }
    case 0xc9: // 8088 alias of CBh (RETF); NEC V20 LEAVE
        if(variant_==CpuType::I8088) {
            
            ip_=pop16();
            segments_[1]=pop16();
            break;
        }
        regs_[4]=regs_[5];
        regs_[5]=pop16();
        break;
    case 0x06: push16(segments_[0]);break; // PUSH ES
    case 0x0e: push16(segments_[1]);break; // PUSH CS
    case 0x16: push16(segments_[2]);break; // PUSH SS
    case 0x1e: push16(segments_[3]);break; // PUSH DS
    case 0x07: segments_[0]=pop16();break;
    case 0x17: segments_[2]=pop16();irqInhibit_=1;break;
    case 0x1f: segments_[3]=pop16();break;
    default:
        if(opcode<=0x3b && (opcode&7)<=3 && (opcode&4)==0) {
            executeAluModRm(opcode);
            break;
        }
        // Standard Jcc 70h..7Fh (8088 aliases are handled above).
        if(opcode>=0x70 && opcode<=0x7f) {
            const auto displacement=static_cast<std::int8_t>(fetch8());
            if(jumpCondition(opcode&15)) {
                
                ip_=WORD(ip_+displacement);
                lastCycles_+=variant_==CpuType::I8088?12:10;
            }
            break;
        }
        if(opcode>=0x40 && opcode<=0x4f) {
            const unsigned index=opcode&7;
            regs_[index]=WORD(incDec(regs_[index],16,(opcode&8)!=0));
            break;
        }
        if(opcode>=0x91 && opcode<=0x97) {
            const unsigned index=opcode-0x90;
            const WORD previous=regs_[0];
            regs_[0]=regs_[index];
            regs_[index]=previous;
            break;
        }
        if(opcode>=0x50 && opcode<=0x57) {
            const unsigned index=opcode-0x50;
            // PUSH SP (54h): retain the decremented-SP behavior for both models.
            push16(index==4 ? WORD(regs_[4]-2) : regs_[index]);
            break;
        }
        if(opcode>=0x58 && opcode<=0x5f) {regs_[opcode-0x58]=pop16();break;}
        if(opcode>=0xb0 && opcode<=0xb7) {
            const BYTE v=fetch8();
            const unsigned i=opcode-0xb0;
            WORD& reg=regs_[i&3];
            reg=i<4 ? WORD((reg&0xff00)|v) : WORD((reg&0x00ff)|(WORD(v)<<8));
            break;
        }
        if(opcode>=0xb8 && opcode<=0xbf) {
            regs_[opcode-0xb8]=fetch16(); // MOV r16,imm16
            break;
        }
        ip_=opAddress;
        return guestFault("8088 opcode not implemented");
    }
}
