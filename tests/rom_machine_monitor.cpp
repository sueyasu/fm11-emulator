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
    bool until(const std::string& expected,unsigned budget=2000000) {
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
    if(!console.command("h","Dump 16 bytes"))return false;
    if(x86 && !console.command("s 0100"))return false;
    const unsigned base=x86?0x3000:0x2000;
    if(!console.command("e 2000 a5") || read(base)!=0xa5)return false;
    if(!console.command("E 2001 5a") || read(base+1)!=0x5a)return false;
    if(!console.command("D 2000",x86?"0100:2000: A5 5A":"2000: A5 5A"))return false;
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
    if(image.size()!=2048)return 2;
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
