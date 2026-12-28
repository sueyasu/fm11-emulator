// FDC-3: MB8877A Type II command bits (m/S/E/C/a0) and status
// classification (NOT READY, write protect/fault, record type,
// Record Not Found, ID/data CRC, Lost Data) across both CPU
// adapters, both controllers and fast/timed modes.
#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <cstdio>
#include <algorithm>
#include <memory>
#include <vector>

#define CHECK(expr) do {if(!(expr)) {std::fprintf(stderr,"line %d: %s\n",__LINE__,#expr);return false;}} while(0)

// FM-11 D88 with a per-sector mark/status override on track 0 side 0.
// marks[sector] = {header +7, header +8}; sector data filled with
// the sector number.
static std::vector<BYTE> d88(unsigned ch,
                             const std::vector<std::pair<BYTE,BYTE>>& marks={}) {
    const unsigned tracks=ch?77:40, sectors=ch?26:16;
    std::vector<BYTE> d(0x2b0,0);
    d[0x1b]=ch?0x20:0x00;
    auto put16=[&](std::size_t a,unsigned n){d[a]=BYTE(n);d[a+1]=BYTE(n>>8);};
    auto put32=[&](std::size_t a,unsigned n){
        for(unsigned i=0;i<4;++i)d[a+i]=BYTE(n>>(8*i));};
    for(unsigned t=0;t<tracks*2;++t) {
        put32(0x20+4*t,unsigned(d.size()));
        const unsigned length=(ch && t==0)?128:256;
        for(unsigned sec=1;sec<=sectors;++sec) {
            const auto a=d.size();d.resize(a+16+length,0);
            std::fill_n(d.begin()+a+16,length,BYTE(sec));
            d[a]=BYTE(t/2);d[a+1]=BYTE(t%2);d[a+2]=BYTE(sec);
            d[a+3]=BYTE(length==128?0:1);
            put16(a+4,sectors);
            d[a+6]=BYTE((ch && t==0)?0x40:0); // FM boot track on 2HD
            if(t==0 && sec<=marks.size()) {
                d[a+7]=marks[sec-1].first;
                d[a+8]=marks[sec-1].second;
            }
            put16(a+14,length);
        }
    }
    put32(0x1c,unsigned(d.size()));
    return d;
}

static bool coreMarks() {
    // sec1 deleted (+7), sec2 deleted (+8=10h), sec3 data CRC,
    // sec4 ID CRC, sec5 ID mark missing, sec6 data mark missing,
    // sec7 deleted + data CRC.
    const std::vector<std::pair<BYTE,BYTE>> marks={
        {0x10,0},{0,0x10},{0,0xb0},{0,0xa0},{0,0xe0},{0,0xf0},{0x10,0xb0}};
    FloppyDevice f;
    f.loadD88(d88(0,marks)); // B0/E0/F0/10h images must mount
    CHECK(f.sectorReadStatus(0,0,0,1)==0x20);
    CHECK(f.sectorReadStatus(0,0,0,2)==0x20);
    CHECK(f.sectorReadStatus(0,0,0,3)==0x08);
    CHECK(f.sectorReadStatus(0,0,0,7)==0x28);
    CHECK(f.sectorReadStatus(0,0,0,8)==0);
    // READ ADDRESS transfers the ID even if its CRC is bad; it
    // does not report data CRC/deleted marks or the missing data AM.
    FloppyDevice a;
    a.loadD88(d88(0,marks));
    a.enableHardwareControl(true);a.writeRegister(0x1d,0x80);
    for(unsigned r:{3u,4u,6u}) {
        CHECK(a.beginReadAddress(0,0,0,0,r));
        const BYTE field[]={0xfe,0,0,BYTE(r),1};
        const auto crc=FloppyDevice::trackCrc(field,5,true)^(r==4?1:0);
        CHECK(a.transferRead(0)==0 && a.transferRead(0)==0);
        CHECK(a.transferRead(0)==r && a.transferRead(0)==1);
        CHECK(a.transferRead(0)==BYTE(crc>>8) && a.transferRead(0)==BYTE(crc));
        CHECK(a.transferStatus(0)==(r==4?8:0));
        CHECK(a.registerValue(0x1a)==0);
    }
    CHECK(!a.beginReadAddress(0,0,0,0,5) && a.transferStatus(0)==0x10);
    // Successive fast READ ADDRESS requests advance to the next ID.
    for(unsigned r:{1u,2u,3u,4u,6u}) {
        CHECK(a.beginReadAddress(0,0,0,0));
        a.transferRead(0);a.transferRead(0);
        CHECK(a.transferRead(0)==r);
        for(unsigned n=0;n<3;++n)a.transferRead(0);
    }
    // ID CRC / missing ID mark cannot match; data CRC transfers.
    std::size_t off=0;
    CHECK(!f.sectorOffset(0,0,0,4,0,off) && !f.sectorOffset(0,0,0,5,0,off));
    CHECK(f.sectorOffset(0,0,0,3,0,off));
    CHECK(f.typeIIFailureStatus(0,0,0,0,4)==0x18); // RNF + ID CRC
    CHECK(f.typeIIFailureStatus(0,0,0,0,99)==0x18); // bad ID encountered
    CHECK(f.typeIIFailureStatus(0,3,0,0,1)==0x80); // no media
    // Data mark missing: read has no data field, write rewrites it.
    CHECK(!f.beginSector(0,0,0,6,0,false,0x80));
    CHECK(f.transferStatus(0)==0x18);
    CHECK(f.beginSector(0,0,0,6,0,true,0xa0));
    for(unsigned i=0;i<256;++i)f.transferWrite(0,0x5a);
    CHECK(f.transferStatus(0)==0 && f.sectorMark(0,0,0,6)==0);
    CHECK(f.beginSector(0,0,0,6,0,false,0x80));
    CHECK(f.transferRead(0)==0x5a);
    // Deleted + data CRC read: data transfers, status 28h at the end.
    CHECK(f.beginSector(0,0,0,7,0,false,0x80));
    for(unsigned i=0;i<256;++i)(void)f.transferRead(0);
    CHECK(f.transferStatus(0)==0x28);
    // Writing a0=1 records the deleted mark and clears data CRC;
    // the D88 header change persists through the image writer.
    std::vector<BYTE> persisted;
    bool sectorPersisted=false;
    f.setImageWriter([&](unsigned,unsigned,const std::vector<BYTE>& img){
        persisted=img;return true;});
    f.setSectorWriter([&](unsigned,unsigned,std::size_t,const BYTE*,std::size_t){
        sectorPersisted=true;return true;});
    CHECK(f.beginSector(0,0,0,3,0,true,0xa1));
    for(unsigned i=0;i<256;++i)f.transferWrite(0,0xa5);
    CHECK(f.transferStatus(0)==0);
    CHECK(f.sectorDeleted(0,0,0,3) && f.sectorMark(0,0,0,3)==0);
    CHECK(!persisted.empty() && !sectorPersisted);
    // Reloading the persisted container keeps the mark.
    FloppyDevice g;g.loadD88(persisted);
    CHECK(g.sectorReadStatus(0,0,0,3)==0x20);
    CHECK(g.sectorReadStatus(0,0,0,1)==0x20);
    // Host persistence failure is Write Fault, not RNF, and the
    // in-memory mark must not change.
    f.setImageWriter([](unsigned,unsigned,const std::vector<BYTE>&){return false;});
    CHECK(f.beginSector(0,0,0,8,0,true,0xa1));
    for(unsigned i=0;i<256;++i)f.transferWrite(0,0x11);
    CHECK(f.transferStatus(0)==0x20 && !f.sectorDeleted(0,0,0,8));
    return true;
}

static bool coreTimed() {
    const std::vector<std::pair<BYTE,BYTE>> marks={
        {0x10,0},{0,0},{0,0xb0},{0,0xa0}};
    FloppyDevice f;
    f.loadD88(d88(0,marks));
    f.enableHardwareControl(true);f.enableSeekTiming(true);
    f.writeInterface(0x1d,0x80);
    f.advanceSeekNanoseconds(FloppyDevice::miniSpinupDelayNs);
    const auto rev=FloppyDevice::revolutionNanoseconds(0);
    BYTE cmd=0;bool done=false;
    // ID CRC sector: RNF + CRC after the five-revolution search.
    CHECK(f.beginTypeII(0,0,0,0,4,0x80));
    f.advanceSeekNanoseconds(5*rev);
    CHECK(f.takeTypeIIEvent(0,cmd,done) && done && f.typeIIResult(0)==0x18);
    // No media: NOT READY without a search.
    CHECK(f.beginTypeII(0,3,0,0,1,0x80));
    CHECK(f.nextTypeIIEventNanoseconds()==0);
    CHECK(f.takeTypeIIEvent(0,cmd,done) && done && f.typeIIResult(0)==0x80);
    // Side compare: S=1/C=1 against side latch 0 cannot match.
    CHECK(f.beginTypeII(0,0,0,0,2,0x8a));
    f.advanceSeekNanoseconds(5*rev);
    CHECK(f.takeTypeIIEvent(0,cmd,done) && done &&
          (f.typeIIResult(0)&0x10)!=0);
    CHECK(f.beginTypeII(0,0,0,0,2,0x82)); // S=0/C=1 matches
    f.advanceSeekNanoseconds(f.nextTypeIIEventNanoseconds());
    CHECK(f.takeTypeIIEvent(0,cmd,done) && !done);
    CHECK(f.beginSector(0,0,0,2,0,false,0x82));
    f.startTypeIIBytePacing(0);
    for(unsigned i=0;i<256;++i) {
        if(i)f.advanceSeekNanoseconds(32000);
        CHECK(f.transferRead(0)==2);
        CHECK(f.acceptTypeIIByte(0));
    }
    f.advanceSeekNanoseconds(rev);
    CHECK(f.takeTypeIIEvent(0,cmd,done) && done && f.typeIIResult(0)==0);
    // E bit: no ID arrival before the 30 ms (1 MHz) settling delay.
    CHECK(f.beginTypeII(0,0,0,0,2,0x84));
    f.advanceSeekNanoseconds(29999999);
    CHECK(!f.typeIIReady());
    f.advanceSeekNanoseconds(rev);
    CHECK(f.takeTypeIIEvent(0,cmd,done) && !done);
    f.cancelTypeII(0);f.finishTransfer(0);
    // Multi-record: a deleted mark does not stop the command, a
    // data CRC does.
    CHECK(f.beginTypeII(0,0,0,0,1,0x90));
    for(unsigned sec=1;sec<=3;++sec) {
        f.advanceSeekNanoseconds(f.nextTypeIIEventNanoseconds());
        CHECK(f.takeTypeIIEvent(0,cmd,done) && !done);
        CHECK(f.beginSector(0,0,0,sec,0,false,0x90));
        f.startTypeIIBytePacing(0);
        for(unsigned i=0;i<256;++i) {
            if(i)f.advanceSeekNanoseconds(32000);
            (void)f.transferRead(0);
            CHECK(f.acceptTypeIIByte(0));
        }
        f.advanceSeekNanoseconds(rev);
        CHECK(f.takeTypeIIEvent(0,cmd,done) && done);
        if(sec<3)CHECK(f.continueMultiTypeII(0,true));
    }
    CHECK(f.typeIIResult(0)==0x08);
    CHECK(!f.continueMultiTypeII(0,true));
    return true;
}

struct Adapter {
    Machine m;
    std::unique_ptr<Main6809Board> a=std::make_unique<Main6809Board>();
    std::unique_ptr<Main8088Board> b=std::make_unique<Main8088Board>(CpuType::I8088);
    Main6809Board* p=a.get();Main8088Board* q=b.get();
    bool x86,timed;unsigned ch;
    std::shared_ptr<FloppyDevice> f;
    WORD base,select;
    Adapter(bool x,bool t,unsigned c):x86(x),timed(t),ch(c) {
        if(x86)m.addBoard(std::move(b));else m.addBoard(std::move(a));
        f=m.systemBoard().floppyDevice();
        if(ch)f->loadD882hd(d88(1));else f->loadD88(d88(0));
        m.reset();f->enableHardwareControl(true);f->enableSeekTiming(timed);
        base=ch?0xfd30:0xfd18;select=ch?0xfd35:0xfd1d;
        w(select,ch?0:0x80);w(ch?0xfd34:0xfd1c,0);
        tick(FloppyDevice::miniSpinupDelayNs);
    }
    void w(WORD addr,BYTE v){if(x86)q->bus().writeIo(addr,v);else p->writeCpu(addr,v);}
    BYTE r(WORD addr){return x86?q->bus().readIo(addr):p->readCpu(addr);}
    void tick(std::uint64_t ns){if(timed || f->typeIIClockActive())m.advanceTimeNanoseconds(ns);}
    BYTE mem(unsigned addr){return x86?q->bus().readRam(addr):p->readPhysical(addr);}
    void fill(unsigned addr,BYTE v,unsigned n){
        for(unsigned i=0;i<n;++i)
            if(x86)q->bus().writeMemory(addr+i,v);else p->writePhysical(addr+i,v);
    }
    void dma(bool write,unsigned count) {
        if(x86) {
            auto& bus=q->bus();
            bus.writeIo(0x1c,0);
            bus.writeIo(WORD(0x10+ch*2),0);bus.writeIo(WORD(0x10+ch*2),0x40);
            bus.writeIo(WORD(0x11+ch*2),BYTE(count-1));
            bus.writeIo(WORD(0x11+ch*2),BYTE((count-1)>>8));
            bus.writeIo(WORD(0x20+ch),0);
            bus.writeIo(0x1b,BYTE((write?0x48:0x44)+ch));
            bus.writeIo(0x1a,BYTE(ch)); // unmask
        } else {
            const WORD addr=ch?0xfd44:0xfd40,cnt=ch?0xfd46:0xfd42;
            w(addr,0x40);w(WORD(addr+1),0);
            w(cnt,BYTE(count>>8));w(WORD(cnt+1),BYTE(count));
            w(ch?0xfd95:0xfd94,0);
            w(ch?0xfd51:0xfd50,BYTE(4|(write?1:0)));
        }
    }
    BYTE command(BYTE c,unsigned sector,bool write,unsigned count=256) {
        w(base+1,0);w(base+2,BYTE(sector));
        dma(write,count);
        w(base,c);
        tick(2000000000ULL);
        return r(base);
    }
};

// 2D DMA must use the selected record length, including a duplicate
// ID whose recorded H differs from the physical side. Run all adapters.
static bool mixedDma(bool x86,bool timed) {
    Adapter t(x86,timed,0);
    std::vector<BYTE> image(0x2b0,0);
    image[0x20]=0xb0;image[0x21]=2;
    for(unsigned i=0;i<2;++i) {
        const unsigned len=i?512:128;
        const auto pos=image.size();image.resize(pos+16+len,0);
        image[pos+1]=BYTE(i);image[pos+2]=7;
        image[pos+3]=BYTE(i?2:0);image[pos+4]=2;
        image[pos+14]=BYTE(len);image[pos+15]=BYTE(len>>8);
        std::fill_n(image.begin()+pos+16,len,BYTE(i?0x55:0x33));
    }
    for(unsigned i=0;i<4;++i)image[0x1c+i]=BYTE(image.size()>>(8*i));
    t.f->loadD88(image);
    t.fill(0x4000,0xcc,1024);
    CHECK(t.command(0x8a,7,false,512)==0);
    CHECK(t.mem(0x4000)==0x55 && t.mem(0x41ff)==0x55 && t.mem(0x4200)==0xcc);
    t.fill(0x4000,0xa5,512);
    CHECK(t.command(0xaa,7,true,512)==0);
    t.fill(0x4000,0,512);
    CHECK(t.command(0x8a,7,false,512)==0 && t.mem(0x41ff)==0xa5);
    CHECK(t.command(0x82,7,false,128)==0 && t.mem(0x407f)==0x33);
    // Short DMA read must report the selected duplicate's status.
    auto updated=t.f->image2d();
    updated[0x2b0+16+128+7]=0x10;
    updated[0x2b0+16+128+8]=0xb0;
    t.f->loadD88(updated);
    CHECK(t.command(0x8a,7,false,256)==0x2c);
    return true;
}

static bool adapter(bool x86,bool timed,unsigned ch) {
    Adapter t(x86,timed,ch);
    const unsigned length=ch?128:256; // 2HD boot track sectors
    // Plain read, then side-compare mismatch/match.
    t.fill(0x4000,0,length);
    CHECK(t.command(0x80,1,false,length)==0 && t.mem(0x4000)==1);
    CHECK((t.command(0x8a,1,false,length)&0x10)!=0);
    CHECK(t.command(0x82,1,false,length)==0 && t.mem(0x4000)==1);
    // Deleted mark write/read round trip through status bit 5.
    t.fill(0x4000,0x77,length);
    CHECK(t.command(0xa1,2,true,length)==0);
    t.fill(0x4000,0,length);
    CHECK(t.command(0x80,2,false,length)==0x20 && t.mem(0x4000)==0x77);
    t.fill(0x4000,0x78,length);
    CHECK(t.command(0xa0,2,true,length)==0);
    CHECK(t.command(0x80,2,false,length)==0 && t.mem(0x4000)==0x78);
    // E delay: BUSY for at least the settling time when timed.
    t.w(t.base+1,0);t.w(t.base+2,1);t.dma(false,length);
    t.w(t.base,0x84);
    if(timed) {
        t.tick((ch?15000000ULL:30000000ULL)-1);
        CHECK((t.r(t.base)&1)!=0);
        t.tick(2000000000ULL);
    }
    CHECK(t.r(t.base)==0 && t.mem(0x4000)==1);
    // No media in drive 2: NOT READY in every mode/adapter.
    t.w(t.select,BYTE((ch?0:0x80)|2));
    CHECK(t.command(0x80,1,false,length)==0x80);
    t.w(t.select,ch?0:0x80);
    return true;
}

static bool pio8088(unsigned ch) {
    Adapter t(true,false,ch);
    const unsigned length=ch?128:256;
    auto& bus=t.q->bus();
    bus.writeIo(0x1a,BYTE(4|ch)); // mask DMA: guest uses PIO
    t.w(t.base+1,0);t.w(t.base+2,3);
    t.w(t.base,0x90); // multi-record read
    CHECK(t.r(t.base)==0x03);
    const unsigned last=ch?26:16;
    for(unsigned sec=3;sec<=last;++sec)
        for(unsigned i=0;i<length;++i)
            CHECK(t.r(WORD(t.base+3))==BYTE(sec));
    // Past the last ID the command ends with Record Not Found and
    // SCR one past the final sector, not with success.
    CHECK(t.r(t.base)==0x10);
    CHECK(t.r(t.base+2)==last+1);
    // PIO write with deleted mark, read back through PIO.
    t.w(t.base+2,5);t.w(t.base,0xa1);
    CHECK(t.r(t.base)==0x03);
    for(unsigned i=0;i<length;++i)t.w(WORD(t.base+3),0x66);
    CHECK(t.r(t.base)==0);
    bus.writeIo(0x1a,BYTE(4|ch));
    t.w(t.base+2,5);t.w(t.base,0x80);
    for(unsigned i=0;i<length;++i)CHECK(t.r(WORD(t.base+3))==0x66);
    CHECK(t.r(t.base)==0x20);
    return true;
}

static bool shortDma8088(unsigned ch) {
    Adapter t(true,false,ch);
    const unsigned length=ch?128:256;
    // Short DMA read: DMA ends at its count, the FDC finishes the
    // data field and reports Lost Data for the unserviced bytes.
    t.fill(0x4000,0xaa,length);
    CHECK(t.command(0x80,1,false,length/2)==0x04);
    CHECK(t.mem(0x4000)==1 && t.mem(0x4000+length/2)==0xaa);
    // Short DMA write: supplied bytes plus zero padding are written.
    t.fill(0x4000,0x55,length);
    CHECK(t.command(0xa0,1,true,length/2)==0x04);
    t.fill(0x4000,0,length);
    CHECK(t.command(0x80,1,false,length)==0 && t.mem(0x4000)==0x55 &&
          t.mem(0x4000+length/2)==0);
    // Wrong-direction DMA: Lost Data, memory untouched.
    t.fill(0x4000,0xaa,length);
    t.w(t.base+1,0);t.w(t.base+2,1);t.dma(true,length); // mem->I/O
    t.w(t.base,0x80); // READ SECTOR needs I/O->mem
    CHECK(t.r(t.base)==0x04 && t.mem(0x4000)==0xaa);
    return true;
}

// DMA terminal count must not end a multi-record command. Without
// FORCE INTERRUPT it runs unserviced to the track end and ends with
// Record Not Found + Lost Data; with FORCE INTERRUPT the guest ends
// it at the DMA boundary, as real drivers do.
static bool multiDmaSeparation(bool x86,bool timed,unsigned ch) {
    Adapter t(x86,timed,ch);
    const unsigned length=ch?128:256;
    const unsigned last=ch?26:16;
    t.fill(0x4000,0,2*length);
    CHECK(t.command(0x90,1,false,2*length)==0x14);
    CHECK(t.mem(0x4000)==1 && t.mem(0x4000+length)==2);
    CHECK(t.r(WORD(t.base+2))==last+1);
    {
        Adapter u(x86,timed,ch);
        u.fill(0x4000,0,2*length);
        u.w(u.base+1,0);u.w(u.base+2,1);u.dma(false,2*length);
        u.w(u.base,0x90);
        u.tick(400000000ULL); // DMA done, FDC still searching onward
        CHECK(u.mem(0x4000)==1 && u.mem(0x4000+length)==2);
        CHECK((u.r(u.base)&1)!=0); // BUSY survives DMA terminal count
        u.w(u.base,0xd0); // FORCE INTERRUPT ends the command
        CHECK((u.r(u.base)&1)==0);
    }
    return true;
}

static bool missedBytes() {
    FloppyDevice f;
    auto img=d88(0,{{0x10,0xb0}});
    img[0x2b0+16]=0x11;img[0x2b0+17]=0x22;img[0x2b0+18]=0x33;
    f.loadD88(img);f.enableSeekTiming(true);
    BYTE cmd=0;bool done=false;
    auto start=[&](BYTE c) {
        return f.beginTypeII(0,0,0,0,1,c) &&
            (f.advanceSeekNanoseconds(f.nextTypeIIEventNanoseconds()),true) &&
            f.takeTypeIIEvent(0,cmd,done) && !done &&
            f.beginSector(0,0,0,1,0,(c&0x20)!=0,c);
    };
    CHECK(start(0x80));f.startTypeIIBytePacing(0);
    CHECK(f.transferRead(0)==0x11 && f.acceptTypeIIByte(0));
    f.advanceSeekNanoseconds(64000);
    CHECK(f.typeIIByteReady(0) && f.typeIILostData(0));
    CHECK(f.transferRead(0)==0x33 && f.acceptTypeIIByte(0));
    f.cancelTypeII(0);f.finishTransfer(0);
    CHECK(start(0xb0));f.startTypeIIBytePacing(0);
    f.advanceSeekNanoseconds(22*32000-1);
    CHECK(!f.typeIIReady() && f.typeIIByteReady(0));
    f.advanceSeekNanoseconds(1);
    CHECK(f.takeTypeIIEvent(0,cmd,done) && done && f.typeIIResult(0)==4);
    CHECK(!f.continueMultiTypeII(0));
    CHECK(f.raw2d()[0]==0x11 && f.sectorReadStatus(0,0,0,1)==0x28);
    CHECK(start(0xa0));f.startTypeIIBytePacing(0);
    f.transferWrite(0,0x55);CHECK(f.acceptTypeIIByte(0));
    f.advanceSeekNanoseconds(24*32000);
    CHECK(f.typeIIByteReady(0) && f.typeIILostData(0));
    f.transferWrite(0,0x77);CHECK(f.acceptTypeIIByte(0));
    f.advanceSeekNanoseconds(20000000);
    CHECK(f.takeTypeIIEvent(0,cmd,done) && done && f.typeIIResult(0)==4);
    CHECK(f.raw2d()[0]==0x55 && f.raw2d()[1]==0 && f.raw2d()[2]==0x77);
    return true;
}
static bool writeBoundary(bool x86,bool timed,unsigned ch) {
    Adapter t(x86,timed,ch);
    const unsigned n=ch?128:256;
    t.fill(0x4000,0x75,n);
    t.w(t.base+1,0);t.w(t.base+2,1);t.dma(false,n);
    t.w(t.base,0xa0);t.tick(1000000000);
    CHECK(t.r(t.base)==4);
    CHECK(t.command(0x80,1,false,n)==0 && t.mem(0x4000)==1);
    t.fill(0x4000,0x75,n);
    t.w(t.base+2,1);t.dma(true,n);t.w(t.base,0xb0);
    for(unsigned i=0;i<10000 && t.r(t.base+2)==1;++i)
        t.tick(std::max<std::uint64_t>(1,t.f->nextTypeIIEventNanoseconds()));
    CHECK(t.r(t.base+2)==2 && (t.r(t.base)&1));
    t.w(t.base,0xd0);
    CHECK(!(t.r(t.base)&1));
    CHECK(t.command(0x80,1,false,n)==0 && t.mem(0x4000)==0x75);
    CHECK(t.command(0x80,2,false,n)==0 && t.mem(0x4000)==2);
    t.fill(0x4000,0x76,n);
    CHECK(t.command(0xb0,1,true,n)==4 && t.r(t.base+2)==2);
    CHECK(t.command(0x80,2,false,n)==0 && t.mem(0x4000)==2);
    if(!ch) {
        // Motor stop while a PIO sector is pending clears BUSY/DRQ.
        if(x86)t.w(0x1a,4);else t.w(0xfd50,0);
        t.w(t.base+2,1);t.w(t.base,0x80);
        if(timed)t.tick(t.f->nextTypeIIEventNanoseconds());
        CHECK(t.r(0xfd1f)&0x80);
        t.w(t.select,0);
        CHECK((t.r(0xfd1f)&0xc0)==0x40);
        CHECK(t.r(t.base)==0x80);
    }
    // Disabled drive must not appear ready in compatibility mode.
    t.f->enableHardwareControl(false);t.w(t.select,0x40);
    CHECK(t.command(0x80,1,false,n)==0x80);
    return true;
}

int main() {
    for(bool x86:{false,true})for(bool timed:{false,true})
        if(!mixedDma(x86,timed))return 90;
    if(!coreMarks())return 1;
    if(!coreTimed())return 2;
    if(!missedBytes())return 3;
    for(unsigned x86=0;x86<2;++x86)
        for(unsigned timed=0;timed<2;++timed)
            for(unsigned ch=0;ch<2;++ch)
                if(!adapter(x86!=0,timed!=0,ch))return 10+x86*4+timed*2+ch;
    for(unsigned ch=0;ch<2;++ch) {
        if(!pio8088(ch))return 20+ch;
        if(!shortDma8088(ch))return 30+ch;
    }
    for(unsigned x86=0;x86<2;++x86)
        for(unsigned timed=0;timed<2;++timed)
            for(unsigned ch=0;ch<2;++ch)
                if(!multiDmaSeparation(x86!=0,timed!=0,ch))
                    return 40+x86*4+timed*2+ch;
    for(unsigned x86=0;x86<2;++x86)
        for(unsigned timed=0;timed<2;++timed)
            for(unsigned ch=0;ch<2;++ch)
                if(!writeBoundary(x86!=0,timed!=0,ch))
                    return 50+x86*4+timed*2+ch;
    return 0;
}
