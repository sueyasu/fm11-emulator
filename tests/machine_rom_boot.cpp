#include "Machine.h"
#include "Main6809Board.h"
#include "MainBoard.h"
#include "Main8088Board.h"
#include "MainZ80Board.h"
#include "MachineConfig.h"
#include <algorithm>
#include <memory>
#include <iterator>

int main() {
    auto machine=std::make_unique<Machine>();
    auto cpu=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto& board=*cpu;
    Main6809Board::BootRomImage boot{};
    // Synthetic bootstrap: select ROM stream, copy 512 bytes to $0400,
    // transfer control to the loaded program.
    const BYTE loader[]={0x8e,0x04,0x00,0x86,0x01,0xb7,0xfd,0x1f,
        0xb6,0xfd,0x1f,0xa7,0x80,0x8c,0x06,0x00,0x26,0xf6,0x7e,0x04,0x00};
    std::copy(std::begin(loader),std::end(loader),boot.begin());
    boot[0xffe]=0x50;
    boot[0xfff]=0x00;
    board.loadBootRom(boot);
    machine->addBoard(std::move(cpu));
    machine->setActiveBoard(0);
    MachineConfig config;
    config.dipBootRom=true;
    board.setBootDip(config.bootDip());
    auto& system=machine->systemBoard();
    system.setBootDip(config.bootDip());
    machine->reset();
    if(board.readCpu(0xfd23)!=0x97)return 1;
    board.writeCpu(0xfd19,0x55);
    if(board.readCpu(0xfd19)!=0x55)return 2;
    std::vector<std::uint8_t> image(512,0x12);
    // BRA over the ROM9 signature, write a marker, then loop.
    const BYTE program[]={0x20,0x05,0x12,'R','O','M','9',
        0x86,0x5a,0xb7,0x06,0x00,0x20,0xfe};
    std::copy(std::begin(program),std::end(program),image.begin());
    system.romBootCard().install(image);
    board.writeCpu(0xfd19,0xaa);
    if(board.readCpu(0xfd19)!=0xff || system.floppyRef().registerValue(0x19)!=0x55)return 3;
    board.writeCpu(0xfd31,0x43);
    if(board.readCpu(0xfd31)!=0x43)return 4;
    board.writeCpu(0xfd1f,1);
    if(board.readCpu(0xfd1f)!=image[0])return 5;
    (void)board.peekCpu(0xfd1f);
    BYTE value=0;
    if(!system.readIo(0xfd1f,value) || value!=image[1])return 6;
    machine->reset();
    if(board.readCpu(0xfd1f)!=image[0])return 7;
    for(unsigned n=0;n<3000 && board.peekCpu(0x0600)!=0x5a;++n)
        machine->executeOne();
    if(board.peekCpu(0x0600)!=0x5a)return 8;
    for(unsigned i=0;i<image.size();++i)
        if(board.peekCpu(0x0400+i)!=image[i])return 9;
    if(board.readCpu(0xfd1f)!=0xff)return 10;
    auto x86=std::make_unique<Main8088Board>();
    auto& bus=x86->bus();
    machine->addBoard(std::move(x86));
    auto z80=std::make_unique<MainZ80Board>();
    auto& z=*z80;
    machine->addBoard(std::move(z80));
    bus.writeIo(0xfd1f,1);
    if(z.readMemory(0xfd1f)!=image[0] || bus.readIo(0xfd1f)!=image[1] ||
       board.readCpu(0xfd1f)!=image[2])return 11;
    z.writeMemory(0xfd1f,1);
    if(bus.readIo(0xfd1f)!=image[0])return 12;
    return 0;
}
