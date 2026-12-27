#include "FloppyDevice.h"
#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <memory>
#include <vector>

static int check6809(unsigned ch) {
    Machine machine;
    auto board=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto* cpu=board.get();
    machine.addBoard(std::move(board));
    auto f=machine.systemBoard().floppyDevice();
    if(ch)f->load2hd(std::vector<BYTE>(77u*2*26*256,0x5a));
    else f->load2d(std::vector<BYTE>(40u*2*16*256,0x5a));
    machine.reset();
    const WORD cmd=ch?0xfd30:0xfd18,irq=ch?0xfd37:0xfd1f;
    cpu->writeCpu(ch?0xfd35:0xfd1d,0);
    cpu->writeCpu(ch?0xfd31:0xfd19,0);
    cpu->writeCpu(ch?0xfd32:0xfd1a,1);
    cpu->writeCpu(cmd,0xd0);
    if((cpu->readCpu(cmd)&0x85)!=4 || cpu->readCpu(irq)!=0)return 1;
    cpu->writeCpu(cmd,0xd8);
    if(cpu->readCpu(irq)!=0x40 || (cpu->readCpu(cmd)&0x85)!=4)return 2;
    // Ordinary commands and status reads do not release immediate INTRQ.
    cpu->writeCpu(cmd,0x08);
    cpu->readCpu(cmd);
    if(cpu->readCpu(irq)!=0x40)return 3;
    cpu->writeCpu(cmd,0xd0);
    if(cpu->readCpu(irq)!=0)return 4;
    cpu->writeCpu(cmd,0xd4);
    const auto rev=f->revolutionNanoseconds(ch);
    for(int n=0;n<1000;++n)cpu->readCpu(irq);
    if(cpu->readCpu(irq)!=0)return 5;
    machine.advanceTimeNanoseconds(rev-1);
    if(cpu->readCpu(irq)!=0)return 6;
    machine.advanceTimeNanoseconds(1);
    if(cpu->readCpu(irq)!=0x40)return 7;
    cpu->readCpu(cmd);
    if(cpu->readCpu(irq)!=0)return 8;
    machine.advanceTimeNanoseconds(rev);
    if(cpu->readCpu(irq)!=0x40)return 9;
    cpu->writeCpu(cmd,0xd0);
    machine.advanceTimeNanoseconds(2*rev);
    if(cpu->readCpu(irq)!=0)return 10;
    cpu->writeCpu(cmd,0xd4);
    cpu->writeCpu(cmd,0x08);
    cpu->readCpu(cmd);
    machine.advanceTimeNanoseconds(2*rev);
    if(cpu->readCpu(irq)!=0)return 11;
    cpu->writeCpu(cmd,0xd8);
    if(ch) {
        cpu->writeCpu(0xfd34,0x80);
        if(cpu->readCpu(irq)!=0)return 12;
        cpu->writeCpu(0xfd34,0);
    } else {
        machine.reset();
        if(cpu->readCpu(irq)!=0)return 12;
    }
    return 0;
}
static int check8088(unsigned ch) {
    Machine machine;
    auto board=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* cpu=board.get();
    machine.addBoard(std::move(board));
    auto f=machine.systemBoard().floppyDevice();
    if(ch)f->load2hd(std::vector<BYTE>(77u*2*26*256,0x5a));
    else f->load2d(std::vector<BYTE>(40u*2*16*256,0x5a));
    machine.reset();
    auto& bus=cpu->bus();
    const WORD cmd=ch?0xfd30:0xfd18,irq=ch?0xfd37:0xfd1f;
    bus.writeIo(ch?0xfd35:0xfd1d,0);
    bus.writeIo(ch?0xfd31:0xfd19,0);
    bus.writeIo(ch?0xfd32:0xfd1a,1);
    bus.writeIo(cmd,0xd0);
    if((bus.readIo(cmd)&0x85)!=4 || bus.readIo(irq)!=0)return 1;
    bus.writeIo(cmd,0xd8);
    if(bus.readIo(irq)!=0x40 || (bus.readIo(cmd)&0x85)!=4)return 2;
    // Ordinary commands and status reads do not release immediate INTRQ.
    bus.writeIo(cmd,0x08);
    bus.readIo(cmd);
    if(bus.readIo(irq)!=0x40)return 3;
    bus.writeIo(cmd,0xd0);
    if(bus.readIo(irq)!=0)return 4;
    bus.writeIo(cmd,0xd4);
    const auto rev=f->revolutionNanoseconds(ch);
    for(int n=0;n<1000;++n)bus.readIo(irq);
    if(bus.readIo(irq)!=0)return 5;
    machine.advanceTimeNanoseconds(rev-1);
    if(bus.readIo(irq)!=0)return 6;
    machine.advanceTimeNanoseconds(1);
    if(bus.readIo(irq)!=0x40)return 7;
    bus.readIo(cmd);
    if(bus.readIo(irq)!=0)return 8;
    machine.advanceTimeNanoseconds(rev);
    if(bus.readIo(irq)!=0x40)return 9;
    bus.writeIo(cmd,0xd0);
    machine.advanceTimeNanoseconds(2*rev);
    if(bus.readIo(irq)!=0)return 10;
    bus.writeIo(cmd,0xd4);
    bus.writeIo(cmd,0x08);
    bus.readIo(cmd);
    machine.advanceTimeNanoseconds(2*rev);
    if(bus.readIo(irq)!=0)return 11;
    bus.writeIo(cmd,0xd8);
    if(ch) {
        bus.writeIo(0xfd34,0x80);
        if(bus.readIo(irq)!=0)return 12;
        bus.writeIo(0xfd34,0);
    } else {
        machine.reset();
        if(bus.readIo(irq)!=0)return 12;
    }
    return 0;
}

static int checkFast8088BootRomLatch(unsigned ch) {
    Machine machine;
    auto board=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* cpu=board.get();
    machine.addBoard(std::move(board));
    auto f=machine.systemBoard().floppyDevice();
    if(ch)f->load2hd(std::vector<BYTE>(77u*2*26*256,0x5a));
    else f->load2d(std::vector<BYTE>(40u*2*16*256,0x5a));
    machine.reset();
    auto& bus=cpu->bus();
    if(f->seekTimingEnabled())return 1;
    const WORD cmd=ch?0xfd30:0xfd18, irq=ch?0xfd37:0xfd1f;
    const WORD track=ch?0xfd31:0xfd19, data=ch?0xfd33:0xfd1b;
    bus.writeIo(ch?0xfd35:0xfd1d,0);
    bus.writeIo(cmd,0x08); // ROM RESTORE: fast completion must latch INTRQ
    if((bus.readIo(irq)&0x40)==0)return 2;
    bus.writeIo(data,1);
    bus.writeIo(cmd,0x18); // ROM SEEK: same completion contract
    if((bus.readIo(irq)&0x40)==0 || bus.readIo(track)!=1)return 3;
    bus.writeIo(cmd,0x80); // Type-II replaces previous Type-I IRQ
    if((bus.readIo(irq)&0x40)==0)return 4;
    bus.writeIo(cmd,0xd0);
    if((bus.readIo(irq)&0x40)!=0)return 5;
    return 0;
}

// Use a real on-media D88 flag, not the command-local fault injector.
static std::vector<BYTE> protectedD88(unsigned ch) {
    std::vector<BYTE> img(0x2b0);
    img[0x1a]=0x10;
    img[0x1b]=ch?0x20:0;
    auto put=[&](std::size_t p,unsigned v,unsigned bytes) {
        for(unsigned i=0;i<bytes;++i)img[p+i]=BYTE(v>>(8*i));
    };
    const unsigned tracks=ch?154:80, sectors=ch?8:16, size=ch?1024:256;
    for(unsigned t=0;t<tracks;++t) {
        put(0x20+t*4,img.size(),4);
        for(unsigned r=1;r<=sectors;++r) {
            const auto p=img.size();
            img.resize(p+16+size,0x00);
            img[p]=BYTE(t/2);img[p+1]=BYTE(t&1);
            img[p+2]=BYTE(r);img[p+3]=ch?3:1;
            put(p+4,sectors,2);put(p+14,size,2);
        }
    }
    put(0x1c,img.size(),4);
    return img;
}
template<class Read,class Write>
static int checkProtected(FloppyDevice& f,unsigned ch,Read read,Write write) {
    const auto img=protectedD88(ch);
    auto writable=img;
    writable[0x1a]=0;
    if(ch) {f.loadD882hd(img,0);f.loadD882hd(writable,1);}
    else {f.loadD88(img,0);f.loadD88(writable,1);}
    const WORD cmd=ch?0xfd30:0xfd18,irq=ch?0xfd37:0xfd1f;
    const WORD drive=ch?0xfd35:0xfd1d;
    const BYTE motor=ch?0:0x80;
    write(drive,motor);
    write(cmd,0xd0);
    if((read(cmd)&0x41)!=0x40 || (read(irq)&0xc0))return 1;
    // The command must fail before asserting DRQ or changing any sector.
    for(BYTE command:{BYTE(0xa0),BYTE(0xb0),BYTE(0xf0)}) {
        write(cmd,command);
        if((read(irq)&0xc0)!=0x40 || (read(cmd)&0x43)!=0x40)return 2;
    }
    if((ch?f.image2hd():f.image2d())!=img)return 3;
    if(ch?f.dirty2hd():f.dirty2d())return 4;
    write(drive,motor|1);
    write(cmd,0xd0);
    if(read(cmd)&0x40)return 5;
    f.advanceSeekNanoseconds(FloppyDevice::miniSpinupDelayNs);
    if(!f.armCommandFault(ch,1,FloppyDevice::FaultOperation::Write,0x40,1))
        return 6;
    write(cmd,0xd0);
    if((read(cmd)&0x40) || f.commandFault().remaining!=1)return 7;
    write(cmd,0xa0);
    if((read(cmd)&0x40)==0 || f.commandFault().remaining!=0)return 8;
    return 0;
}

int main() {
    for(unsigned ch=0;ch<2;++ch) {
        if(int r=check6809(ch))return 10+ch*10+r;
        if(int r=check8088(ch))return 40+ch*10+r;
        if(int r=checkFast8088BootRomLatch(ch))return 60+ch*10+r;
    }
    for(bool timed:{false,true})for(unsigned ch=0;ch<2;++ch) {
        auto f=std::make_shared<FloppyDevice>();
        f->enableHardwareControl(true);
        Main6809Board b;
        b.setFloppyDevice(f);b.reset();f->enableSeekTiming(timed);
        if(int r=checkProtected(*f,ch,[&](WORD p){return b.readCpu(p);},
                             [&](WORD p,BYTE v){b.writeCpu(p,v);}))return 90+r;
        Main8088Bus bus;
        bus.setFloppyDevice(f);bus.reset();f->enableSeekTiming(timed);
        if(int r=checkProtected(*f,ch,[&](WORD p){return bus.readIo(p);},
                             [&](WORD p,BYTE v){bus.writeIo(p,v);}))return 100+r;
    }
    FloppyDevice device;
    device.forceInterrupt(0,0,0xd1);
    device.load2d(std::vector<BYTE>(40u*2*16*256,0xe5));
    if(!device.forceInterruptPending(0) || !device.irqLevel(0) ||
       !device.takeForceInterrupt(0))return 80;
    // Monitor selected drive, not the drive captured at command issue.
    device.forceInterrupt(0,0,0xd3);
    device.writeInterface(0x1d,1);
    if(!device.takeForceInterrupt(0))return 81;
    device.acknowledgeStatus(0);
    device.writeInterface(0x1d,0);
    if(!device.takeForceInterrupt(0))return 82;
    device.acknowledgeStatus(0);
    FloppyDevice empty;
    device.exchangeMedia(0,0,empty);
    if(!device.takeForceInterrupt(0))return 83;
    device.acknowledgeStatus(0);
    device.exchangeMedia(0,0,empty);
    if(!device.takeForceInterrupt(0))return 84;
    return 0;
}
