#include "FloppyDevice.h"
#include "Main6809Board.h"
#include "Main8088Bus.h"
#include "Machine.h"
#include "Main8088Board.h"
#include <cstdio>
#include <memory>
#include <vector>

static void mount(FloppyDevice& f) {
    f.load2d(std::vector<BYTE>(40u*2*16*256,0x25));
    f.load2hd(std::vector<BYTE>(77u*2*26*256,0x68));
}
static int buffers() {
    FloppyDevice f;mount(f);
    if(!f.beginSector(0,0,0,1,0,true) || !f.beginSector(1,0,0,1,0,false))return 1;
    for(unsigned i=0;i<256;++i) {
        f.transferWrite(0,BYTE(i));
        if(f.transferRead(1)!=0x68)return 2;
        if(i<255 && (!f.transferActive(0) || !f.transferActive(1)))return 3;
    }
    if(f.raw2d()[255]!=255 || f.raw2hd()[0]!=0x68 || f.interfaceStatus(0) || f.interfaceStatus(1))return 4;
    if(!f.beginSector(0,0,0,2,0,false) || !f.beginSector(1,0,0,2,0,true))return 5;
    f.transferWrite(1,0x99);
    if(f.transferRead(0)!=0x25 || f.transferPosition(0)!=1)return 6;
    f.writeInterface(0x34,0x80);
    if(!f.transferActive(0) || f.transferActive(1) || f.raw2hd()[256]!=0x68 ||
       f.transferPosition(0)!=1 || f.interfaceStatus(0)!=0x80 || f.interfaceStatus(1)!=0)return 7;
    f.writeInterface(0x34,0);
    if(!f.beginSector(1,0,0,2,0,false))return 8;
    f.forceInterrupt(0,0,0xd0);
    if(f.transferActive(0) || !f.transferActive(1) || f.transferRead(1)!=0x68)return 9;
    f.setIrqLevel(0,true);f.setIrqLevel(1,true);
    f.acknowledgeStatus(0);
    if(f.irqLevel(0) || !f.irqLevel(1))return 10;
    f.resetRegisters();
    if(f.transferActive(0) || f.transferActive(1) || f.irqLevel(0) || f.irqLevel(1) ||
       f.raw2d()[255]!=255 || f.raw2hd()[0]!=0x68)return 11;
    return 0;
}
static int pio6809() {
    auto f=std::make_shared<FloppyDevice>();mount(*f);
    Main6809Board b;b.setFloppyDevice(f);b.reset();
    b.writeCpu(0xfd1a,1);b.writeCpu(0xfd32,1);
    b.writeCpu(0xfd18,0x80);b.writeCpu(0xfd30,0x80);
    if(!(b.readCpu(0xfd1f)&0x80) || !(b.readCpu(0xfd37)&0x80) ||
       (b.readCpu(0xfd18)&3)!=3 || (b.readCpu(0xfd30)&3)!=3)return 1;
    b.writeCpu(0xfd1a,2);b.writeCpu(0xfd31,7); // busy: ignored
    b.writeCpu(0xfd18,0x00); // must not replace current command
    if(b.readCpu(0xfd1a)!=1 || b.readCpu(0xfd31)!=0 ||
       f->commandLatch(0)!=0x80 || f->commandLatch(1)!=0x80)return 2;
    for(unsigned i=0;i<256;++i) {
        if(b.readCpu(0xfd1b)!=0x25 || b.readCpu(0xfd33)!=0x68)return 3;
    }
    if(!(b.readCpu(0xfd1f)&0x40) || !(b.readCpu(0xfd37)&0x40))return 4;
    (void)b.readCpu(0xfd18);
    if((b.readCpu(0xfd1f)&0x40) || !(b.readCpu(0xfd37)&0x40))return 5;
    (void)b.readCpu(0xfd30);
    if(b.readCpu(0xfd1b)!=0x25 || b.readCpu(0xfd33)!=0x68)return 6;
    return 0;
}
static int dma8088() {
    Machine m;
    auto card=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* cpu=card.get();m.addBoard(std::move(card));
    auto f=m.systemBoard().floppyDevice();mount(*f);m.reset();f->enableSeekTiming(true);
    auto& bus=cpu->bus();
    for(unsigned ch=0;ch<2;++ch) {
        const unsigned base=ch?0xfd30:0xfd18;
        bus.writeIo(base+2,1);
        bus.writeIo(0x1c,0);bus.writeIo(0x10+2*ch,0);bus.writeIo(0x10+2*ch,0x20+ch);
        bus.writeIo(0x11+2*ch,0xff);bus.writeIo(0x11+2*ch,0);
        bus.writeIo(0x1b,0x44+ch);bus.writeIo(0x1a,ch);
        bus.writeIo(base,0x80);
    }
    m.advanceTimeNanoseconds(200000000);
    for(unsigned i=0;i<256;++i)if(bus.readRam(0x2000+i)!=0x25 || bus.readRam(0x2100+i)!=0x68)return 1;
    if(bus.readIo(0xfd18) || bus.readIo(0xfd30) || (bus.readIo(0x18)&3)!=3)return 2;
    return 0;
}
int main() {
    if(int e=buffers()){std::printf("buffers: %d\n",e);return 10+e;}
    if(int e=pio6809()){std::printf("6809 PIO: %d\n",e);return 30+e;}
    if(int e=dma8088()){std::printf("8088 DMA: %d\n",e);return 50+e;}
    return 0;
}
