#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <memory>
#include <vector>

// 2HD ROM-style RESTORE -> PIO READ -> SEEK flow with virtual elapsed time.
int main() {
    Machine machine;
    auto card=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto* cpu=card.get();
    machine.addBoard(std::move(card));
    machine.systemBoard().floppyDevice()->load2hd(
        std::vector<BYTE>(77u*2*26*256,0x5a));
    machine.reset();
    auto fdc=machine.systemBoard().floppyDevice();
    fdc->enableSeekTiming(true);
    cpu->writeCpu(0xfd35,0);
    cpu->writeCpu(0xfd34,0);
    cpu->writeCpu(0xfd31,0);
    cpu->writeCpu(0xfd32,1);
    cpu->writeCpu(0xfd30,0x08); // Restore at the 2HD controller
    if((cpu->readCpu(0xfd30)&1)==0)return 1;
    machine.advanceTimeNanoseconds(17000000);
    if((cpu->readCpu(0xfd30)&1)==0)return 2;
    machine.advanceTimeNanoseconds(1000000);
    // Completion must clear BUSY (bit 0); IRQ appears on FD37 instead.
    if((cpu->readCpu(0xfd37)&0x40)==0)return 4;
    if(cpu->readCpu(0xfd30)&1)return 3;
    if(cpu->readCpu(0xfd37)&0x40)return 4;
    cpu->writeCpu(0xfd51,0); // PIO
    cpu->writeCpu(0xfd30,0x80); // READ sector at track 0
    if((cpu->readCpu(0xfd30)&1)==0)return 5;
    // Stage B2: consume PIO bytes as DRQ arrives. Waiting an entire
    // revolution before reading would correctly cause LOST DATA.
    unsigned readBytes=0;
    for(unsigned tick=0;tick<40000 && readBytes<256;++tick) {
        machine.advanceTimeNanoseconds(8000);
        if(cpu->readCpu(0xfd30)&2) {
            if(cpu->readCpu(0xfd33)!=0x5a)return 6;
            ++readBytes;
        }
    }
    if(readBytes!=256)return 5;
    machine.advanceTimeNanoseconds(16000); // data field completion
    // Seek-clock progress must not erase a non-SEEK completion IRQ.
    machine.advanceTimeNanoseconds(1000000);
    if((cpu->readCpu(0xfd37)&0x40)==0)return 7;
    cpu->writeCpu(0xfd33,1); // SEEK target
    cpu->writeCpu(0xfd30,0x10);
    if((cpu->readCpu(0xfd30)&1)==0)return 8;
    machine.advanceTimeNanoseconds(50000000);
    if((cpu->readCpu(0xfd37)&0x40)==0)return 10;
    if((cpu->readCpu(0xfd30)&1)!=0 ||
       cpu->readCpu(0xfd31)!=1 || fdc->headTrack(1,0)!=1)return 9;
    // Writing the track register alone cannot teleport the head.
    cpu->writeCpu(0xfd31,0);
    cpu->writeCpu(0xfd30,0x80);
    // The physical head remains on cylinder 1. A mismatched cylinder
    // produces Record Not Found only after five full revolutions.
    if((cpu->readCpu(0xfd30)&1)==0)return 11;
    machine.advanceTimeNanoseconds(4*FloppyDevice::revolutionNanoseconds(1));
    if((cpu->readCpu(0xfd30)&1)==0)return 12;
    machine.advanceTimeNanoseconds(FloppyDevice::revolutionNanoseconds(1));
    if((cpu->readCpu(0xfd30)&0x10)==0)return 13;
    return 0;
}
