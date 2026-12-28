// WAIT-1: execute the ROM ABI at guest CPU speed, with deterministic
// peripheral completion/stall and hardware timer expiries.
#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
using Bytes=std::vector<BYTE>;
void check(bool cond,const char* msg) {if(!cond)throw std::runtime_error(msg);}
struct Fixture {
    Machine m;
    Main6809Board* c9=nullptr;
    Main8088Board* c8=nullptr;
    bool x86;
    bool wasHalted=false;
    bool pendingT3Ack=false;
    unsigned arms=0,release=0,controlWrites=0;
    std::vector<unsigned> latches;
    Fixture(bool is86,const char* rom,bool enhanced,bool hdd=false):x86(is86) {
        if(x86) {
            auto card=std::make_unique<Main8088Board>(enhanced?CpuType::NECV20:CpuType::I8088);
            c8=card.get();c8->bus().loadBootRomFile(rom);m.addBoard(std::move(card));
        } else {
            auto card=std::make_unique<Main6809Board>(enhanced?CpuType::HD6309:CpuType::MC6809);
            c9=card.get();c9->loadBootRomFile(rom);c9->setBootDip(hdd?0x7f:0xdf);
            m.addBoard(std::move(card));
        }
        m.systemBoard().setBootDip(hdd?0x7f:0xdf);m.setRamKiB(128);
        Bytes disk(hdd?256u*64:40u*2*16*256);
        disk[0]=x86?0xeb:0x20;disk[1]=0xfe;
        if(hdd)m.systemBoard().hddDevice()->load(disk);
        else m.systemBoard().floppyDevice()->load2d(disk);
        m.reset();
        if(hdd)m.systemBoard().hddDevice()->enableTiming(true);
        m.writeDisplayMemory(0xafe0,1);
    }
    void w(WORD p,BYTE v){if(x86)c8->bus().writeIo(p,v);else c9->writeCpu(p,v);}
    BYTE r(WORD p){return x86?c8->bus().readIo(p):c9->readCpu(p);}
    auto ptm(){return m.systemBoard().ptmDevice();}
    unsigned pc(){return x86?c8->cpu().pc():c9->cpu().pc();}
    void put(unsigned p,BYTE v){if(x86)c8->bus().writeMemory(p,v);else c9->writeCpu(WORD(p),v);}
    BYTE get(unsigned p){return x86?c8->bus().readRam(p):c9->peekCpu(WORD(p));}
    bool carry(){return x86?(static_cast<Main8088Board::Core&>(c8->cpu()).flags()&1):
        (dynamic_cast<Cpu6x09&>(c9->cpu()).conditionCode()&1);}
    void speed(){if(x86)m.set8088ClockHz(100000000);else c9->setCpuClockHz(50000000);}
    void step(bool display=true) {
        m.executeOne();
        const bool halted=m.displayHalted();
        if(display && wasHalted && !halted)m.writeDisplayMemory(0xafe0,1);
        wasHalted=halted;
    }
    unsigned entry()const{return x86?0x7c00:0x0400;}
    void boot() {
        for(unsigned i=0;i<3000000;++i) {
            step();
            if(pc()==entry())return;
        }
        throw std::runtime_error("IPL not reached");
    }
    void watch(std::function<void(WORD,BYTE)> extra={}) {
        auto fn=[this,extra](WORD port,bool write,BYTE value) {
            if(write) {
                if(port==0xfd38 || port==0xfd39)++controlWrites;
                if(port==0xfd3f && !ptm()->heldReset()) {
                    // Model a legacy PTM that leaves the previous timeout set
                    // after writing the latch. The guest must acknowledge it.
                    ptm()->status|=4;
                    pendingT3Ack=true;
                }
                if(extra)extra(port,value);
            } else if(port==0xfd3e && pendingT3Ack) {
                check(!(ptm()->status&4),"stale T3 timeout not acknowledged");
                pendingT3Ack=false;
                const unsigned latch=ptm()->channels[2].latch;
                // Start the test's injected elapsed time only after ACK.
                if(latch==9599 || latch==57599){++arms;latches.push_back(latch);}
                if(latch==0xffff)++release;
            }
        };
        if(x86)c8->bus().setIoAccessObserver(fn);else c9->setIoAccessObserver(fn);
    }
    void publicTimer() {
        // Exercise with non-default T1/T2 settings, while reserving
        // default continuous external-clock T3 as documented by ROM ABI.
        w(0xfd39,3);w(0xfd38,0x80);
        w(0xfd3a,1);w(0xfd3b,0x23);
        w(0xfd3c,0x23);w(0xfd3d,0x45);
        speed();
    }
    void timerOkay() {
        auto t=ptm();
        check(controlWrites==0 && t->channels[0].control==0x80 &&
              t->channels[0].latch==0x0123 && t->channels[1].control==3 &&
              t->channels[1].latch==0x2345 && t->channels[2].control==0 &&
              t->channels[2].latch==0xffff && !(t->status&4),"PTM API ownership/release");
    }
    void program(const Bytes& code) {
        for(unsigned i=0;i<code.size();++i)put(entry()+i,code[i]);
    }
};

void hddBoot(bool x86,const char* rom,bool enhanced,bool stall) {
    Fixture f(x86,rom,enhanced,true);
    f.speed();
    unsigned expiries=0,arms=0,mediaArms=0;
    bool paused=false;
    auto h=f.m.systemBoard().hddDevice();
    f.watch();
    for(unsigned i=0;i<4000000;++i) {
        f.step();
        if(stall && h->busy() && !paused) {
            f.m.startRealtimeDisks(1.0,1.0,true);paused=true;
        }
        if(h->busy() && !f.pendingT3Ack && f.arms!=arms && f.ptm()->channels[2].latch==57599) {
            arms=f.arms;
            ++mediaArms;
            if(stall) {
                ++expiries;
                f.m.systemBoard().advanceTimeNanoseconds(3000000000ULL);
            } else {
                // Complete a real pending timed MDC transfer.
                f.m.advanceTimeNanoseconds(30000000);
            }
        }
        if(f.pc()==f.entry()) {
            check(!stall && mediaArms==2 && f.get(f.entry())==(x86?0xeb:0x20),"HDD timed boot");
            return;
        }
        if(stall && f.m.mainCpuWaiting()) {
            if(paused)f.m.stopRealtimeDisks();
            check(expiries==5 && f.ptm()->channels[2].latch==0xffff,"HDD boot deadline");
            check(x86?(f.c8->bus().dmaMask()&4):!(f.r(0xfd52)&4),"HDD timeout DMA mask");
            return;
        }
    }
    if(paused)f.m.stopRealtimeDisks();
    throw std::runtime_error("HDD boot wait not completed");
}

void hddApi(const char* rom,bool enhanced,bool stall,bool restore) {
    Fixture f(true,rom,enhanced);f.boot();f.publicTimer();
    auto h=f.m.systemBoard().hddDevice();
    h->load(Bytes(256*64,0x6d));h->enableTiming(true);
    for(unsigned i=0;i<12;++i)f.put(0x600+i,0);
    f.put(0x603,8);
    if(restore)f.program({0xb0,0,0x9a,0x1e,0,0,0xff,0xeb,0xfe});
    else f.program({0xba,0,6,0x9a,0x1b,0,0,0xff,0xeb,0xfe});
    f.watch();
    unsigned arms=0;
    bool paused=false;
    for(unsigned i=0;i<500000;++i) {
        f.step();
        if(stall && h->busy() && !paused) {
            f.m.startRealtimeDisks(1.0,1.0,true);paused=true;
        }
        if(f.arms!=arms) {
            arms=f.arms;
            check(f.ptm()->channels[2].latch==57599 && h->busy(),"MDC API timer");
            if(stall)f.m.systemBoard().advanceTimeNanoseconds(3000000000ULL);
            else f.m.advanceTimeNanoseconds(30000000);
        }
        if(f.pc()==f.entry()+(restore?7:8)) {
            if(paused)f.m.stopRealtimeDisks();
            check(arms==(stall?5u:1u) && f.carry()==stall,"MDC API deadline");
            f.timerOkay();
            if(!restore) {
                check(f.get(0x601)==(stall?0x0a:0),"MDC status");
                check(f.c8->bus().dmaMask()&4,"MDC DMA mask");
                if(!stall)for(unsigned j=0;j<256;++j)check(f.get(0x800+j)==0x6d,"MDC API payload");
            }
            return;
        }
    }
    if(paused)f.m.stopRealtimeDisks();
    throw std::runtime_error("MDC API wait not completed");
}

void bubble(bool x86,const char* rom,bool enhanced,bool stall) {
    Fixture f(x86,rom,enhanced);f.boot();f.publicTimer();
    char path[]="/tmp/fm11-wait-bubble-XXXXXX";
    const int fd=mkstemp(path);check(fd>=0,"bubble tempfile");
    close(fd);
    {std::ofstream out(path,std::ios::binary);Bytes bytes(128*1024,0x4b);
     out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());}
    try {f.m.systemBoard().bubbleDevice().mount(0,path);}
    catch(...) {unlink(path);throw;}
    unlink(path);
    // Guest call with valid parameter block and DMA destination 0800h.
    for(unsigned i=0;i<12;++i)f.put(0x600+i,0);
    if(x86) {
        f.put(0x603,8);f.put(0x608,1);
        f.program({0xba,0x00,0x06,0x9a,0x15,0,0,0xff,0xeb,0xfe});
    } else {
        f.put(0x602,8);f.put(0x607,1);
        // LDU sentinel verifies the new timer counter does not alter ABI.
        f.program({0xce,0x12,0x34,0x8e,0x06,0x00,0xbd,0x50,0x12,0x20,0xfe});
    }
    unsigned expired=0;
    f.watch([&](WORD port,BYTE value) {
        if(stall && port==0xfdd1 && value==(x86?0xc1:0x41))
            // No timing model in BubbleDevice yet: suppress its synchronous
            // completion indication to emulate a nonresponding controller.
            f.m.systemBoard().bubbleDevice().reset();
    });
    for(unsigned i=0;i<500000;++i) {
        f.step();
        if(stall && f.arms>expired) {
            ++expired;
            check(f.ptm()->channels[2].latch==57599,"bubble timer period");
            f.m.systemBoard().advanceTimeNanoseconds(3000000000ULL);
        }
        if(f.pc()==f.entry()+(x86?8:9)) {
            check(f.carry()==stall && expired==(stall?5u:0u),"bubble result/deadline");
            f.timerOkay();
            if(!x86)check(dynamic_cast<Cpu6x09&>(f.c9->cpu()).registers().u==0x1234,"bubble U changed");
            if(stall)check(x86?(f.c8->bus().dmaMask()&8):!(f.r(0xfd53)&4),"bubble timeout DMA mask");
            else for(unsigned j=0;j<64;++j)check(f.get(0x800+j)==0x4b,"bubble payload");
            return;
        }
    }
    throw std::runtime_error("bubble API timeout");
}

void stringWait(const char* rom,bool enhanced,bool halt,bool stall) {
    Fixture f(true,rom,enhanced);f.boot();f.publicTimer();
    f.put(0x600,'X');f.put(0x601,0xff);
    f.program({0xba,0x00,0x06,0x9a,0x12,0,0,0xff,0xeb,0xfe});
    if(!halt)f.m.writeDisplayMemory(0xafe0,0);
    bool expired=false;
    f.watch([&](WORD port,BYTE value) {
        if(halt && port==0xfd05 && value==0x82)
            // HALT is acknowledged immediately by the current model.
            // Delay that latched acknowledgement for this test.
            f.m.writeDisplayMemory(0xafe0,1);
    });
    for(unsigned i=0;i<500000;++i) {
        f.step(false);
        if(f.arms && !expired) {
            check(f.ptm()->channels[2].latch==9599,"string timer period");
            expired=true;
            f.m.systemBoard().advanceTimeNanoseconds(stall?500000000:200000000);
            if(!stall)f.m.writeDisplayMemory(0xafe0,halt?0:1);
        }
        if(f.pc()==f.entry()+8) {
            check(expired && f.arms==1 && f.release==1 && f.carry()==stall,"string phase deadline");
            f.timerOkay();
            check(!f.m.displayHalted(),"string HALT leaked");
            if(!stall)check(f.m.displaySharedByte(2)==3 &&
                f.m.displaySharedByte(3)==1 && f.m.displaySharedByte(4)=='X',"string payload");
            return;
        }
    }
    throw std::runtime_error("string API timeout");
}
}

int main(int argc,char** argv) try {
    if(argc!=3)return 2;
    const bool x86=std::string(argv[1])=="8088";
    for(bool enhanced:{false,true})for(bool stall:{false,true}) {
        hddBoot(x86,argv[2],enhanced,stall);
        bubble(x86,argv[2],enhanced,stall);
        if(x86) {
            for(bool restore:{false,true})hddApi(argv[2],enhanced,stall,restore);
            for(bool halt:{false,true})stringWait(argv[2],enhanced,halt,stall);
        }
    }
    return 0;
} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
