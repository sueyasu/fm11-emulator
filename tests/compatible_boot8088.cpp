#include "Machine.h"
#include "Main8088Board.h"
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
    // Infinite short JMP, recognizable as the disk IPL entry.
    bytes[0]=0xeb;bytes[1]=0xfe;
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
            out[cursor+6]=BYTE(t==0 && iplSectorSize==128?0x40:0);
            le16(out,cursor+14,len);
            if(t==0 && sec<=4) {
                for(unsigned i=0;i<len;++i) {
                    const unsigned offset=(sec-1)*len+i;
                    out[cursor+16+i]=offset==0?0xeb:
                        offset==1?0xfe:BYTE(offset^0x3c^(iplSectorSize==128?0:offset>>8));
                }
            }
            if(t==1 && sec==1)
                for(unsigned i=0;i<len;++i)out[cursor+16+i]=BYTE(i^0xa7);
            cursor+=16+len;
        }
    }
    le32(out,0x1c,cursor);
    return out;
}
Bytes makeHdd(unsigned drive) {
    Bytes bytes(256*64);
    bytes[0]=0xeb;bytes[1]=0xfe;
    for(unsigned i=2;i<512;++i)bytes[i]=BYTE(i^0xa5^drive);
    return bytes;
}
bool boot(const Main8088Bus::Rom& rom,CpuType cpuType,unsigned dipsw,
          unsigned media,unsigned caseNumber,unsigned installed=0,
          bool strict=false,bool timed=false,bool mfmRead=false,unsigned clockHz=5000000,
          unsigned stall=0,unsigned iplSectorSize=128) {
    Machine machine;
    auto board=std::make_unique<Main8088Board>(cpuType);
    auto* card=board.get();
    card->bus().loadBootRom(rom);
    machine.addBoard(std::move(board));
    machine.systemBoard().setBootDip(BYTE(dipsw));
    if(!installed)installed=1u<<media;
    const unsigned drive=(~dipsw)&3u;
    if(installed&1)machine.systemBoard().floppyDevice()->load2d(make2d(),drive);
    if(installed&2)machine.systemBoard().floppyDevice()->loadD882hd(make2hdD88(iplSectorSize),drive);
    if(installed&4)machine.systemBoard().hddDevice()->load(makeHdd(drive),drive);
    // Mount competing HDDs with distinct IPL contents; never alias unit 0.
    if(installed&8)for(unsigned u=0;u<4;++u)
        if(u!=drive)machine.systemBoard().hddDevice()->load(makeHdd(u),u);
    machine.reset();
    machine.systemBoard().floppyDevice()->enableHardwareControl(strict);
    machine.systemBoard().floppyDevice()->enableSeekTiming(timed);
    if(timed)machine.set8088ClockHz(clockHz);
    card->bus().setRamKiB(caseNumber%2?128:1024);
    card->bus().writeMemory(0x0500,0xa5);
    card->bus().writeMemory(0x10500,0x5a);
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
    auto& core=static_cast<Main8088Board::Core&>(card->cpu());
    // A valid IPL starts with JMP $-2 (EB FE). It must only be reached
    // after BOTH disk sectors have been DMA-transferred.
    for(unsigned i=0;i<(clockHz>5000000?8000000u:2000000u);++i) {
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
                if(chars==expectedChars.size())
                    for(unsigned j=4;j<0x33;++j)
                        machine.writeDisplayMemory(0x9f80+j,0xaa);
            } else {
                if(handoff || machine.displaySharedByte(0)!=0x80 ||
                   machine.displaySharedByte(2)!=0)return false;
                for(unsigned j=3;j<0x33;++j)
                    if(machine.displaySharedByte(j)!=0)return false;
                handoff=true;
            }
            machine.writeDisplayMemory(0xafe0,1);
        }
        wasHalted=halted;
        if(chars<5 && machine.systemBoard().displayControl()!=0) {
            std::cerr<<"Display enabled before initialization completed\n";
            return false;
        }
        if(core.pc()==0x7c00) {
            if(card->bus().readRam(0x7c00)!=0xeb ||
               card->bus().readRam(0x7c01)!=0xfe)break;
            bool payloadOkay=true;
            const unsigned iplBytes=media==1?4*iplSectorSize:512;
            for(unsigned j=2;j<iplBytes;++j) {
                const BYTE expected=media==0?BYTE(j^0x5a):
                    media==1?BYTE(j^0x3c^(iplSectorSize==128?0:j>>8)):BYTE(j^0xa5^drive);
                if(card->bus().readRam(0x7c00+j)!=expected) {
                    payloadOkay=false;break;
                }
            }
            if(payloadOkay) {
                // Match the stock 8088 ROM: both text and graphics
                // must be enabled for Japanese CP/M-86 full-width output.
                if(!initialReady || machine.systemBoard().ptmDevice()->heldReset() ||
                   machine.systemBoard().ptmDevice()->channels[2].control!=0 ||
                   machine.systemBoard().ptmDevice()->channels[2].latch!=0xffff ||
                   !handoff || chars!=expectedChars.size() || machine.systemBoard().displayControl()!=0xff) {
                    std::cerr<<"Boot IPL reached without stock FDA0=FFh display setup\n";
                    return false;
                }
                const WORD expectedBitmap=caseNumber%2?0x0003:0xffff;
                const BYTE expectedDevice=media==0?1:media==1?2:8;
                const unsigned bootUnit=drive;
                if(core.reg(0)!=expectedBitmap || core.reg(3)!=(expectedDevice | (bootUnit<<8)) ||
                   core.reg(4)!=0x1000 || core.segment(2)!=0 ||
                   core.segment(3)!=0 ||
                   card->bus().readRam(0x0f84)!=expectedDevice ||
                   card->bus().readRam(0x0f85)!=bootUnit ||
                   card->bus().readRam(0x0f86)!=BYTE(expectedBitmap) ||
                   card->bus().readRam(0x0f87)!=BYTE(expectedBitmap>>8) ||
                   card->bus().readRam(0x0500)!=0 ||
                   card->bus().readRam(0x10500)!=0) {
                    std::cerr<<"Incorrect stock IPL handoff register/work area\n";
                    return false;
                }
                if(media<2) {
                    if(card->bus().readRam(0x0fc9)!=drive)return false;
                    if((unsigned(card->bus().readRam(0x0fc2)) |
                         (unsigned(card->bus().readRam(0x0fc3))<<8))!=iplBytes)return false;
                    if(media==1 && strict && (bool(card->bus().readIo(0xfd34)&0x40)!=(iplSectorSize!=128) ||
                         card->bus().readRam(0x0fcb)!=BYTE(iplSectorSize!=128)))return false;
                    const auto& dma=card->bus().dmaChannel(media);
                    const WORD expectedCount=WORD(0xffff-(media==0?256:iplSectorSize));
                    if(card->bus().dmaMask()!=0x0f ||
                       dma.baseCount!=0xffff || dma.count!=expectedCount ||
                       dma.address!=WORD(0x7c00+iplBytes) || dma.mode!=BYTE(0x44+media)) {
                        std::cerr<<"Incorrect floppy IPL DMA handoff\n";
                        return false;
                    }
                }
                auto ptm=machine.systemBoard().ptmDevice();
                auto f=machine.systemBoard().floppyDevice();
                if(media<2) {
                    // Give T1/T2 non-default settings and select CR1.
                    // A public floppy API may borrow only the T3 latch.
                    card->bus().writeIo(0xfd39,3);
                    card->bus().writeIo(0xfd38,0x80);
                    card->bus().writeIo(0xfd3a,1);card->bus().writeIo(0xfd3b,0x23);
                    card->bus().writeIo(0xfd3c,0x23);card->bus().writeIo(0xfd3d,0x45);
                } else {
                    // An immediately completing HDD API must not borrow T3.
                    card->bus().writeIo(0xfd39,0);card->bus().writeIo(0xfd38,0x20);
                    card->bus().writeIo(0xfd3e,0x7a);card->bus().writeIo(0xfd3f,0x55);
                }
                unsigned controlWrites=0,armWrites=0,lastArm=0,expiries=0;
                bool stalled=false,t3Acked=false;
                card->bus().setIoAccessObserver([&](WORD port,bool write,BYTE) {
                    if(!write) {
                        if(port==0xfd3e)t3Acked=true;
                        return;
                    }
                    if(port==0xfd38 || port==0xfd39)++controlWrites;
                    if(port==0xfd3f){++armWrites;t3Acked=false;}
                });
                const auto timerOkay=[&] {
                    const auto& t3=ptm->channels[2];
                    if(media==2)return t3.control==0x20 && t3.latch==0x7a55;
                    return t3.control==0 && t3.latch==0xffff && !(ptm->status&4) &&
                           ptm->channels[0].control==0x80 && ptm->channels[0].latch==0x0123 &&
                           ptm->channels[1].control==3 && ptm->channels[1].latch==0x2345 &&
                           controlWrites==0;
                };
                // Exercise the fixed ROM entry points as actual guest
                // far calls, after verifying the original IPL transfer.
                // Read sector 1 (HDD record 0) into bank 1, offset 0800.
                const BYTE restore=media==0?9:media==1?15:30;
                const BYTE read=media==0?6:media==1?12:27;
                const BYTE code[]={
                    0xb0,BYTE(bootUnit), // MOV AL,drive
                    0x9a,restore,0,0,0xff, // CALL FF00:restore
                    0x72,0x0c, // JC fail at +21
                    0xba,0x00,0x11, // MOV DX,1100
                    0x9a,read,0,0,0xff, // CALL FF00:read
                    0x72,0x02, // JC fail
                    0xeb,0xfe, // pass at +19
                    0xeb,0xfe // fail at +21
                };
                for(unsigned j=0;j<sizeof(code);++j)
                    card->bus().writeMemory(0x7c00+j,code[j]);
                for(unsigned j=0;j<12;++j)
                    card->bus().writeMemory(0x1100+j,0);
                card->bus().writeMemory(0x1103,8);
                card->bus().writeMemory(0x1105,0x10);
                card->bus().writeMemory(0x1107,media==2?0:1);
                card->bus().writeMemory(0x1109,BYTE(bootUnit));
                if(mfmRead) {
                    card->bus().writeMemory(0x1108,1); // head 1
                    card->bus().writeMemory(0x110b,1); // MFM
                }
                // Exercise seeks in addition to read/restore at high speed.
                const bool seekRead=stall==3 ||
                    (clockHz>5000000 && (media==0 || mfmRead));
                if(seekRead)card->bus().writeMemory(0x1106,1);
                if(stall==3 && media==1)card->bus().writeMemory(0x110b,1);
                for(unsigned j=0;j<(clockHz>5000000?8000000u:1000000u);++j) {
                    machine.executeOne();
                    if(stall && !stalled &&
                       (stall==2?f->typeIIBusy(media):
                        f->seekBusy(media,drive) &&
                        (stall==1 || f->commandLatch(media)==0x1a))) {
                        machine.startRealtimeDisks(1.0,1.0,true);
                        stalled=true;
                    }
                    const auto& t3=ptm->channels[2];
                    if(stalled && t3Acked && t3.latch==57599 && t3.loaded==57599 &&
                       armWrites!=lastArm) {
                        lastArm=armWrites;
                        if(!f->controllerBusy(media) || ++expiries>5)return false;
                        machine.systemBoard().advanceTimeNanoseconds(3000000000ULL);
                    }
                    if(core.pc()==0x7c15) {
                        const bool ok=stall && stalled && expiries==5 &&
                            (core.flags()&1) && timerOkay() &&
                            !f->controllerBusy(media) &&
                            (f->interfaceStatus(media)&0x80)==0 &&
                            (card->bus().dmaMask()&(1u<<media)) &&
                            (stall==1 || card->bus().readRam(0x1101)!=0);
                        if(stalled)machine.stopRealtimeDisks();
                        if(ok)return true;
                        break;
                    }
                    if(core.pc()!=0x7c13)continue;
                    if(stall)break;
                    const unsigned len=media==1?(mfmRead?(iplSectorSize==128?256:iplSectorSize):iplSectorSize):256;
                    bool readOkay=card->bus().readRam(0x1101)==0;
                    for(unsigned k=0;k<len;++k) {
                        const BYTE expected=seekRead?0:mfmRead?BYTE(k^0xa7):k==0?0xeb:k==1?0xfe:
                            media==0?BYTE(k^0x5a):
                            media==1?BYTE(k^0x3c):BYTE(k^0xa5^drive);
                        if(card->bus().readRam(0x10800+k)!=expected)readOkay=false;
                    }
                    if(media<2) {
                        const auto& dma=card->bus().dmaChannel(media);
                        readOkay=readOkay && card->bus().dmaMask()==0x0f &&
                            dma.baseCount==0xffff && dma.count==WORD(0xffff-len) &&
                            dma.address==WORD(0x0800+len) && dma.bank==1;
                    }
                    if(media==1)
                        readOkay=readOkay && bool(card->bus().readIo(0xfd34)&0x40)==mfmRead;
                    if(readOkay && timerOkay() && (media==2 || armWrites>=4))return true;
                    break;
                }
                std::cerr<<"Legacy far-call read/restore failed, media="
                         <<media<<" PC="<<std::hex<<core.pc()<<std::dec<<"\n";
                return false;
            }
            break;
        }
    }
    std::cerr<<"compatible boot ROM failed case "<<caseNumber
             <<" CPU="<<int(cpuType)<<" media="<<media<<" strict="<<strict<<" timed="<<timed
             <<" DIP="<<std::hex<<dipsw
             <<" PC="<<core.pc()<<std::dec<<"\n";
    return false;
}
// Simulate a stuck FDC by pausing only disk time. Expire each T3
// interval explicitly to verify all five re-arms/abort and cleanup.
bool floppyTimeout(const Main8088Bus::Rom& rom,bool stallRead,bool hd) {
    Machine m;
    auto board=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* card=board.get();card->bus().loadBootRom(rom);
    m.addBoard(std::move(board));m.systemBoard().setBootDip(hd?0xbf:0xdf);
    auto f=m.systemBoard().floppyDevice();if(hd)f->loadD882hd(make2hdD88());else f->load2d(make2d());
    const unsigned ch=hd?1:0;
    m.reset();m.set8088ClockHz(5000000);
    card->bus().setRamKiB(128);
    f->enableHardwareControl(true);f->enableSeekTiming(true);
    m.writeDisplayMemory(0xafe0,1);
    auto& cpu=static_cast<Main8088Board::Core&>(card->cpu());
    bool wasHalted=false,stalled=false,t3Acked=false;unsigned expiries=0;
    card->bus().setIoAccessObserver([&](WORD port,bool write,BYTE) {
        if(write && port==0xfd3f)t3Acked=false;
        else if(!write && port==0xfd3e)t3Acked=true;
    });
    for(unsigned i=0;i<2000000;++i) {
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
        if(cpu.waitingForInterrupt()) {
            const bool ok=stalled && expiries==5 && !f->controllerBusy(ch) &&
                (card->bus().dmaMask()&(1u<<ch)) && (f->interfaceStatus(ch)&0x80)==0 &&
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
    if(bytes.size()!=Main8088Bus::kRomSize) {
        std::cerr<<"ROM must be 4096 bytes\n";
        return 4;
    }
    Main8088Bus::Rom rom{};
    std::copy(bytes.begin(),bytes.end(),rom.begin());
    if(rom[0xff0]!=0xea) { // far JMP at reset vector
        std::cerr<<"Missing far JMP reset vector\n";
        return 5;
    }
    for(unsigned i=0;i<11;++i) {
        if(rom[i*3]!=0xe9) {
            std::cerr<<"Missing stock ROM jump-table slot "<<i<<"\n";
            return 6;
        }
    }
    for(bool hd:{false,true})for(bool read:{false,true})
        if(!floppyTimeout(rom,read,hd)) {
            std::cerr<<"PTM FDC timeout failed, READ="<<read<<" HD="<<hd<<"\n";return 8;
        }
    unsigned count=0;
    for(auto cpu:{CpuType::I8088,CpuType::NECV20}) {
        // Much faster than physical CPU, to expose CPU-loop timeouts.
        if(!boot(rom,cpu,0xdf,0,++count,1,true,true,false,100000000))return 10+count;
        if(!boot(rom,cpu,0xbe,1,++count,2,true,true,false,100000000))return 10+count;
        if(!boot(rom,cpu,0xbf,1,++count,2,true,true,true,100000000))return 10+count;
        for(bool timed:{false,true})for(unsigned size:{256u,512u,1024u}) {
            if(!boot(rom,cpu,0xbf,1,++count,2,true,timed,true,5000000,0,size))return 10+count;
        }
        for(unsigned media:{0u,1u})for(unsigned stall:{1u,2u,3u}) {
            if(!boot(rom,cpu,media?0xbf:0xdf,media,++count,1u<<media,
                     true,true,false,5000000,stall)) {
                std::cerr<<"Public API timeout failed, media="<<media
                         <<" stall="<<stall<<"\n";
                return 9;
            }
        }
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
        if(!boot(rom,cpu,0xdf,0,++count))return 10+count; // 2D only
        if(!boot(rom,cpu,0xbf,1,++count))return 10+count; // 2HD only
        if(!boot(rom,cpu,0x7f,2,++count))return 10+count; // HDD only
        if(!boot(rom,cpu,0x1f,2,++count,7))return 10+count; // all present: HDD wins
        if(!boot(rom,cpu,0x1f,1,++count,3))return 10+count; // HDD absent: 2HD wins
        if(!boot(rom,cpu,0x1f,0,++count,1))return 10+count; // HDD and 2HD absent
        if(!boot(rom,cpu,0x9f,1,++count,7))return 10+count; // HDD disabled
        if(!boot(rom,cpu,0x5f,2,++count,7))return 10+count; // 2HD disabled
        if(!boot(rom,cpu,0xdf,0,++count,7))return 10+count; // HDD and 2HD disabled
        // Enforce control bits at every drive and test both standard densities.
        for(bool timed:{false,true})for(unsigned drive=0;drive<4;++drive) {
            if(!boot(rom,cpu,0xdf-drive,0,++count,1,true,timed))return 10+count;
            if(!boot(rom,cpu,0xbf-drive,1,++count,2,true,timed))return 10+count;
            if(!boot(rom,cpu,0xbf-drive,1,++count,2,true,timed,true))return 10+count;
        }
    }
    return 0;
}
