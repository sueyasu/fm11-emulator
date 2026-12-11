#include "Main6809Board.h"
#include <vector>

int main()
{
    Main6809Board b(CpuType::MC6809);
    b.reset();
    std::vector<BYTE> disk(40*2*16*256,0x5a);
    b.loadFloppy2d(disk);
    b.writeCpu(0xfd19,0);
    b.writeCpu(0xfd1a,1);
    b.writeCpu(0xfd1c,0);
    b.writeCpu(0xfd1d,0);
    b.writeCpu(0xfd40,0x20);
    b.writeCpu(0xfd41,0);
    b.writeCpu(0xfd42,1);
    b.writeCpu(0xfd43,0);
    b.writeCpu(0xfd50,0x04);
    b.writeCpu(0xfd55,0x00); // DMA IRQ disabled
    b.writeCpu(0xfd18,0x80);
    if((b.readCpu(0xfd55)&0x80)!=0)return 1;
    if(b.readCpu(0xfd03)&0x10)return 2;
    b.writeCpu(0xfd55,0x01); // enable CH0 IRQ after completion
    if((b.readCpu(0xfd03)&0x10)==0 || b.readCpu(0xfd55)!=0x81)return 3;
    b.writeCpu(0xfd55,0x00); // mask without acknowledging completion
    if(b.readCpu(0xfd03)&0x10)return 4;
    if((b.readCpu(0xfd55)&0x80)!=0)return 5;
    b.writeCpu(0xfd55,0x01);
    b.writeCpu(0xfd50,0x04); // reprogram and acknowledge CH0
    if((b.readCpu(0xfd55)&0x80)!=0 || (b.readCpu(0xfd03)&0x10)!=0)return 6;
    if((b.readCpu(0xfd50)&0x80)!=0)return 7;
    // A software write cannot fabricate a DMA completion.
    b.writeCpu(0xfd55,0x81);
    if((b.readCpu(0xfd55)&0x80)!=0)return 8;
    if((b.readCpu(0xfd03)&0x10)!=0)return 9;
    // Channel 1 completion must not manufacture CH0's enabled IRQ.
    // With no peripheral attached, exercise the status-register contract:
    // programming CH1 must not set the hardware-owned DEND/BUSY flags.
    b.writeCpu(0xfd51,0xc1);
    if(b.readCpu(0xfd51)!=0x01)return 10;
    b.writeCpu(0xfd52,0x80);
    if(b.readCpu(0xfd52)!=0x00)return 11;
    b.writeCpu(0xfd53,0x40);
    if(b.readCpu(0xfd53)!=0x00)return 12;
    if((b.readCpu(0xfd55)&0x80)!=0)return 13;
    // CH1 IRQ enable must not report CH0's completed transfer.
    b.writeCpu(0xfd42,1);
    b.writeCpu(0xfd43,0);
    b.writeCpu(0xfd50,0x04);
    b.writeCpu(0xfd55,0x02); // only CH1 can raise a DMA IRQ
    b.writeCpu(0xfd18,0x80);
    if((b.readCpu(0xfd55)&0x80)!=0)return 14;
    if((b.readCpu(0xfd03)&0x10)!=0)return 15;
    b.writeCpu(0xfd55,0x01); // unmask completed CH0
    if((b.readCpu(0xfd03)&0x10)==0)return 16;
    b.writeCpu(0xfd50,0x04); // acknowledge CH0
    if((b.readCpu(0xfd03)&0x10)!=0)return 17;
    // FD54/FD56 are retained board register latches, as in v128.
    b.writeCpu(0xfd54,0x03);
    b.writeCpu(0xfd56,0x08);
    if(b.readCpu(0xfd54)!=0x03 || b.readCpu(0xfd56)!=0x08)return 18;
    return 0;
}
