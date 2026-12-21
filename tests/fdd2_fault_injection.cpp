#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "DebugMonitor.h"
#include <cstdio>
#include <memory>
#include <vector>

using Op=FloppyDevice::FaultOperation;

// Exercise the actual guest-visible FDC ports and both DMA adapters,
// including normal recovery after a one-shot injection.
static int check(bool x86,unsigned ch,bool timed,bool strict,bool fm) {
    Machine m;
    Main6809Board* c9=nullptr;
    Main8088Board* c8=nullptr;
    if(x86) {
        auto card=std::make_unique<Main8088Board>(CpuType::I8088);
        c8=card.get();m.addBoard(std::move(card));
    } else {
        auto card=std::make_unique<Main6809Board>(CpuType::MC6809);
        c9=card.get();m.addBoard(std::move(card));
    }
    auto f=m.systemBoard().floppyDevice();
    constexpr unsigned unit=2;
    const std::vector<BYTE> image(ch?(fm?FloppyDevice::compact2hdSize:
        FloppyDevice::padded2hdSize):40u*2*16*256,0x5a);
    if(ch)f->load2hd(image,unit);
    else f->load2d(image,unit);
    const auto data=ch?f->raw2hd(unit):f->raw2d(unit);
    m.reset();
    f->enableSeekTiming(timed);
    f->enableHardwareControl(strict);
    auto out=[&](WORD port,BYTE v) {if(x86)c8->bus().writeIo(port,v);else c9->writeCpu(port,v);};
    auto in=[&](WORD port)->BYTE {return x86?c8->bus().readIo(port):c9->readCpu(port);};
    auto mem=[&](unsigned a)->BYTE{return x86?c8->bus().readRam(a):c9->readPhysical(a);};
    auto put=[&](unsigned a,BYTE v) {if(x86)c8->bus().writeMemory(a,v);else c9->writePhysical(a,v);};
    const WORD cmd=ch?0xfd30:0xfd18, irq=ch?0xfd37:0xfd1f;
    const WORD drive=ch?0xfd35:0xfd1d, side=ch?0xfd34:0xfd1c;
    const WORD countPort=ch?0xfd46:0xfd42;
    const WORD modePort=ch?0xfd51:0xfd50;
    const unsigned size=fm?128:256;
    out(drive,BYTE(unit|(ch?0:0x80)));
    out(side,ch&&!fm?0x41:0);
    if(timed)m.advanceTimeNanoseconds(400000000);
    if(!x86) {out(0xfd02,ch?0:0x20);out(0xfd2c,ch?8:0);out(0xfd55,0);}
    out(cmd+1,0);out(cmd+2,1);
    auto setup=[&](unsigned n,bool write) {
        if(x86) {
            const WORD p=WORD(0x10+ch*2);
            out(0x1c,0);out(p,0);out(p,0x40);
            out(p+1,BYTE(n-1));out(p+1,BYTE((n-1)>>8));
            out(WORD(0x20+ch),0);
            out(0x1b,BYTE((write?0x48:0x44)+ch));
            (void)in(0x18);out(0x1a,BYTE(ch));
        } else {
            out(countPort-2,0x40);out(countPort-1,0);
            out(countPort,BYTE(n>>8));out(countPort+1,BYTE(n));
            out(ch?0xfd95:0xfd94,0);out(modePort,write?5:4);
        }
    };
    auto remaining=[&]()->unsigned {
        return x86?c8->bus().dmaChannel(ch).count:
            (unsigned(in(countPort))<<8)|in(countPort+1);
    };
    auto failed=[&](BYTE status,unsigned n)->bool {
        if((in(irq)&0xc0)!=0x40 || (!x86&&!c9->irqPending()))return false;
        if(in(cmd)!=status || (in(irq)&0xc0) || (!x86&&c9->irqPending()))return false;
        if(remaining()!=(x86?n-1:n))return false;
        if(x86?(in(0x18)&(1u<<ch)):(in(modePort)&0x80))return false;
        if(timed)m.advanceTimeNanoseconds(400000000);
        return (in(irq)&0xc0)==0;
    };
    // The rule applies only to the selected controller, unit and operation.
    if(!f->armCommandFault(ch,unit,Op::Read,0x08,1))return 1;
    out(cmd,0xd0);
    if(f->commandFault().remaining!=1)return 2;
    for(unsigned i=0;i<size;++i)put(0x4000+i,0x33);
    setup(size,false);out(cmd,0x80);
    if(!failed(0x08,size) || f->commandFault().injected!=1 ||
       f->commandFault().remaining!=0)return 3;
    for(unsigned i=0;i<size;++i)if(mem(0x4000+i)!=0x33)return 4;
    // Driver-style abort/reissue: no false terminal count, stale status,
    // or phantom IRQ on the successful subsequent command.
    out(cmd,0xd0);
    setup(size,false);out(cmd,0x80);
    if(timed)m.advanceTimeNanoseconds(400000000);
    if(!(in(irq)&0x40) || in(cmd)!=0 ||
       remaining()!=(x86?0xffffu:0u))return 5;
    for(unsigned i=0;i<size;++i)if(mem(0x4000+i)!=0x5a)return 6;
    // Persistent CRC/RNF/lost-data failures consume exactly the specified
    // matching commands (including a multi-sector opcode).
    for(BYTE status:{BYTE(0x08),BYTE(0x10),BYTE(0x04)}) {
        if(!f->armCommandFault(ch,unit,Op::Read,status,3))return 7;
        for(unsigned i=0;i<3;++i) {
            setup(size,false);out(cmd,i?0x80:0x90);
            if(!failed(status,size))return 8;
            out(cmd,0xd0);
        }
        if(f->commandFault().injected!=3 || f->commandFault().remaining)return 9;
    }
    // Reject write/format commands without changing the image or DMA.
    unsigned persisted=0;
    f->setImageWriter([&](unsigned,unsigned,const std::vector<BYTE>&){++persisted;return true;});
    f->setSectorWriter([&](unsigned,unsigned,std::size_t,const BYTE*,std::size_t){++persisted;return true;});
    for(bool format:{false,true})
        for(BYTE status:{BYTE(0x40),BYTE(0x20),BYTE(0x04),BYTE(0x08),BYTE(0x10)}) {
            if(format && (status==0x08 || status==0x10))continue;
            const unsigned length=format?(ch?10900:6400):size;
            if(!f->armCommandFault(ch,unit,format?Op::Format:Op::Write,status,1))return 10;
            setup(length,true);out(cmd,format?0xf0:0xa0);
            if(!failed(status,length) || f->commandFault().injected!=1 || persisted ||
               (ch?f->raw2hd(unit):f->raw2d(unit))!=data)return 11;
            out(cmd,0xd0);
        }
    // Successful write after the injected failures must still reach media.
    for(unsigned i=0;i<size;++i)put(0x4000+i,0x73);
    setup(size,true);out(cmd,0xa0);
    if(timed)m.advanceTimeNanoseconds(400000000);
    std::size_t offset=0;
    if(!(in(irq)&0x40) || in(cmd)!=0 || !persisted ||
       !f->sectorOffset(ch,0,ch&&!fm?1:0,1,unit,offset))return 14;
    for(unsigned i=0;i<size;++i)if(f->read(ch,offset+i,unit)!=0x73)return 15;
    if(!f->armCommandFault(ch,unit,Op::Read,0x08,1))return 12;
    m.reset();
    if(f->commandFault().status)return 13;
    return 0;
}

static int monitor() {
    Machine m;
    auto card=std::make_unique<Main6809Board>();
    auto* cpu=card.get();
    m.addBoard(std::move(card));
    m.reset();
    auto f=m.systemBoard().floppyDevice();
    f->load2d(std::vector<BYTE>(40u*2*16*256,0),0);
    f->load2d(std::vector<BYTE>(40u*2*16*256,0),1);
    f->load2hd(std::vector<BYTE>(FloppyDevice::padded2hdSize,0),0);
    bool paused=false;
    DebugMonitor mon(m,[&](bool v){paused=v;});
    if(mon.execute("fdd fault status",paused)!="FDD fault: off\n")return 1;
    if(mon.execute("fdd fault 2d 0 read crc 2",paused)!="FDD fault armed.\n")return 2;
    if(mon.execute("fdd fault 2d 0 format crc 1",paused).find("Invalid")==std::string::npos ||
       mon.execute("fdd fault 2hd 4 read crc 1",paused).find("Usage")==std::string::npos ||
       mon.execute("fdd fault 2d 0 read protect 1",paused).find("Invalid")==std::string::npos ||
       mon.execute("fdd fault 2d 0 read crc 0",paused).find("Usage")==std::string::npos)return 3;
    if(f->takeCommandFault(1,0x80) || f->takeCommandFault(0,0xa0))return 4;
    f->writeRegister(0x1d,1);
    if(f->takeCommandFault(0,0x80) || f->commandFault().remaining!=2)return 5;
    f->writeRegister(0x1d,0);
    cpu->writeCpu(0xfd18,0x80);
    if(!(cpu->readCpu(0xfd1f)&0x40))return 6;
    if(mon.execute("fdd fault status",paused).find("remaining=1 injected=1")==std::string::npos ||
       paused || !(cpu->readCpu(0xfd1f)&0x40) || cpu->readCpu(0xfd18)!=0x08)return 7;
    FloppyDevice replacement;
    f->exchangeMedia(0,0,replacement);
    if(f->commandFault().status)return 8;
    if(mon.execute("fdd fault 2hd 1 write protect 1",paused)!="FDD fault armed.\n" ||
       mon.execute("fdd fault clear",paused)!="FDD fault cleared.\n" ||
       mon.execute("fdd fault status",paused)!="FDD fault: off\n")return 9;
    return 0;
}

int main() {
    for(bool x86:{false,true})for(unsigned ch:{0u,1u})
        for(bool timed:{false,true})for(bool strict:{false,true})
            for(bool fm:{false,true}) {
                if(fm&&!ch)continue;
                if(int r=check(x86,ch,timed,strict,fm)) {
                    std::fprintf(stderr,"fault x86=%d ch=%u timed=%d strict=%d fm=%d check=%d\n",
                                 x86,ch,timed,strict,fm,r);
                    return 1;
                }
            }
    if(int r=monitor()) {std::fprintf(stderr,"fault monitor check=%d\n",r);return 1;}
    std::puts("PASS: 24 FDC/DMA fault configurations and monitor lifecycle");
    return 0;
}
