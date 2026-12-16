#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "RomFiles.h"
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {
// Model the native display mailbox acknowledgment like compatible_rom_boot.
// Keyboard input still travels through the actual main-board IRQ/data latches.
struct Console {
    Machine& machine;
    bool realDisplay=false;
    bool wasHalted=false;
    std::string output;
    void step() {
        machine.executeOne();
        bool halted=machine.displayHalted();
        if(wasHalted && !halted) {
            if(machine.displaySharedByte(2)==0x12)
                output+=char(machine.displaySharedByte(3));
            if(!realDisplay)machine.writeDisplayMemory(0xafe0,1);
        }
        wasHalted=halted;
        if(!realDisplay)machine.displaySubsystem().processKeyCode();
    }
    bool until(const std::string& expected,unsigned budget=8000000) {
        for(unsigned i=0;i<budget;++i) {
            step();
            if(output.size()>=expected.size() &&
               output.compare(output.size()-expected.size(),expected.size(),expected)==0)
                return true;
        }
        std::cerr<<"Timeout waiting for "<<expected<<"\nOutput: "<<output<<"\n";
        return false;
    }
    void type(const std::string& line) {
        for(unsigned char c:line)machine.enqueueDisplayKeyCode(c);
        machine.enqueueDisplayKeyCode(13);
    }
    static std::string pos(unsigned row,unsigned col) {
        return {char(0x12),char(col),char(row)};
    }
    bool key(unsigned code,unsigned row,unsigned col) {
        output.clear();
        machine.enqueueDisplayKeyCode(code);
        if(!until(pos(row,col)))return false;
        // The mailbox trace is captured at release, before the display CPU
        // necessarily finishes the final cursor command.
        for(unsigned i=0;i<2000;++i)step();
        return true;
    }
    bool screenText(unsigned row,unsigned col,const std::string& expected) {
        if(!realDisplay)return true;
        for(unsigned i=0;i<expected.size();++i) {
            if(machine.displayMemory(0x8000+2*(80*row+col+i))!=
               static_cast<unsigned char>(expected[i])) {
                std::cerr<<"Screen mismatch at "<<row<<":"<<col+i<<" expected "<<expected<<"\n";
                return false;
            }
        }
        return true;
    }
    bool command(const std::string& line,const std::string& result="") {
        output.clear();
        type(line);
        if(!until("> "))return false;
        if(!result.empty() && output.find(result)==std::string::npos) {
            std::cerr<<"Unexpected response to "<<line<<": "<<output<<"\n";
            return false;
        }
        return true;
    }
};

template<class Read,class Pc>
bool exercise(Machine& machine,bool x86,bool realDisplay,Read read,Pc pc) {
    Console console{machine,realDisplay};
    machine.reset();
    if(!realDisplay)machine.writeDisplayMemory(0xafe0,1);
    if(!console.until("FM-11 Machine Monitor"))return false;
    if(!console.until("> "))return false;
    if(!console.command("h","Screen dump/edit"))return false;
    if(x86 && !console.command("s 0100"))return false;
    const unsigned base=x86?0x3000:0x2000;
    if(!console.command("e 2000 a5") || read(base)!=0xa5)return false;
    if(!console.command("E 2001 5a") || read(base+1)!=0x5a)return false;
    if(!console.command("E 2002 41"))return false;
    if(!console.command("E 2003 00"))return false;
    const unsigned hexcol=x86?11:6, asciicol=x86?60:55;
    const std::string prefix=x86?"0100:2000: ":"2000: ";
    console.output.clear();
    console.type("D 2000");
    if(!console.until(Console::pos(2,hexcol)) ||
       console.output.find(prefix+"A5 5A 41 00 ")==std::string::npos ||
       console.output.find("|.ZA.")==std::string::npos ||
       console.output.find(x86?"0100:20F0: ":"20F0: ")==std::string::npos)
        return false;
    for(unsigned i=0;i<2000;++i)console.step();
    if(!console.screenText(2,0,prefix+"A5 5A 41 00 ") ||
       !console.screenText(2,asciicol,".ZA.") ||
       !console.screenText(17,0,x86?"0100:20F0: ":"20F0: "))return false;

    // An incomplete hex byte is visible but not written; moving cancels it.
    if(!console.key('F',2,hexcol+1) || read(base)!=0xa5 ||
       !console.screenText(2,hexcol,"F5"))return false;
    if(!console.key(0x0119,2,hexcol+3) || read(base)!=0xa5 ||
       !console.screenText(2,hexcol,"A5"))return false;
    if(!console.key('4',2,hexcol+4) || read(base+1)!=0x5a ||
       !console.key('2',2,hexcol+6) || read(base+1)!=0x42 ||
       !console.screenText(2,hexcol+3,"42") ||
       !console.screenText(2,asciicol+1,"B"))return false;
    if(!console.key(9,2,asciicol+2) ||
       !console.key('x',2,asciicol+3) || read(base+2)!='x' ||
       !console.screenText(2,hexcol+6,"78") ||
       !console.screenText(2,asciicol,".Bx."))return false;
    // Home and arrows; page keys preserve the current byte index.
    if(!console.key(0x0115,2,asciicol) ||
       !console.key(0x0117,3,asciicol) ||
       !console.key(0x0119,3,asciicol+1) ||
       !console.key(0x0137,3,asciicol+1) ||
       !console.screenText(2,0,x86?"0100:2100: ":"2100: ") ||
       !console.key('Z',3,asciicol+2) || read(base+0x111)!='Z' ||
       !console.key(0x0136,3,asciicol+2) ||
       !console.key(0x0116,2,asciicol+2) ||
       !console.key(0x0118,2,asciicol+1))return false;
    console.output.clear();
    machine.enqueueDisplayKeyCode(27);
    if(!console.until("> "))return false;
    // D without an argument resumes both page and cursor.
    console.output.clear();
    console.type("D");
    if(!console.until(Console::pos(2,asciicol+1)))return false;
    if(!console.key(9,2,hexcol+3) ||
       !console.key('A',2,hexcol+4))return false;
    console.output.clear();
    machine.enqueueDisplayKeyCode(27);
    if(!console.until("> ") || read(base+1)!=0x42)return false;
    // Unaligned start and 16-bit wrap: FFFF, 0000, ..., 00FE.
    // Do not write to the vector or workspace addresses.
    console.output.clear();
    console.type("D FFFF");
    if(!console.until(Console::pos(2,hexcol)) ||
       console.output.find(x86?"0100:000F: ":"000F: ")==std::string::npos)return false;
    if(!console.key(0x0118,17,hexcol+45) ||
       !console.screenText(2,0,x86?"0100:FEFF: ":"FEFF: ") ||
       !console.key(0x0119,2,hexcol) ||
       !console.screenText(2,0,x86?"0100:FFFF: ":"FFFF: "))return false;
    console.output.clear();
    machine.enqueueDisplayKeyCode(27);
    if(!console.until("> "))return false;
    if(!console.command("E 2000 100","\r\n?\r\n") || read(base)!=0xa5)return false;
    if(!console.command("E 2000 12 xyz","\r\n?\r\n") || read(base)!=0xa5)return false;
    if(!console.command("E 2000 12"+std::string(60,' ')+"xyz","\r\n?\r\n") || read(base)!=0xa5)return false;
    if(!console.command("D 10000","\r\n?\r\n"))return false;
    if(!console.command("E 2000 z\b3c") || read(base)!=0x3c)return false;
    if(x86 && !console.command("S 10000","\r\n?\r\n"))return false;
    if(!console.command(x86?"E 2000 EB":"E 2000 20"))return false;
    if(!console.command("E 2001 FE"))return false;
    console.type("G 2000");
    for(unsigned i=0;i<100000;++i) {
        console.step();
        if(pc()==base) {
            for(unsigned j=0;j<8;++j)console.step();
            if(pc()!=base)return false;
            machine.reset();
            if(!realDisplay)machine.writeDisplayMemory(0xafe0,1);
            Console retry{machine,realDisplay};
            return retry.until("FM-11 Machine Monitor") && retry.until("> ");
        }
    }
    std::cerr<<"GO did not reach "<<std::hex<<base<<"\n";
    return false;
}
}

int main(int argc,char** argv) {
    if(argc!=4 && argc!=5)return 1;
    const bool realDisplay=argc==5;
    std::ifstream stream(argv[3],std::ios::binary);
    const std::vector<BYTE> image{std::istreambuf_iterator<char>(stream),{}};
    if(image.size()!=4096)return 2;
    const std::string kind=argv[1];
    if(kind=="6809") {
        const auto boot=RomFiles::load<Main6809Board::kBootRomSize>(argv[2]);
        for(auto cpu:{CpuType::MC6809,CpuType::HD6309}) {
            auto machine=std::make_unique<Machine>();
            auto board=std::make_unique<Main6809Board>(cpu);
            auto* card=board.get();
            card->loadBootRom(boot);
            card->setBootDip(0xf7);
            machine->addBoard(std::move(board));
            machine->systemBoard().setBootDip(0xf7);
            machine->systemBoard().romBootCard().install(image);
            machine->setRamKiB(128);
            if(realDisplay) {
                card->setCpuClockHz(2000000);
                machine->setDisplayCpuClockHz(2000000);
                machine->loadDisplayRomFile(argv[4]);
            }
            if(!exercise(*machine,false,realDisplay,[&](unsigned a){return card->peekCpu(a);},
                         [&]{return unsigned(card->cpu().pc());}))return 3;
        }
    } else if(kind=="8088") {
        const auto boot=RomFiles::load<Main8088Bus::kRomSize>(argv[2]);
        for(auto cpu:{CpuType::I8088,CpuType::NECV20}) {
            auto machine=std::make_unique<Machine>();
            auto board=std::make_unique<Main8088Board>(cpu);
            auto* card=board.get();
            card->bus().loadBootRom(boot);
            card->bus().installOptionRom(image);
            machine->addBoard(std::move(board));
            machine->setRamKiB(128);
            machine->systemBoard().setBootDip(0xf7);
            auto& core=static_cast<X86Core&>(card->cpu());
            if(realDisplay) {
                machine->set8088ClockHz(5000000);
                machine->setDisplayCpuClockHz(2000000);
                machine->loadDisplayRomFile(argv[4]);
            }
            if(!exercise(*machine,true,realDisplay,[&](unsigned a){return card->bus().readRam(a);},
                         [&]{return unsigned(core.pc());}) || core.faultReason())return 4;
        }
    } else return 5;
    return 0;
}
