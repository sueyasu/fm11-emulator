#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <memory>
#include <vector>

int main() {
    Machine m;
    auto b9=std::make_unique<Main6809Board>();
    auto* a=b9.get();
    auto b8=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* b=b8.get();
    m.addBoard(std::move(b9));m.addBoard(std::move(b8));
    auto f=m.systemBoard().floppyDevice();
    f->load2d(std::vector<BYTE>(40u*2*16*256,0x5a),0);
    f->load2hd(std::vector<BYTE>(77u*2*26*256,0xa5),2);
    m.reset();
    auto& x=b->bus();
    a->writeCpu(0xfd1d,0xc0);
    if(x.readIo(0xfd1d)!=0xc0 || f->driveEnabled(0) || !f->miniMotorEnabled())return 1;
    x.writeIo(0xfd1d,0x80);
    if(a->readCpu(0xfd1d)!=0x80 || !f->driveEnabled(0))return 2;
    x.writeIo(0xfd1c,0xff);
    if((a->readCpu(0xfd1c)&0x3f)!=1 || (x.readIo(0xfd1f)&0x3f)!=1)return 3;
    a->writeCpu(0xfd35,0xc2);
    if(x.readIo(0xfd35)!=0xc2 || x.readIo(0xfd36)!=0xc4)return 4;
    x.writeIo(0xfd35,2);
    // The stock 8088 BIOS uses FD36 bit 7 to choose its sector size;
    // clearing it makes the BIOS program the 8237 for 128-byte sectors.
    if(x.readIo(0xfd36)!=0xc4)return 16;
    if(a->readCpu(0xfd35)!=2 || a->readCpu(0xfd36)!=0xc4)return 5;
    x.writeIo(0xfd34,0x51);
    if(a->readCpu(0xfd34)!=0x51 || !f->standardMfm())return 6;
    a->writeCpu(0xfd31,3);x.writeIo(0xfd32,4);
    if(x.readIo(0xfd31)!=3 || a->readCpu(0xfd32)!=4)return 7;
    // Masked completion remains visible at the FDC, not at FD2C.
    a->writeCpu(0xfd30,8);
    if(!(x.readIo(0xfd37)&0x40) || !(x.readIo(0xfd2c)&0x40))return 8;
    x.writeIo(0xfd2c,8);
    if((a->readCpu(0xfd2c)&0x40) || !a->irqPending()) {
        // irqPending is a cached 6809 aggregate, recomputed on its I/O.
        (void)a->readCpu(0xfd03);
        if((a->readCpu(0xfd2c)&0x40) || !a->irqPending())return 9;
    }
    if(!(a->readCpu(0xfd37)&0x40) || !(x.readIo(0xfd37)&0x40))return 10;
    (void)a->readCpu(0xfd30);
    if((x.readIo(0xfd37)&0x40) || !(a->readCpu(0xfd2c)&0x40))return 11;
    // Selection alone must not make a stale or disabled disk accessible.
    x.writeIo(0xfd35,0x42);x.writeIo(0xfd30,0x80);
    if(!(x.readIo(0xfd30)&0x80))return 12;
    // SOFT RESET cancels a pending standard-FDC transfer, not the media.
    x.writeIo(0xfd35,2);
    a->writeCpu(0xfd30,8);a->writeCpu(0xfd34,0xd0);
    if((x.readIo(0xfd37)&0x40) || x.readIo(0xfd31)!=0 || !f->has2hd(2))return 13;
    x.writeIo(0xfd34,0x50);
    a->writeCpu(0xfd30,0xd8);(void)a->readCpu(0xfd30);
    if(!(x.readIo(0xfd37)&0x40))return 14;
    x.writeIo(0xfd30,0xd0);
    if(a->readCpu(0xfd37)&0x40)return 15;
    // Regression: emulate the stock 8088 BIOS's size selection and
    // verify that DMA transfers the entire normal 2HD data sector.
    x.writeIo(0xfd35,2);
    x.writeIo(0xfd34,0x40);
    x.writeIo(0xfd31,2);
    x.writeIo(0xfd32,1);
    const unsigned length=(x.readIo(0xfd36)&0x80)?256:128;
    x.writeIo(0x1c,0);
    x.writeIo(0x12,0);x.writeIo(0x12,0x40);
    x.writeIo(0x13,BYTE(length-1));x.writeIo(0x13,BYTE((length-1)>>8));
    x.writeIo(0x21,0);
    x.writeIo(0x1b,0x45);x.writeIo(0x1a,1);
    x.writeIo(0xfd30,0x80);
    if(x.readIo(0xfd30)!=0 || x.dmaChannel(1).count!=0xffff)return 17;
    for(unsigned i=0;i<256;++i)
        if(x.readRam(0x4000+i)!=0xa5)return 18;
    return 0;
}
