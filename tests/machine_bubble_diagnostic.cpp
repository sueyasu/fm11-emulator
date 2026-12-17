// SPDX-License-Identifier: MIT
#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <unistd.h>

namespace {
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
struct TempDir {
    std::filesystem::path path;
    TempDir(){char name[]="/tmp/fm11-bubble-diag-XXXXXX";auto* p=mkdtemp(name);check(p,"mkdtemp");path=p;}
    ~TempDir(){std::error_code ec;std::filesystem::remove_all(path,ec);}
};
std::vector<BYTE> readFile(const std::filesystem::path& path) {
    std::ifstream in(path,std::ios::binary);
    check(bool(in),"cannot read diagnostic image");
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
}
int main(int argc,char** argv) try {
    check(argc==5 || argc==6,
          "usage: machine_bubble_diagnostic <6809|6309|8088|v20> <boot ROM> <test image> <slot 0..3> [display ROM]");
    const std::string cpu=argv[1],slotArg=argv[4];
    const bool x86=cpu=="8088" || cpu=="v20", realDisplay=argc==6;
    check(x86 || cpu=="6809" || cpu=="6309","invalid CPU");
    check(slotArg.size()==1 && slotArg[0]>='0' && slotArg[0]<='3',"invalid slot");
    const unsigned slot=slotArg[0]-'0';
    const auto initial=readFile(argv[3]);
    check(initial.size()==BubbleDevice::capacity,"wrong image size");
    TempDir tmp;
    const auto path=tmp.path/"test.bub";
    std::filesystem::copy_file(argv[3],path);
    std::filesystem::permissions(path,std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::add);
    auto m=std::make_unique<Machine>();
    Main6809Board* b=nullptr;
    Main8088Bus* bus=nullptr;
    if(x86) {
        auto card=std::make_unique<Main8088Board>(cpu=="v20"?CpuType::NECV20:CpuType::I8088);
        bus=&card->bus();
        bus->loadBootRomFile(argv[2]);
        m->set8088ClockHz(5000000);
        m->addBoard(std::move(card));
    } else {
        auto card=std::make_unique<Main6809Board>(cpu=="6309"?CpuType::HD6309:CpuType::MC6809);
        b=card.get();
        b->loadBootRomFile(argv[2]);
        b->setCpuClockHz(2000000);
        m->addBoard(std::move(card));
    }
    const BYTE dip=BYTE(0xec | ((~slot)&3));
    m->setRamKiB(128);
    if(b)b->setBootDip(dip);
    m->systemBoard().setBootDip(dip);
    m->systemBoard().bubbleDevice().mount(slot,path.string());
    if(realDisplay) {
        m->loadDisplayRomFile(argv[5]);
        m->setDisplayCpuClockHz(2000000);
    }
    m->reset();
    if(!realDisplay)m->writeDisplayMemory(0xafe0,1);
    bool wasHalted=false;
    std::string output;
    bool seenWrite=false;
    const auto peek=[&](unsigned a){return x86?bus->readRam(a):b->peekCpu(WORD(a));};
    const unsigned result=x86?0x8c05:0x1805;
    const auto blockPage=[&] {
        const unsigned first=peek(result-5), second=peek(result-4);
        return x86?(second<<8)|first:(first<<8)|second;
    };
    for(unsigned i=0;i<30000000;++i) {
        m->executeOne();
        const bool halted=m->displayHalted();
        if(wasHalted && !halted) {
            const auto cmd=m->displaySharedByte(2);
            if(cmd==0x12)output+=char(m->displaySharedByte(3));
            else if(cmd==0x03) {
                const unsigned count=m->displaySharedByte(3);
                for(unsigned j=0;j<count && j<124;++j)
                    output+=char(m->displaySharedByte(4+j));
            }
            if(!realDisplay)m->writeDisplayMemory(0xafe0,1);
        }
        wasHalted=halted;
        if(!realDisplay)m->displaySubsystem().processKeyCode();
        // Observe the guest's first completed write independently of its
        // readback, and ensure only the scratch block was changed.
        if(!seenWrite && m->systemBoard().bubbleDevice().read(1)==0x42 &&
           m->systemBoard().bubbleDevice().read(2)==0x80) {
            const auto written=readFile(path);
            check(written.size()==initial.size(),"diagnostic changed image size");
            for(std::size_t j=0;j<initial.size();++j)
                check(written[j]==(j<initial.size()-1024?initial[j]:BYTE(~initial[j])),
                      "unexpected guest write contents");
            seenWrite=true;
        }
        const BYTE state=peek(result);
        if(state==0xee) {
            std::cerr<<output<<"\nDiagnostic failed in block starting at page "<<blockPage()<<"\n";
            return 1;
        }
        if(state==0xa5 && seenWrite &&
           output.find("WRITE/RESTORE OK - PASS")!=std::string::npos) {
            check(output.find(x86?"FM-11 BUBBLE TEST 8088":"FM-11 BUBBLE TEST 6809")!=std::string::npos,
                  "missing diagnostic banner");
            check(output.find("READ 2048 PAGES OK")!=std::string::npos,"missing complete read");
            check(readFile(path)==initial,"diagnostic did not restore the full image");
            std::cout<<output;
            return 0;
        }
    }
    std::cerr<<output<<"\nDiagnostic timeout, result="<<unsigned(peek(result))<<" block page="
             <<blockPage()
             <<" status="<<unsigned(m->systemBoard().bubbleDevice().read(2))<<" error="
             <<unsigned(m->systemBoard().bubbleDevice().read(3))<<"\n";
    return 1;
} catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
