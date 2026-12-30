#include "Machine.h"
#include "Main6809Board.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Bytes=std::vector<BYTE>;
void le16(Bytes& out,std::size_t off,unsigned x) {
    out.at(off)=BYTE(x);out.at(off+1)=BYTE(x>>8);
}
void le32(Bytes& out,std::size_t off,std::uint32_t x) {
    for(unsigned i=0;i<4;++i)out.at(off+i)=BYTE(x>>(8*i));
}
Bytes make2d() {
    Bytes bytes(40u*2*16*256);
    // Infinite BRA, recognizable as the disk IPL entry.
    bytes[0]=0x20;bytes[1]=0xfe;
    for(unsigned i=2;i<512;++i)bytes[i]=BYTE(i^0x5a);
    return bytes;
}
Bytes make2hdD88(unsigned iplSectorSize=128) {
    // Native mixed FM/MFM format, or a uniform MFM disk of the selected size.
    const unsigned dataSize=iplSectorSize==128?256:iplSectorSize;
    const unsigned sectors=dataSize==1024?8:dataSize==512?15:26;
    Bytes out(0x2b0);
    out[0x1b]=0x20;
    unsigned cursor=0x2b0;
    for(unsigned t=0;t<77*2;++t) {
        le32(out,0x20+t*4,cursor);
        for(unsigned sec=1;sec<=sectors;++sec) {
            const unsigned len=t==0?iplSectorSize:dataSize;
            const unsigned n=len==128?0:len==256?1:len==512?2:3;
            out.resize(cursor+16+len);
            out[cursor]=BYTE(t/2);
            out[cursor+1]=BYTE(t%2);
            out[cursor+2]=BYTE(sec);
            out[cursor+3]=BYTE(n);
            le16(out,cursor+4,sectors);
            out[cursor+6]=BYTE(t==0 && iplSectorSize==128?0x40:0); // D88 FM/MFM flag
            le16(out,cursor+14,len);
            if(t==0 && sec<=4) {
                for(unsigned i=0;i<len;++i) {
                    const unsigned offset=(sec-1)*len+i;
                    out[cursor+16+i]=offset==0?0x20:
                        offset==1?0xfe:BYTE(offset^0x3c^(iplSectorSize==128?0:offset>>8));
                }
            }
            cursor+=16+len;
        }
    }
    le32(out,0x1c,cursor);
    return out;
}
Bytes makeHdd(unsigned drive) {
    Bytes bytes(256*64);
    bytes[0]=0x20;bytes[1]=0xfe;
    for(unsigned i=2;i<512;++i)bytes[i]=BYTE(i^0xa5^drive);
    return bytes;
}
// Verify the peripheral state handed back to legacy OS code.
bool floppyDmaHandoff(Main6809Board& card) {
    return (card.readCpu(0xfd50)&0x3f)==4 &&
           (card.readCpu(0xfd51)&0x3f)==4 &&
           card.readCpu(0xfd42)==0 && card.readCpu(0xfd43)==0 &&
           card.readCpu(0xfd46)==0 && card.readCpu(0xfd47)==0 &&
           card.readCpu(0xfd54)==3 &&
           (card.readCpu(0xfd55)&0x7f)==0 &&
           card.readCpu(0xfd56)==8;
}
// Exercise the fixed stock-ROM ABI through guest instructions, not HLE.
bool legacyFloppy(const Main6809Board::BootRomImage& rom,bool hd,bool timed,bool strict,bool fm=false,
                  unsigned clockHz=2000000,unsigned stall=0) {
    Machine machine;
    auto board=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto* card=board.get();
    card->loadBootRom(rom);
    machine.addBoard(std::move(board));
    machine.systemBoard().setBootDip(hd?0xbf:0xdf);
    card->setBootDip(hd?0xbf:0xdf);
    // Use the normal boot path, then a tiny disk IPL that calls ROM ABI.
    const BYTE code[]={
        0x8e,0x04,0x40, // LDX #0440
        0xbd,0x50,BYTE(hd?0x0f:0x09), // JSR restore
        0x25,0x0e, // BCS fail (0416)
        0xbd,0x50,BYTE(hd?0x0c:0x06), // JSR read
        0x25,0x09, // BCS fail
        0x11,0x83,BYTE(fm?0:1),BYTE(fm?128:0), // CMPU #128 or #256
        0x26,0x03, // BNE fail
        0x7e,0x04,0x20, // JMP pass
        0x20,0xfe // fail loop
    };
    Bytes raw=hd?Bytes(77u*2*26*256):Bytes(40u*2*16*256);
    // For 2HD use native mixed-sector D88: C0/H0 is 128 bytes/sector.
    // Keep the synthetic IPL and parameter block in the first sector.
    std::copy(std::begin(code),std::end(code),raw.begin());
    raw[0x20]=0x20;raw[0x21]=0xfe;
    raw[0x42]=0x08;raw[0x43]=0x00; // DMA destination
    raw[0x44]=fm?0:1;raw[0x45]=fm?5:2;raw[0x46]=fm?0:1;
    raw[0x49]=hd&&!fm?1:0; // ABI density: MFM or FM
    const unsigned sectors=hd?26:16;
    const unsigned offset=fm?4*256:(3*sectors+1)*256;
    const unsigned length=fm?128:256;
    for(unsigned i=0;i<length;++i)raw[offset+i]=BYTE(i^0xa7);
    if(hd) {
        auto disk=make2hdD88();
        // D88 header is 0x2b0; first track contains 26 short sectors.
        // The next tracks contain 26 full-size sectors each.
        std::copy_n(raw.begin(),128,disk.begin()+0x2b0+16);
        const auto target=fm?0x2b0+4*(16+128)+16:
            0x2b0+26*(16+128)+2*26*(16+256)+(16+256)+16;
        std::copy_n(raw.begin()+offset,length,disk.begin()+target);
        machine.systemBoard().floppyDevice()->loadD882hd(disk);
    } else machine.systemBoard().floppyDevice()->load2d(raw);
    machine.reset();
    card->setCpuClockHz(clockHz);
    machine.systemBoard().floppyDevice()->enableHardwareControl(strict);
    machine.systemBoard().floppyDevice()->enableSeekTiming(timed);
    machine.writeDisplayMemory(0xafe0,1);
    bool wasHalted=false,iplEntered=false,stalled=false;
    unsigned expiries=0;
    std::uint64_t controlWrites=0,lastArm=0;
    const unsigned ch=hd?1:0;
    auto f=machine.systemBoard().floppyDevice();
    auto ptm=machine.systemBoard().ptmDevice();
    bool t3Acked=false;
    card->setIoAccessObserver([&](WORD port,bool write,BYTE) {
        if(write && port==0xfd3f)t3Acked=false;
        else if(!write && port==0xfd3e)t3Acked=true;
    });
    for(unsigned i=0;i<(clockHz>2000000?12000000u:1500000u);++i) {
        machine.executeOne();
        const bool halted=machine.displayHalted();
        if(wasHalted && !halted)machine.writeDisplayMemory(0xafe0,1);
        wasHalted=halted;
        if(card->cpu().pc()==0x0400 && !iplEntered) {
            if(ptm->channels[2].control!=0 || ptm->channels[2].latch!=0xffff)
                return false;
            // The public boot API owns T3, not the other PTM channels.
            // Select CR1 and give T1/T2 non-default configurations:
            // writing any timer control register in the API is a bug.
            card->writeCpu(0xfd39,3);
            card->writeCpu(0xfd38,0x80);
            card->writeCpu(0xfd3a,0x01);card->writeCpu(0xfd3b,0x23);
            card->writeCpu(0xfd3c,0x23);card->writeCpu(0xfd3d,0x45);
            controlWrites=card->ioWriteCount(0x38)+card->ioWriteCount(0x39);
            iplEntered=true;
        }
        if(iplEntered && stall && !stalled &&
           (stall==1?f->seekBusy(ch,0):f->typeIIBusy(ch))) {
            machine.startRealtimeDisks(1.0,1.0,true);
            stalled=true;
        }
        const auto& t3=ptm->channels[2];
        if(stalled && t3Acked && t3.latch==57599 && t3.loaded==57599 &&
           card->ioWriteCount(0x3f)!=lastArm) {
            lastArm=card->ioWriteCount(0x3f);
            if(!f->controllerBusy(ch) || ++expiries>5)return false;
            machine.systemBoard().advanceTimeNanoseconds(3000000000ULL);
        }
        const auto timerOkay=[&] {
            return iplEntered && t3.control==0 && t3.latch==0xffff &&
                   ptm->channels[0].control==0x80 && ptm->channels[0].latch==0x0123 &&
                   ptm->channels[1].control==3 && ptm->channels[1].latch==0x2345 &&
                   card->ioWriteCount(0x38)+card->ioWriteCount(0x39)==controlWrites;
        };
        if(card->cpu().pc()==0x0416 && stall) {
            const bool ok=stalled && expiries==5 && timerOkay() &&
                !f->controllerBusy(ch) && (dynamic_cast<Cpu6x09&>(card->cpu()).registers().cc&1) &&
                dynamic_cast<Cpu6x09&>(card->cpu()).registers().a==0x0a &&
                (stall==1 || !(card->readCpu(0xfd50+ch)&4));
            machine.stopRealtimeDisks();
            return ok;
        }
        if(card->cpu().pc()==0x0420) {
            if(stall || !timerOkay())return false;
            for(unsigned j=0;j<length;++j)
                if(card->readCpu(0x0800+j)!=BYTE(j^0xa7))return false;
            if(hd && bool(card->readCpu(0xfd34)&0x40)!=!fm) {
                std::cerr<<"Incorrect standard FD density after ROM read\n";
                return false;
            }
            if(!floppyDmaHandoff(*card)) {
                std::cerr<<"Incorrect DMA state after ROM read\n";
                return false;
            }
            return true;
        }
    }
    std::cerr<<"Legacy floppy ABI failed: hd="<<hd<<" timed="<<timed
             <<" strict="<<strict<<" fm="<<fm<<" PC="<<std::hex<<card->cpu().pc()<<std::dec<<"\n";
    return false;
}
bool boot(const Main6809Board::BootRomImage& rom,CpuType cpuType,unsigned dipsw,
          unsigned media,unsigned caseNumber,unsigned installed=0,bool timed=false,bool strict=false,unsigned clockHz=2000000,
          unsigned iplSectorSize=128) {
    Machine machine;
    auto board=std::make_unique<Main6809Board>(cpuType);
    auto* card=board.get();
    card->loadBootRom(rom);
    machine.addBoard(std::move(board));
    machine.systemBoard().setBootDip(BYTE(dipsw));
    card->setBootDip(BYTE(dipsw));
    if(!installed)installed=1u<<media;
    const unsigned drive=(~dipsw)&3u;
    if(installed&1)machine.systemBoard().floppyDevice()->load2d(make2d(),drive);
    if(installed&2)machine.systemBoard().floppyDevice()->loadD882hd(make2hdD88(iplSectorSize),drive);
    if(installed&4)machine.systemBoard().hddDevice()->load(makeHdd(drive),drive);
    // Mount competing HDDs with distinct IPL contents; never alias unit 0.
    if(installed&8)for(unsigned u=0;u<4;++u)
        if(u!=drive)machine.systemBoard().hddDevice()->load(makeHdd(u),u);
    machine.reset();
    card->setCpuClockHz(clockHz);
    machine.systemBoard().floppyDevice()->enableHardwareControl(strict);
    machine.systemBoard().floppyDevice()->enableSeekTiming(timed);
    // Simulate the display ROM mailbox endpoint without proprietary ROM bytes.
    std::vector<BYTE> expectedChars{0x1b,'G',7,0x16,0x0b};
    std::string message="FM-11 Compatible IPL\r\n\r\n";
    for(int candidate=2;candidate>=0;--candidate) {
        const unsigned mask=candidate==2?0x80:candidate==1?0x40:0x20;
        if(dipsw&mask)continue;
        message+=candidate==2?"Booting from HDD":candidate==1?"Booting from 2HD FDD":"Booting from 2D FDD";
        message+=char('0'+drive);
        message+="... ";
        if(unsigned(candidate)==media) {message+="OK\r\n";break;}
        message+="Failed\r\n";
    }
    expectedChars.insert(expectedChars.end(),message.begin(),message.end());
    unsigned chars=0;
    bool handoff=false;
    bool wasHalted=false;
    // Leave FD05 busy initially; inject a 200 ms delayed READY after
    // the ROM arms its hardware timeout, independent of host speed.
    bool initialReady=false;
    if(machine.systemBoard().displayControl()!=0) {
        std::cerr<<"Unexpected display control after reset\n";
        return false;
    }
    auto& core=card->cpu();
    // A valid IPL starts with BRA $-2 (20 FE). It must only be reached
    // after all IPL sectors have been DMA-transferred.
    for(unsigned i=0;i<(clockHz>2000000?5000000u:1500000u);++i) {
        machine.executeOne();
        const auto& timer=machine.systemBoard().ptmDevice()->channels[2];
        if(!initialReady && timer.running && timer.control==0x20 && timer.latch==9599) {
            machine.systemBoard().advanceTimeNanoseconds(200000000);
            machine.writeDisplayMemory(0xafe0,1);
            initialReady=true;
        }
        const bool halted=machine.displayHalted();
        if(wasHalted && !halted) {
            if(chars<expectedChars.size()) {
                if(machine.displaySharedByte(2)!=0x12 ||
                   machine.displaySharedByte(3)!=expectedChars[chars]) {
                    std::cerr<<"Unexpected display initialization command\n";
                    return false;
                }
                ++chars;
                // Model nonzero stock subsystem result-block residue,
                // including the final CHARACTER OUT argument at +3.
                if(chars==expectedChars.size()) {
                    for(unsigned j=4;j<0x33;++j)
                        machine.writeDisplayMemory(0x9f80+j,0xaa);
                }
            } else {
                if(handoff || machine.displaySharedByte(0)!=0x80 ||
                   machine.displaySharedByte(2)!=0) {
                    std::cerr<<"Unexpected display handoff\n";
                    return false;
                }
                for(unsigned j=3;j<0x33;++j)
                    if(machine.displaySharedByte(j)!=0) {
                        std::cerr<<"Uncleared subsystem result block\n";
                        return false;
                    }
                handoff=true;
            }
            machine.writeDisplayMemory(0xafe0,1);
        }
        wasHalted=halted;
        if(chars<5 && machine.systemBoard().displayControl()!=0) {
            std::cerr<<"Display enabled before initialization completed\n";
            return false;
        }
        if(core.pc()==0x0400 || core.pc()==0x0402) {
            if(card->readCpu(0x0400)!=0x20 ||
               card->readCpu(0x0401)!=0xfe)break;
            bool payloadOkay=true;
            const unsigned iplBytes=media==1?4*iplSectorSize:512;
            for(unsigned j=2;j<iplBytes;++j) {
                const BYTE expected=media==0?BYTE(j^0x5a):
                    media==1?BYTE(j^0x3c^(iplSectorSize==128?0:j>>8)):BYTE(j^0xa5^drive);
                if(card->readCpu(0x0400+j)!=expected) {
                    payloadOkay=false;break;
                }
            }
            if(payloadOkay) {
                const BYTE expectedDevice=media==0?0x20:media==1?0x40:0x80;
                if(card->readCpu(0xffea)!=BYTE(expectedDevice|drive)) {
                    std::cerr<<"Incorrect boot-device byte at FFEA\n";
                    return false;
                }
                // Match the stock 6809 ROM display control exactly.
                if(!initialReady || machine.systemBoard().ptmDevice()->heldReset() ||
                   machine.systemBoard().ptmDevice()->channels[2].control!=0 ||
                   machine.systemBoard().ptmDevice()->channels[2].latch!=0xffff ||
                   !handoff || chars!=expectedChars.size() || machine.systemBoard().displayControl()!=0xf3) {
                    std::cerr<<"Boot IPL reached without stock FDA0=F3h display setup\n";
                    return false;
                }
                if(media==1 && strict && bool(card->readCpu(0xfd34)&0x40)!=(iplSectorSize!=128)) {
                    std::cerr<<"Incorrect IPL recording density\n";
                    return false;
                }
                if(media<2 && !floppyDmaHandoff(*card)) {
                    std::cerr<<"Incorrect DMA state at floppy IPL handoff\n";
                    return false;
                }
                return true;
            }
            break;
        }
    }
    std::cerr<<"compatible boot ROM failed case "<<caseNumber
             <<" CPU="<<int(cpuType)<<" media="<<media
             <<" timed="<<timed<<" strict="<<strict<<" DIP="<<std::hex<<dipsw
             <<" PC="<<core.pc()<<std::dec<<"\n";
    return false;
}
bool failedBootWait(const Main6809Board::BootRomImage& rom,CpuType cpuType,BYTE dip) {
    Machine machine;
    auto board=std::make_unique<Main6809Board>(cpuType);
    auto* card=board.get();
    card->loadBootRom(rom);
    machine.addBoard(std::move(board));
    machine.systemBoard().setBootDip(dip);
    card->setBootDip(dip);
    machine.reset();
    machine.writeDisplayMemory(0xafe0,1);
    bool wasHalted=false;
    for(unsigned i=0;i<1500000;++i) {
        machine.executeOne();
        const bool halted=machine.displayHalted();
        if(wasHalted && !halted)machine.writeDisplayMemory(0xafe0,1);
        wasHalted=halted;
        if(card->cpuWaitState()!=Cpu6x09::WaitState::Cwai)continue;
        if(!machine.mainCpuWaiting())return false;
        const auto pc=card->cpu().pc();
        {
            auto bus=machine.lockMainBus();
            for(unsigned n=0;n<32;++n)
                if(machine.executeRealtimeOneLocked())return false;
        }
        if(card->cpu().pc()!=pc || card->readCpu(0xffea)!=0)return false;
        // Reset with media installed must leave the architectural wait.
        machine.systemBoard().floppyDevice()->load2d(make2d(),(~dip)&3u);
        machine.systemBoard().setBootDip(BYTE(0xdf-( (~dip)&3u)));
        card->setBootDip(BYTE(0xdf-( (~dip)&3u)));
        machine.reset();
        machine.writeDisplayMemory(0xafe0,1);
        wasHalted=false;
        for(unsigned j=0;j<1500000;++j) {
            machine.executeOne();
            const bool h=machine.displayHalted();
            if(wasHalted && !h)machine.writeDisplayMemory(0xafe0,1);
            wasHalted=h;
            if(card->cpu().pc()==0x0400 && card->readCpu(0x0400)==0x20)return true;
        }
        return false;
    }
    std::cerr<<"Boot failure did not enter CWAI: CPU="<<int(cpuType)
             <<" DIP="<<std::hex<<unsigned(dip)<<std::dec<<"\n";
    return false;
}
// Stall the controller during either RESTORE or READ SECTOR; advance
// only PTM time at each armed interval to exercise the real ROM loop.
bool floppyTimeout(const Main6809Board::BootRomImage& rom,bool stallRead,bool hd) {
    Machine m;
    auto board=std::make_unique<Main6809Board>();
    auto* card=board.get();card->loadBootRom(rom);
    m.addBoard(std::move(board));m.systemBoard().setBootDip(hd?0xbf:0xdf);
    card->setBootDip(hd?0xbf:0xdf);
    auto f=m.systemBoard().floppyDevice();if(hd)f->loadD882hd(make2hdD88());else f->load2d(make2d());
    const unsigned ch=hd?1:0;
    m.reset();card->setCpuClockHz(2000000);
    f->enableHardwareControl(true);f->enableSeekTiming(true);
    m.writeDisplayMemory(0xafe0,1);
    bool wasHalted=false,stalled=false,t3Acked=false;unsigned expiries=0;
    card->setIoAccessObserver([&](WORD port,bool write,BYTE) {
        if(write && port==0xfd3f)t3Acked=false;
        else if(!write && port==0xfd3e)t3Acked=true;
    });
    for(unsigned i=0;i<1500000;++i) {
        m.executeOne();
        const bool h=m.displayHalted();
        if(wasHalted && !h)m.writeDisplayMemory(0xafe0,1);
        wasHalted=h;
        if(!stalled && (stallRead?f->typeIIBusy(ch):f->seekBusy(ch,0))) {
            m.startRealtimeDisks(1.0,1.0,true);stalled=true;
        }
        const auto& t3=m.systemBoard().ptmDevice()->channels[2];
        if(stalled && t3Acked && t3.control==0x20 && t3.latch==57599 &&
           t3.loaded==57599 && t3.running && !t3.shotDone && t3.counter>57590) {
            t3Acked=false; // advance only after the ROM acknowledges the reload
            if(!f->controllerBusy(ch) || ++expiries>5)return false;
            m.systemBoard().advanceTimeNanoseconds(3000000000ULL);
        }
        if(card->cpuWaitState()==Cpu6x09::WaitState::Cwai) {
            const bool ok=stalled && expiries==5 && !f->controllerBusy(ch) &&
                !(card->readCpu(0xfd50+ch)&4) && (f->interfaceStatus(ch)&0x80)==0 &&
                t3.control==0 && t3.latch==0xffff && !m.systemBoard().ptmDevice()->heldReset();
            m.stopRealtimeDisks();
            return ok;
        }
    }
    return false;
}

}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    std::ifstream f(argv[1],std::ios::binary);
    if(!f)return 3;
    Bytes bytes(std::istreambuf_iterator<char>{f},std::istreambuf_iterator<char>{});
    if(bytes.size()!=Main6809Board::kBootRomSize) {
        std::cerr<<"ROM must be 4096 bytes\n";
        return 4;
    }
    Main6809Board::BootRomImage rom{};
    std::copy(bytes.begin(),bytes.end(),rom.begin());
    if(rom[0xffe]!=0x50 || rom[0xfff]!=0x00) {
        std::cerr<<"Incorrect reset vector\n";
        return 5;
    }
    for(bool strict:{true,false})for(bool timed:{false,true}) {
        if(!legacyFloppy(rom,false,timed,strict) ||
           !legacyFloppy(rom,true,timed,strict) ||
           !legacyFloppy(rom,true,timed,strict,true))return 6;
    }
    // A fast CPU must also survive rotation while executing the public
    // ROM API after IPL entry, not just the initial boot transfer.
    for(bool hd:{false,true}) {
        if(!legacyFloppy(rom,hd,true,true,false,50000000) ||
           (hd && !legacyFloppy(rom,true,true,true,true,50000000)))return 9;
        for(unsigned stall:{1u,2u})
            if(!legacyFloppy(rom,hd,true,true,false,2000000,stall)) {
                std::cerr<<"Public API timeout failed, HD="<<hd<<" stall="<<stall<<"\n";
                return 9;
            }
    }
    for(bool hd:{false,true})for(bool read:{false,true})
        if(!floppyTimeout(rom,read,hd)) {
            std::cerr<<"PTM FDC timeout failed, READ="<<read<<" HD="<<hd<<"\n";return 8;
        }
    unsigned count=0;
    for(auto cpu:{CpuType::MC6809,CpuType::HD6309}) {
        // CPU clock is deliberately much faster than real hardware;
        // the old FFFF-loop timed out before the 300ms motor spin-up.
        if(!boot(rom,cpu,0xdf,0,++count,1,true,true,16000000))return 10+count;
        if(!boot(rom,cpu,0xbe,1,++count,2,true,true,16000000))return 10+count;
        for(bool timed:{false,true})for(unsigned size:{256u,512u,1024u}) {
            if(!boot(rom,cpu,0xbf,1,++count,2,timed,true,2000000,size))return 10+count;
        }
        for(BYTE dip:{BYTE(0xdf),BYTE(0xbf),BYTE(0x7f),BYTE(0x1c),BYTE(0xff)})
            if(!failedBootWait(rom,cpu,dip))return 7;
        if(!boot(rom,cpu,0xdf,0,++count))return 10+count; // 2D only
        if(!boot(rom,cpu,0xbf,1,++count))return 10+count; // 2HD only
        if(!boot(rom,cpu,0x7f,2,++count))return 10+count; // HDD only
        if(!boot(rom,cpu,0x1f,2,++count,7))return 10+count; // all present: HDD wins
        if(!boot(rom,cpu,0x1f,1,++count,3))return 10+count; // HDD absent: 2HD wins
        if(!boot(rom,cpu,0x1f,0,++count,1))return 10+count; // HDD and 2HD absent
        if(!boot(rom,cpu,0x9f,1,++count,7))return 10+count; // HDD disabled
        if(!boot(rom,cpu,0x5f,2,++count,7))return 10+count; // 2HD disabled
        if(!boot(rom,cpu,0xdf,0,++count,7))return 10+count; // HDD and 2HD disabled
        for(unsigned drive=1;drive<4;++drive) {
            if(!boot(rom,cpu,0xdf-drive,0,++count))return 10+count;
            if(!boot(rom,cpu,0xbf-drive,1,++count))return 10+count;
            // The DIP selects the HDD unit as well as the floppy unit.
            if(!boot(rom,cpu,0x7f-drive,2,++count))return 10+count;
            if(!boot(rom,cpu,0x1f-drive,2,++count,15))return 10+count;
            // A failed/absent HDD must preserve the selected floppy unit.
            if(!boot(rom,cpu,0x1f-drive,1,++count,11))return 10+count;
            if(!boot(rom,cpu,0x1f-drive,0,++count,9))return 10+count;
        }
        if(!boot(rom,cpu,0xdc,0,++count,1,true))return 10+count;
        if(!boot(rom,cpu,0xbc,1,++count,2,true))return 10+count;
        if(!boot(rom,cpu,0xdf,0,++count,1,true))return 10+count; // timed 2D
        if(!boot(rom,cpu,0xbf,1,++count,2,true))return 10+count; // timed 2HD
        if(!boot(rom,cpu,0x1f,1,++count,3,true))return 10+count; // timed priority
        for(bool timed:{false,true})for(unsigned drive=0;drive<4;++drive) {
            if(!boot(rom,cpu,0xdf-drive,0,++count,1,timed,true))return 10+count;
            if(!boot(rom,cpu,0xbf-drive,1,++count,2,timed,true))return 10+count;
        }
    }
    return 0;
}
