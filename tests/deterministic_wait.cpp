// Deterministic time must advance while the main CPU waits for an
// interrupt (CWAI/SYNC report zero cycles).  Otherwise the display
// CPU freezes mid-work and a guest sub-CPU program can be left
// half-finished while the main CPU waits for its completion event.
#include "Machine.h"
#include "Main6809Board.h"
#include <cstdio>
#include <memory>

int main(int argc,char**argv)
{
    if(argc<3)return 2;
    Machine m;
    m.loadDisplayRomFile(argv[1]);
    auto board=std::make_unique<Main6809Board>(CpuType::MC6809);
    board->loadBootRomFile(argv[2]);
    board->setCpuClockHz(2000000);
    m.addBoard(std::move(board));
    m.setDisplayCpuClockHz(2000000);
    unsigned long subInstr=0;
    m.setSubInstructionObserver([&](std::uint16_t){++subInstr;});
    m.reset();
    // Run until the main CPU waits for an interrupt.
    bool waiting=false;
    for(long i=0;i<20000000;++i){
        m.executeOne();
        if(m.mainCpuWaiting()){waiting=true;break;}
    }
    if(!waiting){std::printf("main CPU never waited\n");return 1;}
    const unsigned long before=subInstr;
    for(long i=0;i<2000;++i)m.executeOne();
    if(subInstr==before){
        std::printf("display CPU froze while main CPU waited\n");
        return 1;
    }
    std::printf("PASS: display time advances during main CPU wait (%lu instructions)\n",
                subInstr-before);
    return 0;
}
