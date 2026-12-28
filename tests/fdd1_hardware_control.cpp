#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <cstdio>
#include <memory>
#include <vector>

static bool require(bool value,const char* what) {
    if(!value)std::fprintf(stderr,"FAIL: %s\n",what);
    return value;
}
static std::vector<BYTE> d88() {
    std::vector<BYTE> out(0x2b0);
    out[0x1b]=0x20;
    auto put32=[&](unsigned at,unsigned n) {
        for(unsigned i=0;i<4;++i)out[at+i]=BYTE(n>>(8*i));
    };
    for(unsigned t=0;t<154;++t) {
        put32(0x20+t*4,unsigned(out.size()));
        const unsigned length=t==0?128:256;
        for(unsigned sec=1;sec<=26;++sec) {
            const auto h=out.size();
            out.resize(h+16+length,0);
            out[h]=BYTE(t/2);out[h+1]=BYTE(t%2);
            out[h+2]=BYTE(sec);out[h+3]=BYTE(t!=0);
            out[h+4]=26;out[h+6]=BYTE(t?0:0x40);
            out[h+14]=BYTE(length);out[h+15]=BYTE(length>>8);
            std::fill_n(out.begin()+h+16,length,BYTE(0x50+t));
        }
    }
    put32(0x1c,unsigned(out.size()));
    return out;
}
static int checkAdapter(bool x86,bool timed) {
    Machine m;
    auto b9=std::make_unique<Main6809Board>();
    auto* a=b9.get();if(!x86)m.addBoard(std::move(b9));
    auto b8=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* b=b8.get();if(x86)m.addBoard(std::move(b8));
    auto f=m.systemBoard().floppyDevice();
    f->load2d(std::vector<BYTE>(40u*2*16*256,0x61));
    f->loadD882hd(d88());m.reset();f->enableHardwareControl(true);f->enableSeekTiming(timed);
    auto w=[&](WORD p,BYTE v) {if(x86)b->bus().writeIo(p,v);else a->writeCpu(p,v);};
    auto r=[&](WORD p) {return x86?b->bus().readIo(p):a->readCpu(p);};
    auto dma=[&](unsigned ch,unsigned count) {
        if(x86) {
            w(0x1c,0);w(WORD(0x10+ch*2),0);w(WORD(0x10+ch*2),0x40);
            w(WORD(0x11+ch*2),BYTE(count-1));w(WORD(0x11+ch*2),BYTE((count-1)>>8));
            w(WORD(0x20+ch),0);w(0x1b,BYTE(0x44+ch));w(0x1a,BYTE(ch));
        } else {
            const WORD addr=ch?0xfd44:0xfd40,cnt=ch?0xfd46:0xfd42;
            w(addr,0x40);w(addr+1,0);w(cnt,BYTE(count>>8));w(cnt+1,BYTE(count));
            w(ch?0xfd95:0xfd94,0);w(ch?0xfd51:0xfd50,4);
        }
    };
    auto cmd=[&](WORD p) {w(p,0x80);if(timed)m.advanceTimeNanoseconds(1000000000ULL);};
    auto data=[&](){return x86?b->bus().readRam(0x4000):a->readPhysical(0x4000);};
    w(0xfd1d,0);w(0xfd1a,1);dma(0,256);cmd(0xfd18);
    if(!require((r(0xfd18)&0x80)!=0,"mini motor off -> NOT READY"))return 1;
    w(0xfd1d,0x80);dma(0,256);cmd(0xfd18);
    if(!require(r(0xfd18)==0 && data()==0x61,"mini motor on -> sector read"))return 2;
    w(0xfd35,0);w(0xfd31,0);w(0xfd32,1);w(0xfd34,0x40);
    dma(1,128);cmd(0xfd30);
    if(!require((r(0xfd30)&0x10)!=0,"MFM cannot read FM boot ID"))return 3;
    w(0xfd34,0);dma(1,128);cmd(0xfd30);
    if(!require(r(0xfd30)==0 && data()==0x50,"FM boot read"))return 4;
    w(0xfd34,1);dma(1,256);cmd(0xfd30);
    if(!require((r(0xfd30)&0x10)!=0,"FM cannot read MFM data ID"))return 5;
    w(0xfd34,0x41);dma(1,256);cmd(0xfd30);
    if(!require(r(0xfd30)==0 && data()==0x51,"MFM data read"))return 6;
    return 0;
}
static int mechanical() {
    FloppyDevice f;f.load2d(std::vector<BYTE>(40u*2*16*256,0x61));
    f.loadD882hd(d88());f.enableHardwareControl(true);f.enableSeekTiming(true);
    const auto startup=FloppyDevice::miniSpinupDelayNs;
    if(!require(!f.mediaReady(0,0) && !f.indexPulse(0,0),"motor initially stopped"))return 1;
    f.forceInterrupt(0,0,0xd1);
    f.writeInterface(0x1d,0x80);
    if(!require(!f.mediaReady(0,0) && f.nextDiskEventNanoseconds()==startup,"spinup scheduled"))return 2;
    f.advanceSeekNanoseconds(startup-1);
    if(!require(!f.mediaReady(0,0) && !f.forceInterruptPending(0),"no early READY"))return 3;
    f.advanceSeekNanoseconds(1);
    if(!require(f.mediaReady(0,0) && f.takeForceInterrupt(0),"READY edge after spinup"))return 4;
    f.forceInterrupt(0,0,0xd2);f.writeInterface(0x1d,0);
    f.advanceSeekNanoseconds(1);
    if(!require(!f.mediaReady(0,0) && !f.indexPulse(0,0) && f.takeForceInterrupt(0),"motor stop READY edge"))return 5;
    f.writeInterface(0x1d,0x80);
    f.beginTypeII(0,0,0,0,1,0x80);
    if(!require(f.nextTypeIIEventNanoseconds()==startup,"early command waits for spinup"))return 6;
    f.advanceSeekNanoseconds(startup);
    if(!require(!f.typeIIReady(),"rotational search follows spinup"))return 7;
    f.writeInterface(0x1d,0);
    if(!require(!f.typeIIBusy(0,0) && f.irqLevel(0),"stop aborts active data command"))return 8;
    // FM/MFM bitrates and RNF timeout, using actual D88 header density.
    for(unsigned side=0;side<2;++side) {
        f.writeInterface(0x34,BYTE(side|(side?0x40:0)));
        f.beginTypeII(1,0,0,side,1,0x80);
        f.advanceSeekNanoseconds(f.nextTypeIIEventNanoseconds());
        BYTE cmd=0;bool complete=false;
        if(!require(f.takeTypeIIEvent(1,cmd,complete) && !complete,"matching density ID"))return 9;
        if(!require(f.beginSector(1,0,side,1,0,false),"matching FIFO"))return 10;
        f.startTypeIIBytePacing(1);
        if(!require(f.nextTypeIIEventNanoseconds()==(side?16000u:32000u),"FM/MFM byte period"))return 11;
        f.cancelTypeII(1);f.finishTransfer(1);
    }
    f.writeInterface(0x34,0x40);
    f.beginTypeII(1,0,0,0,1,0x80);
    if(!require(f.nextTypeIIEventNanoseconds()==5*f.revolutionNanoseconds(1),"wrong density searches five revolutions"))return 12;
    f.advanceSeekNanoseconds(f.nextTypeIIEventNanoseconds());
    BYTE cmd=0;bool complete=false;
    if(!require(f.takeTypeIIEvent(1,cmd,complete) && complete && f.typeIIResult(1)==0x10,"density RNF"))return 13;
    // WRITE TRACK can change the density of a D88 track.
    if(!require(f.beginTrackWrite(1,0,0,0),"D88 density change allowed"))return 14;
    f.cancelTrackWrite(1);
    f.writeInterface(0x34,0);
    if(!require(f.beginTrackWrite(1,0,0,0) && f.trackWriteLength(1)==5450,"FM formatter byte budget"))return 15;
    f.cancelTrackWrite(1);f.writeInterface(0x34,0x41);
    if(!require(f.beginTrackWrite(1,0,0,1) && f.trackWriteLength(1)==10900,"MFM formatter byte budget"))return 16;
    return 0;
}
static int formatting() {
    auto image=d88();
    auto le32=[](const std::vector<BYTE>& b,unsigned at) {
        return unsigned(b[at])|(unsigned(b[at+1])<<8)|
               (unsigned(b[at+2])<<16)|(unsigned(b[at+3])<<24);
    };
    // An unrelated sector has a deliberately different D88 density label.
    image[le32(image,0x28)+6]=0x40;
    FloppyDevice f;f.loadD882hd(image);f.enableHardwareControl(true);
    std::vector<BYTE> stream;
    for(unsigned i=1;i<=26;++i) {
        stream.insert(stream.end(),{0xfe,0,0,BYTE(i),0,0xf7,0xfb});
        stream.insert(stream.end(),128,0x77);stream.push_back(0xf7);
    }
    stream.resize(5450,0xff);
    f.writeInterface(0x34,0x40);
    if(!require(f.formatTrack(1,0,0,0,stream) &&
                f.image2hd()[le32(f.image2hd(),0x20)+6]==0,
                "D88 format changes density"))return 1;
    f.writeInterface(0x34,0);
    if(!require(f.formatTrack(1,0,0,0,stream),"FM format success"))return 2;
    const auto formatted=f.image2hd();
    if(!require(formatted[le32(formatted,0x20)+6]==0x40 &&
                formatted[le32(formatted,0x24)+6]==0 &&
                formatted[le32(formatted,0x28)+6]==0x40,
                "format preserves unrelated density metadata"))return 3;
    FloppyDevice reload;reload.loadD882hd(formatted);reload.enableHardwareControl(true);
    if(!require(reload.beginSector(1,0,0,1,0,false) && reload.transferRead(1)==0x77,
                "FM format reload and read"))return 4;
    return 0;
}
int main() {
    if(int r=checkAdapter(false,false))return 10+r;
    if(int r=checkAdapter(true,false))return 20+r;
    if(int r=checkAdapter(false,true))return 50+r;
    if(int r=checkAdapter(true,true))return 60+r;
    if(int r=mechanical())return 30+r;
    if(int r=formatting())return 70+r;
    return 0;
}
