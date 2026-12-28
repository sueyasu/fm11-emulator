#include "FloppyDevice.h"
#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <memory>
#include <algorithm>
#include <cstdio>
#include <vector>

// A read-address result is six bytes (CHRN and CRC16), not a sector.
// Test the shared FIFO, both adapters, both FDC channels, and fast/timed.
static void load(FloppyDevice& f,unsigned ch) {
    if(ch)f.load2hd(std::vector<BYTE>(77u*2*26*256,0xe5));
    else f.load2d(std::vector<BYTE>(40u*2*16*256,0xe5));
}
static int shared(unsigned ch) {
    FloppyDevice f;
    load(f,ch);
    if(!f.beginReadAddress(ch,0,0,0))return 1;
    const BYTE id[]={0,0,1,1};
    for(unsigned i=0;i<4;++i)
        if(f.transferRead(ch)!=id[i])return 2;
    f.transferRead(ch);f.transferRead(ch);
    if(f.transferStatus(ch)!=0 || f.transferLength(ch)!=6 ||
       f.registerValue(ch?0x32:0x1a)!=0)return 3;
    f.enableSeekTiming(true);
    if(!f.beginTypeII(ch,0,0,0,0,0xc0))return 4;
    f.advanceSeekNanoseconds(f.nextTypeIIEventNanoseconds());
    BYTE cmd=0;bool done=true;
    if(!f.takeTypeIIEvent(ch,cmd,done) || done || cmd!=0xc0)return 5;
    if(!f.beginReadAddress(ch,0,0,0))return 6;
    if(f.transferLength(ch)!=6 || f.transferRead(ch)!=0)return 7;
    return 0;
}
static int cpu6809(unsigned ch,bool timed) {
    Machine m;
    auto card=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto* cpu=card.get();
    m.addBoard(std::move(card));
    auto f=m.systemBoard().floppyDevice();
    load(*f,ch);
    m.reset();f->enableSeekTiming(timed);
    const WORD cmd=ch?0xfd30:0xfd18;
    const WORD data=ch?0xfd33:0xfd1b;
    cpu->writeCpu(ch?0xfd35:0xfd1d,0);
    cpu->writeCpu(ch?0xfd31:0xfd19,0);
    cpu->writeCpu(ch?0xfd34:0xfd1c,0);
    // Both channels use PIO and must release DRQ at exactly six bytes.
    cpu->writeCpu(ch?0xfd51:0xfd50,0);
    cpu->writeCpu(cmd,0xc0);
    if(timed) {
        if((cpu->readCpu(cmd)&1)==0)return 1;
        // Stop precisely at ID arrival; an unserviced PIO DRQ must
        // correctly report Lost Data rather than silently queue bytes.
        m.advanceTimeNanoseconds(f->nextTypeIIEventNanoseconds());
    }
    const BYTE id[]={0,0,1,1};
    for(unsigned n=0;n<6;++n) {
        if(timed && n)m.advanceTimeNanoseconds(ch?16000:32000);
        const BYTE got=cpu->readCpu(data);
        if(n<4 && got!=id[n])return 2;
    }
    if(!timed && (cpu->readCpu(cmd)&2))return 3;
    return 0;
}
static int cpu8088(unsigned ch,bool timed) {
    Machine m;
    auto card=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* cpu=card.get();
    m.addBoard(std::move(card));
    auto f=m.systemBoard().floppyDevice();
    load(*f,ch);
    m.reset();f->enableSeekTiming(timed);
    auto& bus=cpu->bus();
    const WORD cmd=ch?0xfd30:0xfd18;
    constexpr WORD addr=0x2400;
    bus.writeIo(ch?0xfd35:0xfd1d,0);
    bus.writeIo(ch?0xfd31:0xfd19,0);
    bus.writeIo(ch?0xfd34:0xfd1c,0);
    bus.writeIo(0x1c,0);
    bus.writeIo(WORD(0x10+ch*2),BYTE(addr));
    bus.writeIo(WORD(0x10+ch*2),BYTE(addr>>8));
    bus.writeIo(WORD(0x11+ch*2),5);
    bus.writeIo(WORD(0x11+ch*2),0);
    bus.writeIo(WORD(0x20+ch),0);
    bus.writeIo(0x1b,BYTE(0x44+ch));
    bus.writeIo(0x1a,BYTE(ch));
    bus.writeIo(cmd,0xc0);
    if(timed)m.advanceTimeNanoseconds(100000000);
    const BYTE id[]={0,0,1,1};
    for(unsigned n=0;n<4;++n)
        if(bus.readRam(addr+n)!=id[n])return 1;
    if(bus.dmaChannel(ch).count!=0xffff)return 2;
    if((bus.readIo(ch?0xfd37:0xfd1f)&0x40)==0)return 3;
    return 0;
}
// Strict Type III: both CPU cards, both densities, PIO and DMA.
#define REQUIRE(x) do {if(!(x)) {std::fprintf(stderr,"Type III line %d: %s\n",__LINE__,#x);return false;}} while(0)
template<class Read,class Write,class RamRead,class RamWrite,class DmaSetup,class DmaLeft>
static bool strictTypeIII(Machine& m,Read read,Write write,RamRead ramRead,
                          RamWrite ramWrite,DmaSetup dmaSetup,DmaLeft dmaLeft,
                          unsigned ch,unsigned side,bool timed,bool pio) {
    auto f=m.systemBoard().floppyDevice();
    if(ch)f->load2hd(std::vector<BYTE>(FloppyDevice::compact2hdSize,0xe5));
    else load(*f,ch);
    m.reset();f->enableSeekTiming(timed);f->enableHardwareControl(true);
    const WORD cmd=ch?0xfd30:0xfd18, data=cmd+3, iface=ch?0xfd37:0xfd1f;
    const bool mfm=!ch || side;
    const unsigned len=ch?(mfm?10416:5208):6250;
    const unsigned size=mfm?256:128, sectors=ch?26:16;
    const unsigned addr=0x4000;
    write(ch?0xfd35:0xfd1d,ch?0:0x80);
    write(ch?0xfd34:0xfd1c,BYTE(side|(ch && mfm?0x40:0)));
    if(timed)m.advanceTimeNanoseconds(350000000);
    auto next=[&] {
        auto n=f->nextTypeIIEventNanoseconds();
        REQUIRE(n!=UINT64_MAX);
        m.advanceTimeNanoseconds(std::max<std::uint64_t>(1,n));
        return true;
    };
    auto waitDrq=[&] {
        for(unsigned tries=0;tries<5 && !(read(iface)&0x80);++tries)
            if(!next())return false;
        return (read(iface)&0x80)!=0;
    };
    auto waitEnd=[&] {
        if(timed && (read(cmd)&1))m.advanceTimeNanoseconds(500000000);
        return !(read(cmd)&1);
    };
    // Read a whole synthetic track from index to index, not just one sector.
    dmaSetup(addr,len,false,pio);write(cmd,0xe4);
    std::vector<BYTE> track;
    if(pio) {
        for(unsigned i=0;i<len;++i) {
            if(timed)REQUIRE(waitDrq());
            REQUIRE(read(iface)&0x80);
            track.push_back(read(data));
        }
    } else {
        if(timed)m.advanceTimeNanoseconds(500000000);
        REQUIRE(dmaLeft()==0);
        for(unsigned i=0;i<len;++i)track.push_back(ramRead(addr+i));
    }
    REQUIRE(waitEnd());REQUIRE(read(cmd)==0);
    const BYTE field[]={0xfe,0,BYTE(side),1,BYTE(mfm?1:0)};
    auto id=std::search(track.begin(),track.end(),std::begin(field),std::end(field));
    REQUIRE(id!=track.end() && track.end()-id>=7);
    const auto crc=FloppyDevice::trackCrc(field,5,mfm);
    REQUIRE(id[5]==BYTE(crc>>8) && id[6]==BYTE(crc));
    // WRITE TRACK requests CRC insertion with F7: DMA consumes fewer
    // bytes than physical byte slots, and the final IRQ is at index.
    std::vector<BYTE> stream;
    for(unsigned r=1;r<=sectors;++r) {
        stream.insert(stream.end(),6,0);
        if(mfm)stream.insert(stream.end(),3,0xf5);
        stream.insert(stream.end(),{0xfe,0,BYTE(side),BYTE(r),BYTE(mfm?1:0),0xf7});
        stream.insert(stream.end(),6,0);
        if(mfm)stream.insert(stream.end(),3,0xf5);
        stream.push_back(0xfb);
        stream.insert(stream.end(),size,BYTE(r));
        stream.push_back(0xf7);
    }
    REQUIRE(stream.size()+2*sectors<len);
    stream.resize(len-2*sectors,mfm?0x4e:0xff);
    for(unsigned i=0;i<stream.size();++i)ramWrite(addr+i,stream[i]);
    dmaSetup(addr,len,true,pio);
    write(cmd,0xf4);
    if(timed) {REQUIRE(read(cmd)&1);REQUIRE(!(read(iface)&0x80));}
    if(pio) {
        for(BYTE b:stream) {
            if(timed)REQUIRE(waitDrq());
            REQUIRE(read(iface)&0x80);
            write(data,b);
        }
    } else {
        if(timed)m.advanceTimeNanoseconds(500000000);
        REQUIRE(dmaLeft()==2*sectors);
    }
    REQUIRE(waitEnd());REQUIRE(read(cmd)==0);
    REQUIRE(f->read(ch,side*sectors*256,0)==1);
    // A short READ TRACK (DMA) reports Lost Data, not RNF.
    if(!pio) {
        dmaSetup(addr,4,false,false);write(cmd,0xe0);
        if(timed)m.advanceTimeNanoseconds(500000000);
        REQUIRE(read(cmd)==4);REQUIRE(dmaLeft()==0);
        // Absent media must not consume DMA on WRITE TRACK.
        dmaSetup(addr,len,true,false);
        write(ch?0xfd35:0xfd1d,ch?3:0x83);write(cmd,0xf0);
        REQUIRE(read(cmd)==0x80 && dmaLeft()==len);
    }
    return true;
}
static bool strict6809(unsigned ch,unsigned side,bool timed,bool pio) {
    Machine m;auto card=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto* c=card.get();m.addBoard(std::move(card));
    const WORD base=WORD(0xfd40+4*ch), ctl=WORD(0xfd50+ch);
    auto setup=[&](unsigned addr,unsigned count,bool wr,bool usePio) {
        c->writeCpu(base,BYTE(addr>>8));c->writeCpu(base+1,BYTE(addr));
        c->writeCpu(base+2,BYTE(count>>8));c->writeCpu(base+3,BYTE(count));
        c->writeCpu(WORD(0xfd94+ch),0);c->writeCpu(ctl,usePio?0:BYTE(wr?5:4));
    };
    return strictTypeIII(m,[&](WORD a){return c->readCpu(a);},
        [&](WORD a,BYTE b){c->writeCpu(a,b);},
        [&](unsigned a){return c->readPhysical(a);},
        [&](unsigned a,BYTE b){c->writePhysical(a,b);},setup,
        [&]{return unsigned(c->readCpu(base+2))*256+c->readCpu(base+3);},
        ch,side,timed,pio);
}
static bool strict8088(unsigned ch,unsigned side,bool timed,bool pio) {
    Machine m;auto card=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* c=card.get();m.addBoard(std::move(card));auto& b=c->bus();
    auto setup=[&](unsigned addr,unsigned count,bool wr,bool usePio) {
        b.writeIo(0x1c,0);
        b.writeIo(WORD(0x10+ch*2),BYTE(addr));
        b.writeIo(WORD(0x10+ch*2),BYTE(addr>>8));
        b.writeIo(WORD(0x11+ch*2),BYTE(count-1));
        b.writeIo(WORD(0x11+ch*2),BYTE((count-1)>>8));
        b.writeIo(WORD(0x20+ch),0);
        b.writeIo(0x1b,BYTE((wr?0x48:0x44)+ch));
        b.writeIo(0x1a,BYTE((usePio?4:0)+ch));
    };
    return strictTypeIII(m,[&](WORD a){return b.readIo(a);},
        [&](WORD a,BYTE v){b.writeIo(a,v);},
        [&](unsigned a){return b.readRam(a);},
        [&](unsigned a,BYTE v){b.writeMemory(a,v);},setup,
        [&]{return unsigned(WORD(b.dmaChannel(ch).count+1));},
        ch,side,timed,pio);
}

int main() {
    for(unsigned ch=0;ch<2;++ch) {
        if(int r=shared(ch))return 10+ch*10+r;
        for(int timed=0;timed<2;++timed) {
            if(int r=cpu6809(ch,timed!=0))return 40+ch*20+timed*10+r;
            if(int r=cpu8088(ch,timed!=0))return 100+ch*20+timed*10+r;
        }
    }
    for(unsigned ch=0;ch<2;++ch)for(unsigned side=0;side<=ch;++side)
        for(bool timed:{false,true})for(bool pio:{false,true}) {
            std::fprintf(stderr,"Type III ch=%u side=%u timed=%d pio=%d\n",ch,side,timed,pio);
            if(!strict6809(ch,side,timed,pio))return 201;
            if(!strict8088(ch,side,timed,pio))return 202;
        }
    return 0;
}
