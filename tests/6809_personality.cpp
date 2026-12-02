#include "Main6809Board.h"

namespace {

void prepare(Main6809Board& board, WORD pc)
{
    Main6809Board::BootRomImage bootRom{};
    bootRom[0x0ffe] = static_cast<BYTE>(pc >> 8);
    bootRom[0x0fff] = static_cast<BYTE>(pc);
    board.loadBootRom(bootRom);
    board.reset();

    // The illegal-opcode vector lives in fixed on-board RAM, not physical RAM.
    board.writeCpu(0xfff0, 0x40);
    board.writeCpu(0xfff1, 0x00);
}

bool ldqImmediate6309()
{
    Main6809Board board(CpuType::HD6309);
    prepare(board,0x1000);
    const BYTE code[]={0xcd,0x01,0x00,0x1f,0x00};
    for(unsigned i=0;i<sizeof(code);++i)board.writePhysical(0x1000+i,code[i]);
    board.cpu().executeOne();
    const auto& r=dynamic_cast<Cpu6x09&>(board.cpu()).registers();
    return board.cpu().pc()==0x1005 && r.q()==0x01001f00 && (r.md&0x40)==0;
}

bool freeRunCdOn6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board,0x1000);
    board.writePhysical(0x1000,0xcd);
    board.cpu().executeOne();
    board.cpu().executeOne();
    return board.cpu().pc()==0x1002 && dynamic_cast<Cpu6x09&>(board.cpu()).registers().q()==0;
}

bool freeRun14On6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0x14); // SEXW, HD6309 only
    board.cpu().executeOne();
    board.cpu().executeOne();
    return board.cpu().pc()==0x1002;
}

bool acceptsBase6309OpcodeOn6309()
{
    Main6809Board board(CpuType::HD6309);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0x14); // SEXW
    board.cpu().executeOne();
    return board.cpu().pc() == 0x1001;
}

bool page10FallbackOn6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0x10);
    board.writePhysical(0x1001, 0x30); // ADDR, HD6309 only
    board.writePhysical(0x1002, 0x84); // MC6809 fallback: LEAX ,X
    board.cpu().executeOne();
    return board.cpu().pc()==0x1003 && dynamic_cast<Cpu6x09&>(board.cpu()).registers().x==0;
}

bool page11FallbackOn6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0x11);
    board.writePhysical(0x1001, 0x3c); // BITMD, HD6309 only
    board.writePhysical(0x1002, 0x00);
    auto& cpu=dynamic_cast<Cpu6x09&>(board.cpu());
    auto regs=cpu.registers();regs.s=0x3000;cpu.setRegisters(regs);
    board.cpu().executeOne();
    return board.cpu().pc()==0x1003 && board.cpuWaitState()==Cpu6x09::WaitState::Cwai;
}

bool acceptsStandardPage10OpcodeOn6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0x10);
    board.writePhysical(0x1001, 0x83); // CMPD immediate, MC6809 instruction
    board.writePhysical(0x1002, 0x00);
    board.writePhysical(0x1003, 0x00);
    board.cpu().executeOne();
    return board.cpu().pc() == 0x1004;
}

bool acceptsStandardPage11OpcodeOn6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0x11);
    board.writePhysical(0x1001, 0x83); // CMPU immediate, MC6809 instruction
    board.writePhysical(0x1002, 0x00);
    board.writePhysical(0x1003, 0x00);
    board.cpu().executeOne();
    return board.cpu().pc() == 0x1004;
}

bool undefinedOffsetOn6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0xa6); // LDA indexed
    board.writePhysical(0x1001, 0x87); // undocumented MC6809 offset
    board.writePhysical(0,0x5a);
    board.cpu().executeOne();
    return board.cpu().pc()==0x1002 && dynamic_cast<Cpu6x09&>(board.cpu()).registers().a==0x5a;
}

bool accepts6309AccumulatorIndexedOn6309()
{
    Main6809Board board(CpuType::HD6309);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0xa6); // LDA indexed
    board.writePhysical(0x1001, 0x87); // E,X
    board.cpu().executeOne();
    return board.cpu().pc() == 0x1002;
}

bool extendedAliasOn6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0xa6); // LDA indexed
    board.writePhysical(0x1001, 0x8f); // undocumented MC6809 absolute alias
    board.writePhysical(0x1002,0x20);board.writePhysical(0x1003,0x00);
    board.writePhysical(0x2000,0x5a);
    board.cpu().executeOne();
    return board.cpu().pc()==0x1004 && dynamic_cast<Cpu6x09&>(board.cpu()).registers().a==0x5a;
}

bool acceptsStandardIndexedOn6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0xa6); // LDA indexed
    board.writePhysical(0x1001, 0x84); // ,X -- MC6809
    board.cpu().executeOne();
    return board.cpu().pc() == 0x1002;
}

bool undefinedTfrSourceOn6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0x1f); // TFR
    board.writePhysical(0x1001, 0xe8); // E,A -- E is HD6309 only
    board.cpu().executeOne();
    return board.cpu().pc()==0x1002 && dynamic_cast<Cpu6x09&>(board.cpu()).registers().a==0xff;
}

bool accepts6309TfrRegisterOn6309()
{
    Main6809Board board(CpuType::HD6309);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0x1f); // TFR
    board.writePhysical(0x1001, 0xe8); // E,A
    board.cpu().executeOne();
    return board.cpu().pc() == 0x1002;
}

bool undefinedExgRegistersOn6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0x1e); // EXG
    board.writePhysical(0x1001, 0xef); // E,F -- HD6309 only
    board.cpu().executeOne();
    return board.cpu().pc()==0x1002 && dynamic_cast<Cpu6x09&>(board.cpu()).registers().w()==0;
}

bool acceptsStandardTfrOn6809()
{
    Main6809Board board(CpuType::MC6809);
    prepare(board, 0x1000);
    board.writePhysical(0x1000, 0x1f); // TFR
    board.writePhysical(0x1001, 0x89); // A,B -- MC6809
    board.cpu().executeOne();
    return board.cpu().pc() == 0x1002;
}

} // namespace

int main()
{
    if (!freeRun14On6809())
        return 1;
    if (!acceptsBase6309OpcodeOn6309())
        return 2;
    if (!page10FallbackOn6809())
        return 3;
    if (!page11FallbackOn6809())
        return 4;
    if (!acceptsStandardPage10OpcodeOn6809())
        return 5;
    if (!acceptsStandardPage11OpcodeOn6809())
        return 6;
    if (!undefinedOffsetOn6809())
        return 7;
    if (!accepts6309AccumulatorIndexedOn6309())
        return 8;
    if (!extendedAliasOn6809())
        return 9;
    if (!acceptsStandardIndexedOn6809())
        return 10;
    if (!undefinedTfrSourceOn6809())
        return 11;
    if (!accepts6309TfrRegisterOn6309())
        return 12;
    if (!undefinedExgRegistersOn6809())
        return 13;
    if (!acceptsStandardTfrOn6809())
        return 14;
    if (!ldqImmediate6309())return 15;
    if (!freeRunCdOn6809())return 16;
    return 0;
}
