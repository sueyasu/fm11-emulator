#include "FloppyDevice.h"
#include "Machine.h"
#include "Main6809Board.h"
#include <cstdio>
#include <memory>
#include <vector>

// FDC completion must reach the CPU IRQ aggregator, not just the
// polled FD1F/FD37 register. Masking a source must not discard it.
static int check(unsigned ch,bool timed) {
    Machine m;
    auto card=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto* cpu=card.get();
    m.addBoard(std::move(card));
    auto f=m.systemBoard().floppyDevice();
    if(ch)f->load2hd(std::vector<BYTE>(77u*2*26*256,0x5a));
    else f->load2d(std::vector<BYTE>(40u*2*16*256,0x5a));
    m.reset();
    f->enableSeekTiming(timed);
    const WORD cmd=ch?0xfd30:0xfd18, data=ch?0xfd33:0xfd1b;
    const WORD track=ch?0xfd31:0xfd19, sector=ch?0xfd32:0xfd1a;
    const WORD ack=ch?0xfd37:0xfd1f, mask=ch?0xfd2c:0xfd02;
    const BYTE enable=ch?0x08:0x20, source=ch?0x20:0x08;
    const WORD ctl=ch?0xfd51:0xfd50, addr=ch?0xfd44:0xfd40;
    const WORD cnt=ch?0xfd46:0xfd42;
    cpu->writeCpu(0xfd02,0);
    cpu->writeCpu(0xfd2c,0);
    cpu->writeCpu(0xfd55,0);
    cpu->writeCpu(ch?0xfd35:0xfd1d,0);
    cpu->writeCpu(ch?0xfd34:0xfd1c,0);
    auto pending=[&] {
        return cpu->irqPending() &&
               (cpu->readCpu(0xfd03)&source) &&
               (!ch || !(cpu->readCpu(0xfd2c)&0x40));
    };
    auto acknowledge=[&] {
        if(!(cpu->readCpu(ack)&0x40) || !cpu->irqPending())return false;
        (void)cpu->readCpu(cmd);
        return !(cpu->readCpu(ack)&0x40) && !cpu->irqPending() && !(cpu->readCpu(0xfd03)&source);
    };
    auto finish=[&] {
        if(timed)m.advanceTimeNanoseconds(500000000);
    };
    cpu->writeCpu(cmd,0x08); // RESTORE while masked
    finish();
    if(cpu->irqPending())return 1;
    cpu->writeCpu(mask,enable);
    if(!pending())return 2;
    cpu->writeCpu(mask,0);
    if(cpu->irqPending())return 3;
    cpu->writeCpu(mask,enable);
    if(!pending() || !acknowledge())return 4;
    cpu->writeCpu(data,1);
    cpu->writeCpu(cmd,0x10); // SEEK
    if(timed && cpu->irqPending())return 5;
    finish();
    if(cpu->readCpu(track)!=1 || !pending() || !acknowledge())return 6;
    finish();
    if(cpu->irqPending())return 7; // no reassertion after ACK
    cpu->writeCpu(cmd,0x70); // STEP OUT with track update
    finish();
    if(cpu->readCpu(track)!=0 || !pending() || !acknowledge())return 8;

    // DMA read and write, and a failed sector command. DMA completion
    // IRQ is disabled: the only enabled source is the FDC itself.
    for(bool writing:{false,true}) {
        cpu->writeCpu(sector,1);
        cpu->writeCpu(addr,0x40);cpu->writeCpu(addr+1,0);
        cpu->writeCpu(cnt,1);cpu->writeCpu(cnt+1,0);
        cpu->writeCpu(ch?0xfd95:0xfd94,0);
        for(unsigned i=0;i<256;++i)
            cpu->writePhysical(0x4000+i,0x6b);
        cpu->writeCpu(ctl,writing?5:4);
        cpu->writeCpu(cmd,writing?0xa0:0x80);
        finish();
        if(!pending() || !acknowledge())return writing?10:9;
    }
    cpu->writeCpu(sector,0xff);
    cpu->writeCpu(cmd,0x80);
    if(timed)m.advanceTimeNanoseconds(1200000000);
    if(!pending() || !acknowledge())return 11;
    cpu->writeCpu(cmd,0xd0);
    if(cpu->irqPending())return 12;

    // Fast PIO must not interrupt at command dispatch, or during the
    // data field. READ ADDRESS is a six-byte FIFO rather than a sector.
    if(!timed) {
        for(BYTE command:{BYTE(0x80),BYTE(0xa0),BYTE(0xc0)}) {
            cpu->writeCpu(sector,1);
            cpu->writeCpu(ctl,0);
            cpu->writeCpu(cmd,command);
            if(cpu->irqPending() || (cpu->readCpu(ack)&0x40))return 13;
            const unsigned n=command==0xc0?6:256;
            for(unsigned i=0;i<n;++i) {
                if(command==0xa0)cpu->writeCpu(data,0x7c);
                else (void)cpu->readCpu(data);
                if(i+1<n && cpu->irqPending())return 14;
            }
            if(!pending() || !acknowledge())return 15;
        }
        cpu->writeCpu(cmd,0x08);
        if(!pending())return 16;
        cpu->writeCpu(cmd,0xd0);
        if(cpu->irqPending())return 17;
    }
    return 0;
}

int main() {
    for(unsigned ch=0;ch<2;++ch)
        for(bool timed:{false,true})
            if(int r=check(ch,timed)) {
                std::fprintf(stderr,"FDC IRQ ch=%u timed=%d check=%d\n",ch,int(timed),r);
                return 1;
            }
    return 0;
}
