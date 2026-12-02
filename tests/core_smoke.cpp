#include "Six09TestSupport.h"
#include "Z80Core.h"

#include <array>
#include <cstdint>

int main()
{
    struct Cpu final:Cpu6x09 {
        BYTE read(WORD) override{return 0;}
        void write(WORD,BYTE) override{}
    } cpu09;
    Z80Core z80;
    std::array<BYTE, 65536> memory{};
    z80.memory = memory.data();

    z80.writeMemory(0x1234, 0x5a);
    if (z80.readMemory(0x1234) != 0x5a)
        return 1;

    cpu09.resetEngine();
    return 0;
}
