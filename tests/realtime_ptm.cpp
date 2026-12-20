#include "Machine.h"
#include "MainBoard.h"
#include <chrono>
#include <iostream>
#include <cstdint>
#include <thread>

namespace {
std::uint16_t counter(MainBoard& board) {
    BYTE hi=0,lo=0;
    if(!board.readIo(0xfd3a,hi) || !board.readIo(0xfd3b,lo))
        return 0;
    return static_cast<std::uint16_t>((unsigned(hi)<<8)|lo);
}
void latch(MainBoard& board,std::uint16_t count) {
    board.writeIo(0xfd3a,static_cast<BYTE>(count>>8));
    board.writeIo(0xfd3b,static_cast<BYTE>(count));
}
}
int main() {
    using namespace std::chrono_literals;
    MainBoard board;
    // Channel 0 begins at 20000 PTM ticks (over one second).
    board.writeIo(0xfd39,1);board.writeIo(0xfd38,0);
    latch(board,20000);
    board.startRealtimePtm();
    if(!board.realtimePtmEnabled())return 1;
    const auto before=counter(board);
    std::this_thread::sleep_for(30ms);
    board.pollRealtimePtm();
    const auto after=counter(board);
    if(before<=after || before-after<50 || before-after>2000)return 2;
    // Guest time acceleration must no longer drive the PTM.
    board.advanceCpuCycles(50000000,2000000);
    board.advanceTimeNanoseconds(50000000000ULL);
    const auto noDoubleAdvance=counter(board);
    if(after<noDoubleAdvance || after-noDoubleAdvance>1000)return 3;

    // Configure channel 1 to raise a periodic IRQ; the worker owns its
    // counters, while the CPU safely observes its published IRQ level.
    board.writeIo(0xfd3c,0x00);
    board.writeIo(0xfd3d,0x0a);
    board.writeIo(0xfd39,0x40);
    std::this_thread::sleep_for(10ms);
    board.pollRealtimePtm();
    if(!board.ptmIrqLevel() || (board.irqLines()&1)==0)return 4;
    BYTE status=0;
    board.readIo(0xfd39,status);
    if((status&2)==0)return 5;

    board.stopRealtimePtm();
    if(board.realtimePtmEnabled())return 6;
    // Legacy virtual time remains functional after the timer stops.
    board.reset();
    board.writeIo(0xfd39,1);board.writeIo(0xfd38,0);
    latch(board,20000);
    const auto legacyBefore=counter(board);
    board.advanceTimeNanoseconds(100000000ULL);
    const auto legacyAfter=counter(board);
    if(legacyBefore<=legacyAfter ||
       legacyBefore-legacyAfter!=1920)
        return 7;

    // Machine owns its worker lifetime; an SDL-style reset must stop and
    // rebase the clock, then restart it without introducing a second worker.
    Machine machine;
    machine.startRealtimePtm();
    if(!machine.realtimePtmEnabled())return 8;
    machine.pauseRealtimePtm();
    machine.resumeRealtimePtm();
    machine.reset();
    if(!machine.realtimePtmEnabled())return 9;
    machine.stopRealtimePtm();
    if(machine.realtimePtmEnabled())return 10;
    machine.reset();
    machine.startRealtimePtm();
    auto& sys=machine.systemBoard();
    // Initially no scheduled event. Program a long one-shot, allow
    // worker to enter its wait, then replace it with a short one.
    sys.writeIo(0xfd39,1);sys.writeIo(0xfd38,0);
    sys.writeIo(0xfd39,0x60);
    sys.writeIo(0xfd3c,0xff);
    sys.writeIo(0xfd3d,0xff);
    std::this_thread::sleep_for(20ms);
    if(sys.ptmIrqLevel())return 11;
    sys.writeIo(0xfd3c,0);
    sys.writeIo(0xfd3d,20);
    const auto deadline=std::chrono::steady_clock::now()+200ms;
    while(!sys.ptmIrqLevel() && std::chrono::steady_clock::now()<deadline)
        std::this_thread::sleep_for(1ms);
    if(!sys.ptmIrqLevel())return 12;
    // No register access was used to observe the expiry.
    // Freeze the counter even when the debugger reads its registers.
    latch(sys,20000);
    machine.pauseRealtimePtm();
    const auto held=counter(sys);
    std::this_thread::sleep_for(30ms);
    if(counter(sys)!=held)return 13;
    machine.resumeRealtimePtm();
    std::this_thread::sleep_for(20ms);
    const auto resumed=counter(sys);
    if(resumed>=held || held-resumed>1000)return 14;
    machine.stopRealtimePtm();
    // Stopping and restarting the last source reinstalls the observer.
    machine.reset();
    machine.startRealtimePtm();
    std::this_thread::sleep_for(10ms);
    sys.writeIo(0xfd39,1);sys.writeIo(0xfd38,0);
    sys.writeIo(0xfd39,0x60);
    sys.writeIo(0xfd3c,0);
    sys.writeIo(0xfd3d,20);
    const auto idleDeadline=std::chrono::steady_clock::now()+200ms;
    while(!sys.ptmIrqLevel() && std::chrono::steady_clock::now()<idleDeadline)
        std::this_thread::sleep_for(1ms);
    if(!sys.ptmIrqLevel())return 15;
    machine.stopRealtimePtm();

    // Deterministic comparison: the boot ROM's four-tick non-IRQ
    // timer must not shorten the real-time IRQ deadline.
    Ptm6840 ptm;
    ptm.write(0x39,1);
    ptm.write(0x38,0x80);
    ptm.write(0x3a,0);ptm.write(0x3b,3);
    if(ptm.nextEventNanoseconds()!=208334 ||
       ptm.nextIrqEventNanoseconds()!=UINT64_MAX)return 16;
    ptm.write(0x39,0x40);
    ptm.write(0x3c,1);ptm.write(0x3d,127);
    if(ptm.nextIrqEventNanoseconds()!=20000000 ||
       ptm.nextIrqEventNanoseconds(500000000)!=19973959)return 17;
    ptm.advance(384);
    if(!ptm.irqRequest() || (ptm.status&3)!=3 ||
       ptm.channels[0].counter!=4 ||
       ptm.nextIrqEventNanoseconds()!=UINT64_MAX)return 18;
    // Status read arms the flag; the counter MSB read acknowledges it.
    if((ptm.read(0x39)&0x83)!=0x83 || !ptm.irqRequest())return 19;
    ptm.read(0x3c);
    ptm.advance(383);
    if(ptm.irqRequest() || ptm.nextIrqEventNanoseconds()!=52084)return 20;
    ptm.advance(1);
    if(!ptm.irqRequest() || ptm.nextIrqEventNanoseconds()!=UINT64_MAX)return 21;
    ptm.read(0x39);ptm.read(0x3c); // counter read also re-arms the deadline
    if(ptm.irqRequest() || ptm.nextIrqEventNanoseconds()!=20000000)return 22;

    // Worker integration: with only non-IRQ timers it can sleep
    // indefinitely, while status/counter reads catch up elapsed time.
    machine.reset();
    machine.startRealtimePtm();
    sys.writePtmRegister(0x39,1);
    sys.writePtmRegister(0x38,0x80);
    latch(sys,3);
    using Clock=std::chrono::steady_clock;
    if(sys.nextRealtimePtmDeadline()!=Clock::time_point::max())return 23;
    std::this_thread::sleep_for(20ms);
    if((sys.readPtmRegister(0x39)&1)==0 || sys.ptmIrqLevel())return 24;
    const auto count=counter(sys);
    if(count>3)return 25;
    sys.writePtmRegister(0x39,0x40);
    sys.writePtmRegister(0x3c,1);
    sys.writePtmRegister(0x3d,127);
    auto waitIrq=[&] {
        const auto limit=Clock::now()+500ms;
        while(!sys.ptmIrqLevel() && Clock::now()<limit)
            std::this_thread::sleep_for(1ms);
        return sys.ptmIrqLevel();
    };
    if(!waitIrq())return 26;
    // Ensure the worker had time to park with a latched IRQ.
    std::this_thread::sleep_for(30ms);
    if((sys.readPtmRegister(0x39)&2)==0 || !sys.ptmIrqLevel()) {
        std::cerr<<"PTM status acknowledgement did not rearm worker\n";
        return 27;
    }
    sys.readPtmRegister(0x39);sys.readPtmRegister(0x3c);
    if(!waitIrq())return 28;
    machine.stopRealtimePtm();
    // The real-time worker must schedule the FUZIX internal-clock timer
    // without guest I/O or CPU-cycle catch-up.
    machine.reset();
    machine.startRealtimePtm();
    sys.writePtmRegister(0x39,1);
    sys.writePtmRegister(0x38,1);
    sys.writePtmRegister(0x39,1);
    sys.writePtmRegister(0x38,0);
    sys.writePtmRegister(0x39,0x42);
    sys.writePtmRegister(0x3c,0x9c);
    sys.writePtmRegister(0x3d,0x40);
    for(unsigned i=0;i<5;++i) {
        if(!waitIrq())return 29;
        if((sys.readPtmRegister(0x39)&0x82)!=0x82)return 30;
        sys.readPtmRegister(0x3c);
    }
    machine.stopRealtimePtm();
    return 0;
}
