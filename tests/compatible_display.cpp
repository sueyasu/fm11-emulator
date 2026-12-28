#include "Machine.h"
#include "Main6809Board.h"
#include <iostream>
#include <initializer_list>
#include <functional>
#include <array>
#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>
int main(int argc,char** argv) {
    if(argc!=2 && argc!=3)return 2;
    const bool native=argc==3 && std::string(argv[2])=="6309";
    if(argc==3 && !native)return 2;
    try {
        Machine m;
        m.loadDisplayRomFile(argv[1]);
        m.setDisplayCpu6309Enabled(native);
        DisplaySubsystem::KanjiRomImage kanji{}, kanji2{};
        for(unsigned i=0;i<16;++i) {
            // JIS 2321h (unassigned): the stock ROM sentinel.
            kanji[0x61*32+i*2]=0;
            kanji[0x61*32+i*2+1]=1;
            // JIS 2331h, full-width digit one: a real glyph.
            kanji[0x71*32+i*2]=0x01;
            kanji[0x71*32+i*2+1]=0x80;
            kanji[0x82*32+i*2]=0x81;
            kanji[0x82*32+i*2+1]=0x42;
            // JIS 2346h (Shift-JIS 8265h, full-width F).
            kanji[0x266*32+i*2]=0x3c;
            kanji[0x266*32+i*2+1]=0x80;
            kanji2[1*32+i*2]=0x18;
            kanji2[1*32+i*2+1]=0x24;
            kanji[0x681*32+i*2]=0x30;
            kanji[0x681*32+i*2+1]=0x70;
            kanji[0x97a*32+i*2]=0x31;
            kanji[0x97a*32+i*2+1]=0x71;
            kanji[0xedc*32+i*2]=0x32;
            kanji[0xedc*32+i*2+1]=0x72;
            kanji[0xd7c*32+i*2]=0x33;
            kanji[0xd7c*32+i*2+1]=0x73;
            kanji[0x90c*32+i*2]=0x34;
            kanji[0x90c*32+i*2+1]=0x74;
            kanji[0x401*32+i*2]=0x35;
            kanji[0x401*32+i*2+1]=0x75;
            kanji2[0x2*32+i*2]=0x37;
            kanji2[0x2*32+i*2+1]=0x77;
            kanji2[0x3*32+i*2]=0x38;
            kanji2[0x3*32+i*2+1]=0x78;
            kanji2[0x4*32+i*2]=0x39;
            kanji2[0x4*32+i*2+1]=0x79;
            kanji2[0x5*32+i*2]=0x3a;
            kanji2[0x5*32+i*2+1]=0x7a;
        }
        DisplaySubsystem::AnkRomImage ank{};
        for(unsigned y=0;y<16;y+=2) {
            ank[0x41*16+y]=0x01;
            ank[0x41*16+y+1]=0x40;
        }
        m.systemBoard().displaySubsystem().loadAnkRom(ank);
        m.systemBoard().displaySubsystem().loadKanjiRom(kanji);
        m.systemBoard().displaySubsystem().loadKanji2Rom(kanji2);
        auto cpu=std::make_unique<Main6809Board>(CpuType::MC6809);
        auto* main=cpu.get();
        cpu->setCpuClockHz(2000000);
        // The test harness itself is the main-side console driver.
        // Do not execute uninitialized RAM: during long keyboard waits
        // the otherwise free-running main CPU can reach destructive I/O.
        Main6809Board::BootRomImage idleRom{};
        idleRom[0]=0x20; // BRA $5000
        idleRom[1]=0xfe;
        idleRom[0xffe]=0x50;
        idleRom[0xfff]=0x00;
        cpu->loadBootRom(idleRom);
        m.addBoard(std::move(cpu));
        m.setDisplayCpuClockHz(2000000);
        m.reset();
        std::uint64_t deterministicMainCycles=0;
        auto wait=[&](int limit=500000) {
            for(int i=0;i<limit;++i) {
                if(main->readCpu(0xfd05)==0)return;
                                m.executeOne();
                deterministicMainCycles+=m.lastExecutionCycles();
            }
            std::cerr<<"timeout cmd="<<std::hex<<unsigned(m.displaySharedByte(2))
                     <<" pc="<<m.displayCpuPc()<<" s="
                     <<m.systemBoard().displayCpu().registers().s<<" args=";
            for(unsigned i=3;i<10;++i)std::cerr<<unsigned(m.displaySharedByte(i))<<" ";
            std::cerr<<std::dec<<"\n";
            throw std::runtime_error("display READY timeout");
        };
        wait();
        if(native && !(m.systemBoard().displayCpu().registers().md&1))return 40;
        // SUBOPT-4: poison unassigned bytes and the guest-owned
        // intervals. All foreground commands, continuations and
        // interrupt tests below must leave these locations
        // untouched, except the synthetic upload range checked
        // separately near the end of the suite.
        const std::array<std::pair<unsigned,unsigned>,3> freed{{
            {0x9019,0x9020},{0x9048,0x90c0},{0x9cff,0x9d00}}};
        const std::array<std::pair<unsigned,unsigned>,4> guestCanary{{
            {0x90c0,0x9100},{0x910c,0x92c3},
            {0x95e3,0x9b10},{0x9b12,0x9c00}}};
        for(auto [lo,hi]:guestCanary)
            for(unsigned a=lo;a<hi;++a)
                m.systemBoard().displaySubsystem().writeMemory(a,0x5a);
        for(auto [lo,hi]:freed)
            for(unsigned a=lo;a<hi;++a)
                m.systemBoard().displaySubsystem().writeMemory(a,0x5a);
        constexpr unsigned stackBottom=0x9e90, stackTop=0x9f60;
        unsigned lowestS=stackTop, lowestPc=0, lowestCmd=0;
        std::uint64_t deterministicInstructions=0;
        // The synthetic guest routines in this suite preserve the
        // firmware S stack. Check both bounds at every instruction
        // boundary; filtering by the valid range would hide overflows.
        std::function<void(std::uint16_t,unsigned)> stackStress;
        m.setSubInstructionObserver([&](std::uint16_t pc){
            ++deterministicInstructions;
            unsigned sp=m.systemBoard().displayCpu().registers().s;
            if(sp<stackBottom || sp>stackTop) {
                std::cerr<<"Display stack outside bounds: S="<<std::hex<<sp
                         <<" PC="<<pc<<" command="<<unsigned(m.displaySharedByte(2))
                         <<std::dec<<'\n';
                throw std::runtime_error("Display stack outside bounds");
            }
            if(sp<lowestS) {
                lowestS=sp;
                lowestPc=pc;
                lowestCmd=m.displaySharedByte(2);
            }
            if(stackStress)stackStress(pc,sp);
        });
        auto call=[&](BYTE cmd,BYTE arg=0,BYTE low=0,BYTE aux=0) {
            wait();
            main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);
            main->writeCpu(0xfc81,0);
            main->writeCpu(0xfc82,cmd);
            main->writeCpu(0xfc83,arg);
            main->writeCpu(0xfc84,low);
            main->writeCpu(0xfc85,aux);
            main->writeCpu(0xfd05,0);
            wait();
        };
        auto out=[&](BYTE c){call(0x12,c);};
        auto go=[&](BYTE x,BYTE y){out(0x12);out(x);out(y);};
        const auto& d=m.displaySubsystem();
        // Force HALT precisely between the last mailbox check and the
        // idle AFE0 read. Find LDA >$AFE0 / BITA #1 by opcode, rather
        // than pinning the compatible firmware's ROM address.
        out(0x0c);
        auto& sub=m.systemBoard().displayCpu();
        bool atIdleRead=false;
        for(unsigned i=0;i<2000;++i) {
            const auto pc=sub.pc();
            if(main->readCpu(0xfd05)==0 &&
               m.displayMemory(pc)==0xb6 &&
               m.displayMemory(pc+1)==0xaf &&
               m.displayMemory(pc+2)==0xe0 &&
               m.displayMemory(pc+3)==0x85 &&
               m.displayMemory(pc+4)==0x01) {
                atIdleRead=true;
                break;
            }
            // Wake the READY wait through a normal periodic NMI,
            // without changing FD05 (unlike a commandless HALT).
            if(!sub.executeOne())
                sub.advanceNmiTime(DisplayCpu6809::nmiPeriodNs);
        }
        if(!atIdleRead) {
            std::cerr<<"Could not reach READY idle AFE0 read\n";
            return 800;
        }
        out('Q');
        if(m.displaySharedByte(2)!=0 || d.textByte(0)!='Q') {
            std::cerr<<"Premature display READY after HALT during idle scan\n";
            return 801;
        }
        out(0x0c);
        // The Japanese CP/M-86 loader sends command 24h and reads
        // FC83..FC85. FC83 bits 5 and 6 select Japanese/400-line
        // initialization and ultimately the full-width boot banner.
        call(0x24);
        if(m.displaySharedByte(0)!=0 ||
           (m.displaySharedByte(3)&0x60)!=0x60) {
            std::cerr<<"Graphics status 24h: result="
                     <<std::hex<<unsigned(m.displaySharedByte(0))
                     <<" flags="<<unsigned(m.displaySharedByte(3))<<"\n";
            return 72;
        }
        if(m.displaySharedByte(4)!=7 || m.displaySharedByte(5)!=0x47 ||
           m.displaySharedByte(8)!=0 || m.displaySharedByte(9)!=0 ||
           m.displaySharedByte(10)!=0 || m.displaySharedByte(11)!=0 ||
           m.displaySharedByte(12)!=2 || m.displaySharedByte(13)!=0x7f ||
           m.displaySharedByte(14)!=1 || m.displaySharedByte(15)!=0x8f)
            return 73;
        // 21h and 22h maintain independent status; 25h preserves
        // planes outside the requested mask. No change to stock ROM.
        call(0x21,0x0f);
        call(0x22,0x50);
        call(0x24);
        if(m.displaySharedByte(4)!=0x0f ||
           m.displaySharedByte(5)!=0x50)return 103;
        call(0x21,7);
        call(0x22,0x47);
        auto& bus=m.systemBoard().displaySubsystem();
        bus.writeMemory(0xafe1,7);
        bus.writeMemory(0,0xff);
        // D00F color 1 fills plane 0 and clears other active planes.
        call(0x25,1);
        if(bus.readPhysicalVram(0)!=0xff ||
           bus.readPhysicalVram(0x10000)!=0 ||
           bus.readPhysicalVram(0x20000)!=0)return 104;
        call(0x24);
        if(m.displaySharedByte(7)!=1)return 105;
        // Zero color clears ALL active planes, not a no-op.
        call(0x25,0);
        if(bus.readPhysicalVram(0)!=0 ||
           bus.readPhysicalVram(0x10000)!=0 ||
           bus.readPhysicalVram(0x20000)!=0)return 183;
        // With only plane 1 active, preserve the other two.
        bus.writeMemory(0xafe1,7);
        bus.writeMemory(0,0xa5);
        call(0x21,2);
        call(0x25,0);
        if(bus.readPhysicalVram(0)!=0xa5 ||
           bus.readPhysicalVram(0x10000)!=0 ||
           bus.readPhysicalVram(0x20000)!=0xa5)return 184;
        call(0x21,7);
        call(0x25,0);
        // 15h horizontal line and 17h point-list, mailbox big endian.
        auto graphicsCall=[&](BYTE cmd,std::initializer_list<BYTE> args,int limit=500000) {
            wait();
            main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);
            main->writeCpu(0xfc81,0);
            main->writeCpu(0xfc82,cmd);
            unsigned off=3;
            for(BYTE v:args)main->writeCpu(0xfc80 + off++,v);
            main->writeCpu(0xfd05,0);
            wait(limit);
        };
        // 7Fh executes inline 6809 machine code and returns normally.
        // Use disposable sub-RAM at A100, outside firmware state.
        graphicsCall(0x7f,{0x86,0x5a,0xb7,0xa1,0x00,0x39});
        if(m.displaySharedByte(0)!=0 || bus.readMemory(0xa100)!=0x5a) {
            std::cerr<<"7Fh inline machine call failed\n";
            return 345;
        }
        // 3Fh script begins at +11, not +3. Copy two bytes from
        // mailbox +32 to scratch, call a routine, jump to a terminator.
        graphicsCall(0x3f,{
            0,0,0,0,0,0,0,0,
            0x91,0x9f,0xa0,0xa1,0x00,0,2,
            0x93,0x9f,0xa2,
            0x92,0x9f,0x99,
            0x94,0x90,0,0,0,0,0,0,
            0x12,0x34,
            0x86,0x56,0xb7,0xa1,0x02,0x39});
        if(m.displaySharedByte(0)!=0 || bus.readMemory(0xa100)!=0x12 ||
           bus.readMemory(0xa101)!=0x34 || bus.readMemory(0xa102)!=0x56) {
            std::cerr<<"3Fh copy/call/jump script failed\n";
            return 346;
        }
        graphicsCall(0x3f,{0,0,0,0,0,0,0,0,0x91,0,0,0,0,0,0,0x90});
        if(m.displaySharedByte(0)!=0)return 347;
        graphicsCall(0x3f,{0,0,0,0,0,0,0,0,0x94});
        if(m.displaySharedByte(0)!=0x46)return 348;
        graphicsCall(0x3f,{0,0,0,0,0,0,0,0,0x80});
        if(m.displaySharedByte(0)!=0)return 349;
        // Dense dispatcher: every reserved slot and every command
        // beyond the table (except 64h/7Fh) must return 46h rather
        // than index arbitrary code. Zero is the idle mailbox value.
        for(unsigned cmd=1;cmd<=255;++cmd) {
            const bool hole=cmd==0x14 || (cmd>=0x2f && cmd<=0x32) ||
                            (cmd>=0x38 && cmd<=0x3c);
            if(!hole && (cmd<=0x40 || cmd==0x64 || cmd==0x7f))continue;
            call(static_cast<BYTE>(cmd));
            if(m.displaySharedByte(0)!=0x46 || m.displaySharedByte(2)!=0)
                throw std::runtime_error("Reserved command dispatch failed: "+std::to_string(cmd));
            // A successful table dispatch immediately afterwards must
            // still work (the indirect jump must not leak stack words).
            call(0x0a);
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(2)!=0)
                throw std::runtime_error("Console query after reserved command failed");
        }
        // Standalone CONTINUE must fail; valid continuation is covered
        // by the existing string and graphics transfer tests below.
        graphicsCall(0x64,{});
        if(m.displaySharedByte(0)!=0x46)return 350;
        // Character blocks use inclusive column,row pairs; 07h
        // has attribute/count at +7/+8, 06h returns count at +3.
        go(5,4);
        graphicsCall(0x07,{2,1,4,2,6,6,'A','B','C','D','E','F'});
        if(m.displaySharedByte(0)!=0)return 371;
        graphicsCall(0x06,{4,2,2,1}); // reversed endpoints
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=6)return 372;
        for(unsigned i=0;i<6;++i)
            if(m.displaySharedByte(4+i)!='A'+i)return 373;
        graphicsCall(0x08,{2,1,4,2});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=12)return 374;
        for(unsigned i=0;i<6;++i)
            if(m.displaySharedByte(4+2*i)!=6 ||
               m.displaySharedByte(5+2*i)!='A'+i)return 375;
        graphicsCall(0x09,{7,1,8,1,0,4,1,'X',2,'Y'});
        if(m.displaySharedByte(0)!=0)return 376;
        graphicsCall(0x08,{7,1,8,1});
        if(m.displaySharedByte(3)!=4 || m.displaySharedByte(4)!=1 ||
           m.displaySharedByte(5)!='X' || m.displaySharedByte(6)!=2 ||
           m.displaySharedByte(7)!='Y')return 377;
        call(0x0a);
        if(m.displaySharedByte(3)!=5 || m.displaySharedByte(4)!=4)return 378;
        // GET continuation: 160 cells including normalized blank bytes.
        graphicsCall(0x06,{0,8,79,9});
        if(m.displaySharedByte(3)!=124 || !(m.displaySharedByte(1)&0x80))return 379;
        call(0x64);
        if(m.displaySharedByte(3)!=36 || (m.displaySharedByte(1)&0x80))return 380;
        // Attribute/character pair split between initial and continued PUT.
        wait();
        main->writeCpu(0xfd05,0x80);
        const BYTE textChunk[]={0,0x80,9,9,2,9,2,0,1,4};
        for(unsigned i=0;i<sizeof(textChunk);++i)
            main->writeCpu(0xfc80+i,textChunk[i]);
        // Use one-cell rectangle, attribute only in initial chunk.
        main->writeCpu(0xfc83,9);main->writeCpu(0xfc84,2);
        main->writeCpu(0xfc85,9);main->writeCpu(0xfc86,2);
        main->writeCpu(0xfd05,0);wait();
        if(m.displaySharedByte(0)!=0 || !(m.displaySharedByte(1)&0x80))return 381;
        graphicsCall(0x64,{1,'Q'});
        if(m.displaySharedByte(0)!=0 || (m.displaySharedByte(1)&0x80))return 382;
        graphicsCall(0x08,{9,2,9,2});
        if(m.displaySharedByte(3)!=2 || m.displaySharedByte(4)!=4 ||
           m.displaySharedByte(5)!='Q')return 383;
        // Copy console: signed displacement, overlapping rectangles,
        // and individual character/attribute selection.
        graphicsCall(0x09,{10,4,13,4,0,8,1,'A',2,'B',3,'C',4,'D'});
        graphicsCall(0x10,{10,4,13,4,1,0,3});
        graphicsCall(0x08,{11,4,14,4});
        for(unsigned i=0;i<4;++i)
            if(m.displaySharedByte(4+2*i)!=i+1 ||
               m.displaySharedByte(5+2*i)!='A'+i)return 387;
        graphicsCall(0x10,{11,4,14,4,0xff,1,1});
        graphicsCall(0x08,{10,5,13,5});
        for(unsigned i=0;i<4;++i)
            if(m.displaySharedByte(5+2*i)!='A'+i)return 388;
        graphicsCall(0x10,{11,4,14,4,0xff,1,2});
        graphicsCall(0x08,{10,5,13,5});
        for(unsigned i=0;i<4;++i)
            if(m.displaySharedByte(4+2*i)!=i+1 ||
               m.displaySharedByte(5+2*i)!='A'+i)return 389;
        // In the current full-screen geometry, above/below are empty.
        call(0x02,2,7);
        call(0x02,3,7);
        graphicsCall(0x06,{10,5,13,5});
        if(m.displaySharedByte(4)!='A')return 390;
        call(0x02,1,5);
        graphicsCall(0x08,{10,5,13,5});
        for(unsigned i=0;i<4;++i)
            if(m.displaySharedByte(4+2*i)!=5 ||
               m.displaySharedByte(5+2*i)!=0x20)return 391;
        // Erase 2: visible graphics with selected color and text.
        call(0x21,7);call(0x22,0x47);
        graphicsCall(0x0d,{1,3,6});
        if(m.displaySharedByte(0)!=0 ||
           d.readPhysicalVram(0)!=0xff ||
           d.readPhysicalVram(31999)!=0xff)return 392;
        graphicsCall(0x08,{10,5,10,5});
        if(m.displaySharedByte(4)!=6 || m.displaySharedByte(5)!=0x20)return 393;
        call(0x25,0);
        // Region-only 01h preserves outside rows and reports actual bounds.
        graphicsCall(0x07,{0,1,0,5,7,5,'U','A','B','C','L'});
        graphicsCall(0x01,{7,80,25,2,3,0,0});
        call(0x0a);
        if(m.displaySharedByte(4)!=2 || m.displaySharedByte(9)!=2 ||
           m.displaySharedByte(10)!=3 || m.displaySharedByte(11)!=0)return 394;
        // CF08 marks region boundaries, not every intermediate row.
        if(!(d.textByte(2*160+1)&0x80) ||
           !(d.textByte(5*160+1)&0x80) ||
           (d.textByte(3*160+1)&0x80))return 468;
        // A normal write replaces the attribute byte at a boundary.
        // BS still must stop at the logical start of the region.
        go(0,2);out('A');go(0,2);out(8);call(0x0a);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=2)return 562;
        // An interior row is not a descriptor boundary.
        go(0,3);out(8);call(0x0a);
        if(m.displaySharedByte(3)!=79 || m.displaySharedByte(4)!=2)return 563;
        go(0,4);out(0x0a);
        if(!(d.textByte(2*160+1)&0x80) ||
           !(d.textByte(5*160+1)&0x80))return 564;
        graphicsCall(0x06,{0,1,0,5});
        const char regionExpected[]={'U','B','C',' ','L'};
        for(unsigned i=0;i<5;++i)
            if(m.displaySharedByte(4+i)!=regionExpected[i])return 395;
        call(0x02,1,5);
        graphicsCall(0x06,{0,1,0,5});
        if(m.displaySharedByte(4)!='U' || m.displaySharedByte(5)!=0x20 ||
           m.displaySharedByte(8)!='L')return 396;
        // Native 16h reuses the most recent console erase selector.
        // Keep the outside text and ring origin; graphics fill remains
        // full-aperture, unlike the region-specific 0Dh command.
        graphicsCall(0x07,{0,1,0,5,7,5,'U','A','B','C','L'});
        go(3,3);out(0x16);
        graphicsCall(0x06,{0,1,0,5});
        if(m.displaySharedByte(4)!='U' || m.displaySharedByte(5)!=0x20 ||
           m.displaySharedByte(6)!=0x20 || m.displaySharedByte(7)!=0x20 ||
           m.displaySharedByte(8)!='L')return 560;
        call(0x0a);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=2)return 561;
        // Changing only region descriptors must remove obsolete
        // boundary bits, not arbitrary inline markers or text.
        go(7,6);out(0x11);out(5);
        graphicsCall(0x01,{7,80,25,1,5,0,0});
        if((d.textByte(2*160+1)&0x80) ||
           (d.textByte(5*160+1)&0x80) ||
           !(d.textByte(160+1)&0x80) ||
           !(d.textByte(6*160+1)&0x80) ||
           !(d.textByte(6*160+15)&0x80))return 565;
        go(0,2);out(8);call(0x0a);
        if(m.displaySharedByte(3)!=79 || m.displaySharedByte(4)!=1)return 566;
        graphicsCall(0x01,{7,80,25,2,3,0,0});
        // Erase above in 400-line mode, leaving lower graphics intact.
        call(0x21,7);call(0x22,0x47);call(0x25,0);
        graphicsCall(0x0d,{2,1,6});
        if(bus.readPhysicalVram(0)!=0xff ||
           bus.readPhysicalVram(2559)!=0xff ||
           bus.readPhysicalVram(2560)!=0)return 397;
        graphicsCall(0x06,{0,1,0,5});
        if(m.displaySharedByte(4)!=0x20 || m.displaySharedByte(8)!='L')return 398;
        call(0x02,3,7);
        graphicsCall(0x06,{0,5,0,5});
        if(m.displaySharedByte(4)!=0x20)return 399;
        graphicsCall(0x01,{7,80,25,23,0,1,0});
        call(0x0a);
        if(m.displaySharedByte(9)!=23 || m.displaySharedByte(10)!=1 ||
           m.displaySharedByte(11)!=1)return 400;
        // PF display is distinct from a 24-line application region.
        // Empty PF fields have reverse cyan attributes and a blank gap.
        for(unsigned i=0;i<10;++i) {
            const unsigned off=24*160+i*16;
            if((d.textByte(off+1)&0x3f)!=0x0d ||
               (d.textByte(off+15)&0x3f)!=0)return 461;
        }
        graphicsCall(0x2a,{1,3,'A','B','C'});
        if(d.textByte(24*160)!='A' || d.textByte(24*160+4)!='C')return 462;
        if(!(d.textByte(24*160+1)&0x80))return 469;
        // Raw PF definitions are displayed as bytes, not executed
        // as console control sequences.
        graphicsCall(0x2a,{2,3,0x0d,0x1b,0xa6});
        if(d.textByte(24*160+16)!=0x0d ||
           d.textByte(24*160+18)!=0x1b ||
           d.textByte(24*160+20)!=0xa6)return 470;
        // Converted PF fields: JIS, special ANK, literal control bytes.
        // 80 columns: seven cells plus a separator. A wide glyph in
        // the final cell must not overwrite the separator/next field.
        call(0x37,0xff);
        graphicsCall(0x2a,{1,8,0x82,0xa0,0xf9,0xc0,'A','B','C','D'});
        graphicsCall(0x2a,{2,8,'1','2','3','4','5','6',0x82,0xa0});
        graphicsCall(0x08,{0,24,6,24});
        if(m.displaySharedByte(3)!=14 ||
           m.displaySharedByte(5)!=0x24 || m.displaySharedByte(7)!=0x22 ||
           m.displaySharedByte(9)!=0x80 ||
           m.displaySharedByte(11)!='A' ||
           m.displaySharedByte(17)!='D')return 539;
        if(d.textByte(24*160+14)!=0 ||
           d.textByte(24*160+28)!=0 ||
           (d.textByte(24*160+31)&0x3f)!=0)return 540;
        // PF1 starts with managed JIS, not a false right-half marker.
        if((d.textByte(24*160+1)&0xc0)!=0x40 ||
           (d.textByte(24*160+3)&0xc0)!=0xc0)return 541;
        go(4,23);out(0x82);
        graphicsCall(0x2a,{3,3,0x0d,0x1b,0xa6});
        out(0xa0);
        graphicsCall(0x08,{4,23,5,23});
        if(m.displaySharedByte(5)!=0x24 || m.displaySharedByte(7)!=0x22 ||
           d.textByte(24*160+32)!=0x0d ||
           d.textByte(24*160+34)!=0x1b)return 542;
        // Revert to raw mode: erase managed glyphs and retain definition.
        call(0x37,0);
        if(d.textByte(24*160)!=0x82 || d.textByte(24*160+2)!=0xa0 ||
           d.textByte(24*160+4)!=0xf9)return 543;
        call(0x2a,3,0);
        graphicsCall(0x2a,{1,3,'A','B','C'});
        call(0x2a,2,0);
        call(0x2c,0,1);
        if((d.textByte(24*160+1)&0x3f)!=0x0b)return 463;
        call(0x02,0,7);
        if(d.textByte(24*160)!='A')return 464;
        graphicsCall(0x01,{7,40,20,0,19,1,1});
        if(d.crtcRegister(0)!=0x1a || d.crtcRegister(1)!=20 ||
           d.crtcRegister(6)!=20 || d.crtcRegister(9)!=19 ||
           d.textByte(19*80)!='A' || (d.textByte(19*80+7)&0x3f)!=0)return 465;
        // 40 columns: one JIS glyph consumes one 16-pixel cell.
        call(0x37,0xff);
        graphicsCall(0x2a,{1,5,0x82,0xa0,0xf9,0xfc,'Z'});
        graphicsCall(0x08,{0,19,2,19});
        if(m.displaySharedByte(3)!=8 ||
           m.displaySharedByte(5)!=0x24 || m.displaySharedByte(7)!=0x22 ||
           m.displaySharedByte(9)!=0xfc || m.displaySharedByte(11)!='Z' ||
           d.textByte(19*80+6)!=0 ||
           (d.textByte(19*80+7)&0x3f)!=0)return 544;
        // 20-row JIS raster must use 20*80 bytes per row, not
        // the 25-row 16*80 stride. PF1 is reverse magenta (IRQ).
        // JIS 2422 has first raster 81/42 in the test font.
        for(unsigned p:{0u,1u}) {
            const unsigned base=p*0x10000+19*1600;
            if(bus.readPhysicalVram(base)!=0x7e ||
               bus.readPhysicalVram(base+1)!=0xbd) {
                std::cerr<<"20-row PF JIS raster at "<<std::hex<<base
                         <<": "<<unsigned(bus.readPhysicalVram(base))<<' '
                         <<unsigned(bus.readPhysicalVram(base+1))<<'\n';
                return 666;
            }
        }
        // FM-JWP's label table uses 2120h (not 2121h) between
        // two Kanji. Direct reverse Kanji OUT must fill all 16x16
        // pixels of that blank cell, and normal output clears it.
        out(0x1b);out('G');out(0x0c);
        go(9,17);call(0x34,0x21,0x20);
        const unsigned blankAddr=17*1600+18;
        for(unsigned y=0;y<16;++y)
            for(unsigned x=0;x<2;++x)
                for(unsigned p=0;p<3;++p)
                    if(bus.readPhysicalVram(p*0x10000+blankAddr+y*80+x)
                        !=(p==2?0xff:0))return 669;
        out(0x1b);out('G');out(7);
        go(9,17);call(0x34,0x21,0x20);
        for(unsigned y=0;y<16;++y)
            for(unsigned x=0;x<2;++x)
                for(unsigned p=0;p<3;++p)
                    if(bus.readPhysicalVram(p*0x10000+blankAddr+y*80+x))
                        return 670;
        // An ordinary JIS glyph at the lower edge shares that grid;
        // erasing its text cell must also erase the correct raster.
        go(5,17);out(0x82);out(0xa0);
        const unsigned jwpAddr=17*1600+10;
        if(bus.readPhysicalVram(jwpAddr)!=0x81 ||
           bus.readPhysicalVram(jwpAddr+1)!=0x42)return 667;
        go(5,17);out(' ');
        if(bus.readPhysicalVram(jwpAddr)!=0 ||
           bus.readPhysicalVram(jwpAddr+1)!=0)return 668;
        // Incomplete final lead is blank; a following field is isolated.
        graphicsCall(0x2a,{2,3,'X','Y',0x82});
        if(d.textByte(19*80+8)!='X' || d.textByte(19*80+10)!='Y' ||
           d.textByte(19*80+12)!=0 || d.textByte(19*80+14)!=0)return 545;
        call(0x37,0);
        call(0x2a,2,0);
        call(0x2c,0,0);
        graphicsCall(0x2a,{1,0});
        graphicsCall(0x01,{7,80,25,0,24,0,1});
        graphicsCall(0x07,{0,24,0,24,7,1,'S'});
        call(0x0a);
        if(m.displaySharedByte(10)!=24 || m.displaySharedByte(11)!=0 ||
           d.textByte(24*160)!='S')return 466;
        graphicsCall(0x2a,{1,1,'P'});
        if(d.textByte(24*160)!='S')return 467;
        graphicsCall(0x2a,{1,0});
        graphicsCall(0x01,{7,80,25,0,0,0,1});
        call(0x25,0);
        // 08/09 stock DEB3..DECA: two attribute/code pairs
        // for one full-width JIS glyph. Preserve actual JIS and color.
        go(10,2);out(0x11);out(7);call(0x34,0x24,0x22);
        graphicsCall(0x08,{10,2,11,2});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=4 ||
           m.displaySharedByte(4)!=0x47 || m.displaySharedByte(5)!=0x24 ||
           m.displaySharedByte(6)!=7 || m.displaySharedByte(7)!=0x22) {
            std::cerr<<"JIS block read failed\n";return 401;
        }
        graphicsCall(0x09,{12,2,13,2,0,4,0x45,0x24,5,0x22});
        if(m.displaySharedByte(0)!=0)return 402;
        graphicsCall(0x08,{12,2,13,2});
        if(m.displaySharedByte(3)!=4 || m.displaySharedByte(4)!=0x45 ||
           m.displaySharedByte(5)!=0x24 || m.displaySharedByte(6)!=5 ||
           m.displaySharedByte(7)!=0x22)return 403;
        if(bus.readPhysicalVram(2*1280+12)!=0x81 ||
           bus.readPhysicalVram(2*1280+13)!=0x42)return 404;
        // 09h registers a JIS pair. DOS BS/space/BS must erase it.
        go(14,2);out(8);out(' ');out(8);out(8);out(' ');out(8);
        for(unsigned y=0;y<16;++y)for(unsigned p=0;p<3;++p)
            if(bus.readPhysicalVram(p*0x10000+(32+y)*80+12) ||
               bus.readPhysicalVram(p*0x10000+(32+y)*80+13))return 477;
        call(0x0a);
        if(m.displaySharedByte(3)!=12 || m.displaySharedByte(4)!=2)return 478;
        out(0x0c);
        // A rectangle clipping either half of a JIS glyph must
        // return an ordinary blank in the glyph's color, not a
        // private ownership bit or a truncated JIS wire record.
        graphicsCall(0x09,{10,2,11,2,0,4,0x45,0x24,5,0x22});
        for(BYTE x:std::array<BYTE,2>{10,11}) {
            graphicsCall(0x08,{x,2,x,2});
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=2 ||
               m.displaySharedByte(4)!=5 || m.displaySharedByte(5)!=0x20)
                return 590;
        }
        // A JIS record can be split at every internal byte boundary.
        for(unsigned split=1;split<4;++split) {
            const BYTE record[]={0x46,0x24,6,0x22};
            wait();main->writeCpu(0xfd05,0x80);
            const BYTE header[]={0,0x80,9,14,2,15,2,0,
                                 static_cast<BYTE>(split)};
            for(unsigned i=0;i<sizeof(header);++i)
                main->writeCpu(0xfc80+i,header[i]);
            for(unsigned i=0;i<split;++i)
                main->writeCpu(0xfc89+i,record[i]);
            main->writeCpu(0xfd05,0);wait();
            if(m.displaySharedByte(0)!=0 || !(m.displaySharedByte(1)&0x80))
                return 591;
            wait();main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);main->writeCpu(0xfc81,0);
            main->writeCpu(0xfc82,0x64);
            main->writeCpu(0xfc83,4-split);
            for(unsigned i=split;i<4;++i)
                main->writeCpu(0xfc84+i-split,record[i]);
            main->writeCpu(0xfd05,0);wait();
            if(m.displaySharedByte(0)!=0 || (m.displaySharedByte(1)&0x80))
                return 592;
            graphicsCall(0x08,{14,2,15,2});
            if(m.displaySharedByte(3)!=4)return 593;
            for(unsigned i=0;i<4;++i)
                if(m.displaySharedByte(4+i)!=record[i])return 594;
        }
        // Reject a JIS record that cannot fit the destination rectangle.
        graphicsCall(0x09,{20,2,20,2,0,4,0x46,0x24,6,0x22});
        if(m.displaySharedByte(0)!=0x41)return 595;
        call(0x64);
        if(m.displaySharedByte(0)!=0x46)return 596;
        out(0x0c);
        // Copy full JIS glyphs (including a horizontal overlap).
        go(10,2);out(0x11);out(7);call(0x34,0x24,0x22);
        graphicsCall(0x10,{10,2,11,2,1,0,3});
        if(m.displaySharedByte(0)!=0)return 405;
        graphicsCall(0x08,{11,2,12,2});
        if(m.displaySharedByte(3)!=4 || m.displaySharedByte(4)!=0x47 ||
           m.displaySharedByte(5)!=0x24 || m.displaySharedByte(7)!=0x22)return 406;
        graphicsCall(0x10,{11,2,12,2,0,1,3});
        if(m.displaySharedByte(0)!=0)return 407;
        graphicsCall(0x08,{11,3,12,3});
        if(m.displaySharedByte(3)!=4 || m.displaySharedByte(5)!=0x24 ||
           m.displaySharedByte(7)!=0x22)return 408;
        graphicsCall(0x10,{12,3,12,3,1,0,3});
        if(m.displaySharedByte(0)!=0x46)return 409;
        // JIS elsewhere must not disable ANK-only partial copies.
        graphicsCall(0x09,{2,4,3,4,0,4,5,'A',6,'B'});
        graphicsCall(0x10,{2,4,2,4,1,0,1});
        if(m.displaySharedByte(0)!=0)return 581;
        graphicsCall(0x08,{3,4,3,4});
        if(m.displaySharedByte(4)!=6 || m.displaySharedByte(5)!='A')return 582;
        graphicsCall(0x10,{2,4,2,4,1,0,2});
        if(m.displaySharedByte(0)!=0)return 583;
        graphicsCall(0x08,{3,4,3,4});
        if(m.displaySharedByte(4)!=5 || m.displaySharedByte(5)!='A')return 584;
        // Reject partial copy touching a managed JIS cell, without
        // modifying either source or destination.
        graphicsCall(0x10,{2,4,2,4,9,0xff,2});
        if(m.displaySharedByte(0)!=0x46)return 585;
        graphicsCall(0x10,{11,3,11,3,1,1,1});
        if(m.displaySharedByte(0)!=0x46)return 586;
        graphicsCall(0x08,{11,3,12,3});
        if(m.displaySharedByte(5)!=0x24 || m.displaySharedByte(7)!=0x22)return 587;
        // A disjoint destination must not erase half a glyph outside
        // the requested rectangle. The overlapping move above remains valid.
        graphicsCall(0x10,{2,4,2,4,10,0xff,3});
        if(m.displaySharedByte(0)!=0x46)return 597;
        graphicsCall(0x10,{2,4,2,4,9,0xff,3});
        if(m.displaySharedByte(0)!=0x46)return 598;
        graphicsCall(0x08,{11,3,12,3});
        if(m.displaySharedByte(5)!=0x24 || m.displaySharedByte(7)!=0x22)return 599;
        // Partial scroll must move glyphs and retain their JIS metadata.
        graphicsCall(0x01,{7,80,25,2,2,0,0});
        go(0,3);out(0x0a);
        graphicsCall(0x08,{11,2,12,2});
        if(m.displaySharedByte(3)!=4 || m.displaySharedByte(5)!=0x24 ||
           m.displaySharedByte(7)!=0x22)return 410;
        if(bus.readPhysicalVram(2*1280+11)!=0x81 ||
           bus.readPhysicalVram(2*1280+12)!=0x42 ||
           bus.readPhysicalVram(3*1280+11)!=0)return 411;
        graphicsCall(0x01,{7,80,25,0,0,0,1});
        // 40-column JIS records retain both attribute/code pairs,
        // but consume one physical cell. Mixed ANK/JIS rectangle.
        graphicsCall(0x01,{7,40,25,0,0,0,1});
        graphicsCall(0x09,{2,2,3,2,0,6,0x47,0x24,7,0x22,5,'Z'});
        if(m.displaySharedByte(0)!=0)return 412;
        graphicsCall(0x08,{2,2,3,2});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=6 ||
           m.displaySharedByte(4)!=0x47 || m.displaySharedByte(5)!=0x24 ||
           m.displaySharedByte(6)!=7 || m.displaySharedByte(7)!=0x22 ||
           m.displaySharedByte(8)!=5 || m.displaySharedByte(9)!='Z')return 413;
        // Full-width glyph should occupy two graphics bytes, one cell.
        if(bus.readPhysicalVram(2*1280+4)!=0x81 ||
           bus.readPhysicalVram(2*1280+5)!=0x42)return 414;
        graphicsCall(0x01,{7,80,25,0,0,0,1});
        // Unconnected light pen: status zero, no coordinate update.
        graphicsCall(0x13,{0xff,0x12,0x34});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0 ||
           m.displaySharedByte(4)!=0x12 || m.displaySharedByte(5)!=0x34)return 415;
        // CHANGE COLOR: replace 1->2 and 2->4 simultaneously, not
        // cascading through the newly changed pixels.
        call(0x21,7);call(0x22,0x47);call(0x25,0);
        graphicsCall(0x17,{2,0,0,0,0,1,0,0,1,0,0,2,0});
        graphicsCall(0x1a,{0,0,0,0,0,1,0,0,2,1,2,2,4});
        if(m.displaySharedByte(0)!=0 || bus.readPhysicalVram(0)!=0 ||
           bus.readPhysicalVram(0x10000)!=0x80 ||
           bus.readPhysicalVram(0x20000)!=0x40)return 416;
        // COPY GRAPHICS: source/destination byte offsets, common
        // plane mask, width in bytes, height in rasters.
        graphicsCall(0x33,{7,0,0,0,1,0,1,7,0,1});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(0x10001)!=0x80 ||
           bus.readPhysicalVram(0x20001)!=0x40)return 417;
        graphicsCall(0x33,{7,0,0,0,2,0,1,7,0,1});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(0x10002)!=0x80 ||
           bus.readPhysicalVram(0x20002)!=0x40)return 418;
        // Single source B broadcasts to R/G (not intersection).
        call(0x25,0);
        bus.writeMemory(0xafe1,0x39);
        bus.writeMemory(0,0xa5);
        graphicsCall(0x33,{1,0,0,0,1,0,1,6,0,1});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(1)!=0 ||
           bus.readPhysicalVram(0x10001)!=0xa5 ||
           bus.readPhysicalVram(0x20001)!=0xa5)return 618;
        // Multiple source planes preserve their own plane identity.
        graphicsCall(0x33,{3,0,0,0,2,0,1,4,0,4});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(4)!=0xa5 ||
           bus.readPhysicalVram(0x10005)!=0xa5 ||
           bus.readPhysicalVram(0x20004)!=0)return 619;
        // Clip both width and height, preserving the following row.
        bus.writeMemory(0xafe1,0x39);
        bus.writeMemory(31999,0x96);
        bus.writeMemory(81,0x5a);
        graphicsCall(0x33,{1,0x7c,0xff,0,3,0,3,1,0,80});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(80)!=0x96 ||
           bus.readPhysicalVram(81)!=0x5a)return 620;
        graphicsCall(0x33,{1,0x7d,0,0,1,0,1,1,0,0});
        if(m.displaySharedByte(0)!=0x41)return 621;
        call(0x25,0);
        // 20h character line: attribute/character +3/+4, BE
        // cell coordinate pairs +5..12, flags at +13.
        graphicsCall(0x20,{5,'T',0,2,0,2,0,5,0,5,4});
        if(m.displaySharedByte(0)!=0)return 419;
        for(unsigned i=2;i<=5;++i) {
            graphicsCall(0x08,{static_cast<BYTE>(i),static_cast<BYTE>(i),
                               static_cast<BYTE>(i),static_cast<BYTE>(i)});
            if(m.displaySharedByte(4)!=5 || m.displaySharedByte(5)!='T')return 420;
        }
        graphicsCall(0x20,{6,'R',0,10,0,2,0,12,0,4,6});
        graphicsCall(0x08,{11,3,11,3});
        if(m.displaySharedByte(4)!=6 || m.displaySharedByte(5)!='R')return 421;
        // Character-line coordinates must not silently truncate.
        graphicsCall(0x20,{6,'X',1,10,0,2,0,12,0,4,6});
        if(m.displaySharedByte(0)!=0x46)return 588;
        graphicsCall(0x08,{11,3,11,3});
        if(m.displaySharedByte(4)!=6 || m.displaySharedByte(5)!='R')return 589;
        // 1Fh: initial coordinate, two accepted positions. Queue
        // keyboard movement and CR before the blocking request.
        call(0x21,7);call(0x22,0x47);call(0x25,0);
        m.enqueueDisplayKeyCode(0x0119);
        m.enqueueDisplayKeyCode(0x000d);
        m.enqueueDisplayKeyCode(0x0117);
        m.enqueueDisplayKeyCode(0x000d);
        graphicsCall(0x1f,{7,2,0,100,0,100});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0 ||
           m.displaySharedByte(4)!=0 || m.displaySharedByte(5)!=101 ||
           m.displaySharedByte(6)!=0 || m.displaySharedByte(7)!=100 ||
           m.displaySharedByte(8)!=0 || m.displaySharedByte(9)!=101 ||
           m.displaySharedByte(10)!=0 || m.displaySharedByte(11)!=101)return 422;
        for(unsigned i=0;i<32000;++i)
            if(bus.readPhysicalVram(i)!=0 ||
               bus.readPhysicalVram(0x10000+i)!=0 ||
               bus.readPhysicalVram(0x20000+i)!=0)return 423;
        // Inspect the live stock-style XOR cursor, not only cleanup.
        // At (100,100), horizontal +/-8 and vertical +/-4 overlap
        // at the center, where two XOR operations cancel.
        wait();
        main->writeCpu(0xfd05,0x80);
        main->writeCpu(0xfc80,0);
        main->writeCpu(0xfc81,0);
        main->writeCpu(0xfc82,0x1f);
        main->writeCpu(0xfc83,7);
        main->writeCpu(0xfc84,1);
        main->writeCpu(0xfc85,0);
        main->writeCpu(0xfc86,100);
        main->writeCpu(0xfc87,0);
        main->writeCpu(0xfc88,100);
        main->writeCpu(0xfd05,0);
        for(unsigned i=0;i<100000;++i)m.executeOne();
        for(unsigned plane=0;plane<3;++plane) {
            for(unsigned y=95;y<=105;++y) {
                for(unsigned x=91;x<=109;++x) {
                    const bool expected=(y==100 && x>=92 && x<=108 && x!=100) ||
                                        (x==100 && y>=96 && y<=104 && y!=100);
                    const auto v=bus.readPhysicalVram(plane*0x10000+y*80+x/8);
                    if(bool(v&(0x80u>>(x&7)))!=expected)return 624;
                }
            }
        }
        m.enqueueDisplayKeyCode(0x000d);
        wait();
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(5)!=100 ||
           m.displaySharedByte(7)!=100)return 625;
        for(unsigned i=0;i<32000;++i)
            if(bus.readPhysicalVram(i)!=0 ||
               bus.readPhysicalVram(0x10000+i)!=0 ||
               bus.readPhysicalVram(0x20000+i)!=0)return 626;
        // Stock 1Fh wraps to the opposite endpoint, discarding overshoot.
        for(const unsigned mode : {0x47u,0x07u}) {
            call(0x22,mode);call(0x25,0);
            const unsigned bottom=(mode&0x40)?399:199;
            m.enqueueDisplayKeyCode(0x0030); // step 10
            m.enqueueDisplayKeyCode(0x0118); // left
            m.enqueueDisplayKeyCode(0x0116); // up
            m.enqueueDisplayKeyCode(0x000d);
            m.enqueueDisplayKeyCode(0x0119); // right
            m.enqueueDisplayKeyCode(0x0117); // down
            m.enqueueDisplayKeyCode(0x000d);
            graphicsCall(0x1f,{7,2,0,3,0,3});
            if(m.displaySharedByte(0)!=0 ||
               m.displaySharedByte(4)!=2 || m.displaySharedByte(5)!=127 ||
               m.displaySharedByte(6)!=(bottom>>8) ||
               m.displaySharedByte(7)!=(bottom&255) ||
               m.displaySharedByte(8)!=0 || m.displaySharedByte(9)!=0 ||
               m.displaySharedByte(10)!=0 || m.displaySharedByte(11)!=0)return 622;
            for(unsigned i=0;i<32000;++i)
                if(bus.readPhysicalVram(i)!=0 ||
                   bus.readPhysicalVram(0x10000+i)!=0 ||
                   bus.readPhysicalVram(0x20000+i)!=0)return 623;
        }
        call(0x22,0x47);
        // Shifted arrows use a fixed 20-pixel step, without
        // changing the digit-selected step of ordinary arrows.
        m.enqueueDisplayKeyCode(0x0033); // select 3
        m.enqueueDisplayKeyCode(0x0139); // shift-right
        m.enqueueDisplayKeyCode(0x000d);
        m.enqueueDisplayKeyCode(0x0137); // shift-down
        m.enqueueDisplayKeyCode(0x000d);
        m.enqueueDisplayKeyCode(0x0138); // shift-left
        m.enqueueDisplayKeyCode(0x000d);
        m.enqueueDisplayKeyCode(0x0136); // shift-up
        m.enqueueDisplayKeyCode(0x000d);
        m.enqueueDisplayKeyCode(0x0119); // ordinary right, still 3
        m.enqueueDisplayKeyCode(0x0117); // ordinary down, still 3
        m.enqueueDisplayKeyCode(0x000d);
        graphicsCall(0x1f,{7,5,0,100,0,100});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0)return 627;
        const std::array<unsigned,10> cursorCoords{
            120,100,120,120,100,120,100,100,103,103};
        for(unsigned i=0;i<cursorCoords.size();++i)
            if(m.displaySharedByte(4+2*i)!=(cursorCoords[i]>>8) ||
               m.displaySharedByte(5+2*i)!=(cursorCoords[i]&255)) {
                std::cerr<<"1Fh coordinate "<<i<<": expected "<<cursorCoords[i]
                         <<", got "<<((unsigned(m.displaySharedByte(4+2*i))<<8) |
                                      unsigned(m.displaySharedByte(5+2*i)))<<"\n";
                return 628;
            }
        for(unsigned i=0;i<32000;++i)
            if(bus.readPhysicalVram(i)!=0 ||
               bus.readPhysicalVram(0x10000+i)!=0 ||
               bus.readPhysicalVram(0x20000+i)!=0)return 629;
        // Preserve the compatible Ctrl-C escape route and prove
        // that cancellation after movement restores a nonzero image.
        call(0x25,5);
        m.enqueueDisplayKeyCode(0x0119);
        m.enqueueDisplayKeyCode(0x0137);
        m.enqueueDisplayKeyCode(0x0003);
        graphicsCall(0x1f,{7,2,0,100,0,100});
        if(m.displaySharedByte(0)!=0x46)return 630;
        for(unsigned i=0;i<32000;++i)
            if(bus.readPhysicalVram(i)!=0xff ||
               bus.readPhysicalVram(0x10000+i)!=0 ||
               bus.readPhysicalVram(0x20000+i)!=0xff)return 631;
        call(0x25,0);
        graphicsCall(0x1f,{7,0,0,100,0,100});
        if(m.displaySharedByte(0)!=0x46)return 424;
        out(0x0c);
        // JIS metadata must never appear in any graphics page.
        // The former reserved range 7580..7D4F on the third
        // plane is actually visible, including when page 2 is shown.
        call(0x21,0x17);call(0x22,0x57);call(0x25,0);
        call(0x21,7);call(0x22,0x47);call(0x25,0);
        go(0,0);out(0x11);out(7);call(0x34,0x24,0x22);
        go(78,24);call(0x34,0x24,0x22);
        for(unsigned i=0;i<0x8000;++i)
            if(bus.readPhysicalVram(0x28000+i)!=0)return 425;
        graphicsCall(0x08,{78,24,79,24});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=4 ||
           m.displaySharedByte(5)!=0x24 || m.displaySharedByte(7)!=0x22)return 426;
        // A clear of the other graphics page must not erase metadata.
        // Directly overwrite the old reservation without changing
        // the active page (explicit page switching forgets ownership).
        bus.writeMemory(0xafe1,0xbc);bus.writeMemory(0xafe3,0x10);
        bus.writeMemory(0xafe8,0);bus.writeMemory(0xafe9,0);
        bus.writeMemory(0x7580,0xff);bus.writeMemory(0x7581,0xff);
        bus.writeMemory(0xafe3,0);bus.writeMemory(0xafe1,7);
        graphicsCall(0x08,{0,0,1,0});
        if(m.displaySharedByte(3)!=4 || m.displaySharedByte(5)!=0x24 ||
           m.displaySharedByte(7)!=0x22)return 427;
        // Clear test data from both pages before subsequent tests.
        call(0x21,0x17);call(0x25,0);call(0x21,7);
        call(0x25,0);out(0x0c);
        // Odd-column JIS leads share no record with the next
        // non-overlapping glyph; both retain independent attributes.
        out(0x0c);go(1,2);out(0x1b);out('G');out(5);
        call(0x34,0x24,0x22);
        go(3,2);out(0x1b);out('G');out(7);
        call(0x34,0x23,0x46);
        graphicsCall(0x08,{1,2,4,2});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=8 ||
           m.displaySharedByte(4)!=0x45 || m.displaySharedByte(5)!=0x24 ||
           m.displaySharedByte(7)!=0x22 || m.displaySharedByte(8)!=0x47 ||
           m.displaySharedByte(9)!=0x23 || m.displaySharedByte(11)!=0x46)return 431;
        // Full-screen scroll must keep markers and code records in sync.
        go(0,24);out(0x0a);
        graphicsCall(0x08,{1,1,4,1});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=8 ||
           m.displaySharedByte(5)!=0x24 || m.displaySharedByte(9)!=0x23)return 432;
        // Changing graphics page forgets markers without clearing raster.
        call(0x21,0x17);call(0x21,7);
        graphicsCall(0x08,{1,1,4,1});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=8 ||
           m.displaySharedByte(4)!=0 || m.displaySharedByte(5)!=0x20)return 433;
        out(0x0c);
        // RAM-2: PF/console state now lives in real private RAM.
        // Define and read the last PF slot, including all 15 bytes.
        graphicsCall(0x2a,{10,15,'a','b','c','d','e','f','g','h',
                           'i','j','k','l','m','n','o'});
        if(m.displaySharedByte(0)!=0 || bus.readMemory(0x9d90)!=15 ||
           bus.readMemory(0x9d9f)!='o')return 434;
        graphicsCall(0x2b,{10});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=15 ||
           m.displaySharedByte(4)!='a' || m.displaySharedByte(18)!='o')return 435;
        // Restore the initially empty PF10 slot for the later
        // reset-default PF checks (360) in this same machine instance.
        graphicsCall(0x2a,{10,0});
        if(m.displaySharedByte(0)!=0)return 438;
        for(unsigned i=0;i<16;++i)
            if(bus.readMemory(0x9d90+i)!=0)return 439;
        // All previous drawing, PAINT, input and interrupt regressions
        // must leave the S guard and the unused generated-code tail alone.
        for(unsigned i=0;i<16;++i)
            if(bus.readMemory(0x9e80+i)!=(i&1?0x5a:0xa5))return 436;
        for(unsigned i=0x9045;i<0x9048;++i)
            if(bus.readMemory(i)!=0)return 437;
        // RAM-3: verify the generated kernel for all plane/color/mode
        // combinations against an independent pixel model. A sparse
        // horizontal style ensures the generated path is selected.
        // Seed two bytes of each plane directly instead of clearing
        // the full screen for every combination.
        call(0x22,0x47);
        // Mode 1 substitutes the saved erase color; deliberately
        // use a nonzero value independent of the requested color.
        call(0x21,7);call(0x25,3);
        for(unsigned mask=0;mask<8;++mask)
            for(unsigned color=0;color<8;++color)
                for(unsigned mode=0;mode<5;++mode) {
                    call(0x21,7);
                    const unsigned addr=12*80+4;
                    for(unsigned plane=0;plane<3;++plane) {
                        bus.writeMemory(0xafe1,BYTE(0x38|(plane<<6)|(1u<<plane)));
                        bus.writeMemory(addr,0xa5);
                        bus.writeMemory(addr+1,0x5a);
                    }
                    call(0x21,BYTE(mask));
                    graphicsCall(0x15,{BYTE(color),BYTE(mode),0,32,0,12,
                                        0,47,0,12,3,0x96,0x21});
                    if(m.displaySharedByte(0)!=0)return 440;
                    for(unsigned plane=0;plane<3;++plane)
                        for(unsigned j=0;j<2;++j) {
                            const unsigned old=j?0x5a:0xa5;
                            const unsigned bits=j?0x21:0x96;
                            unsigned expected=old;
                            if(mask&(1u<<plane)) {
                                if((mode==1?3u:color)&(1u<<plane)) {
                                    if(mode<3)expected=old|bits;
                                    else if(mode==4)expected=old^bits;
                                } else if(mode<2||mode==3)expected=old&~bits;
                            }
                            if(bus.readPhysicalVram(plane*0x10000+addr+j)!=
                               BYTE(expected)) {
                                std::cerr<<"RAM-3 kernel: mask="<<mask
                                         <<" color="<<color<<" mode="<<mode
                                         <<" plane="<<plane<<" byte="<<j<<'\n';
                                return 441;
                            }
                        }
                }
        // Exact generated machine code for replace, color 5,
        // all planes: set, clear, set, RTS.
        call(0x21,7);
        graphicsCall(0x15,{5,0,0,32,0,12,0,47,0,12,3,0x88,0x88});
        const BYTE kernel[]={
            0x86,0x39,0xb7,0xaf,0xe1,0x1f,0x98,0xaa,0x84,0xa7,0x84,
            0x86,0x7a,0xb7,0xaf,0xe1,0x1f,0x98,0x43,0xa4,0x84,0xa7,0x84,
            0x86,0xbc,0xb7,0xaf,0xe1,0x1f,0x98,0xaa,0x84,0xa7,0x84,0x39};
        for(unsigned i=0;i<sizeof(kernel);++i)
            if(bus.readMemory(0x9020+i)!=kernel[i])return 442;
        // A repeated call with identical key uses the cached kernel,
        // even if X/Y and pattern change. Check actual reuse with a
        // RAM-write observer unavailable for private RAM: the cache
        // validity byte and key must remain consistent.
        graphicsCall(0x15,{5,0,0,41,0,13,0,59,0,13,3,0x96,0x21});
        if(bus.readMemory(0x9cd4)!=1 || bus.readMemory(0x9cd5)!=7 ||
           bus.readMemory(0x9cd6)!=5 || bus.readMemory(0x9cd7)!=0)return 443;
        for(unsigned i=0;i<sizeof(kernel);++i)
            if(bus.readMemory(0x9020+i)!=kernel[i])return 444;
        // Zero affected planes generate only RTS, including when
        // the first kernel after reset has a zero-valued key.
        call(0x21,0);
        graphicsCall(0x15,{0,0,0,32,0,12,0,47,0,12,3,0x88,0x88});
        if(bus.readMemory(0x9020)!=0x39)return 445;
        call(0x21,7);call(0x25,0);
        for(unsigned i=0x9045;i<0x9048;++i)
            if(bus.readMemory(i)!=0)return 446;
        for(unsigned i=0;i<16;++i)
            if(bus.readMemory(0x9e80+i)!=(i&1?0x5a:0xa5))return 447;
        // RAM-4: long periodic and alternating styles, including
        // odd/even interior lengths and partial edges, all logical modes.
        for(unsigned pattern:{0x8888u,0xaaaau,0x9621u,0xffffu,0x0101u})
            for(unsigned len:{1u,2u,3u,7u,8u,9u,16u,17u,24u,25u,39u,631u})
                for(bool rev:{false,true})
                    for(BYTE mode:{BYTE{0},BYTE{2},BYTE{3},BYTE{4}}) {
                        call(0x21,7);
                        const unsigned y=19,x0=3,x1=x0+len-1;
                        // Set row to color 5 with a single solid span.
                        graphicsCall(0x15,{5,0,0,0,0,BYTE(y),2,127,0,BYTE(y),0});
                        call(0x21,3);
                        const unsigned a=rev?x1:x0,b=rev?x0:x1;
                        graphicsCall(0x15,{2,mode,BYTE(a>>8),BYTE(a),0,BYTE(y),
                            BYTE(b>>8),BYTE(b),0,BYTE(y),3,
                            BYTE(pattern>>8),BYTE(pattern)});
                        if(m.displaySharedByte(0)!=0)return 448;
                        for(unsigned x=0;x<640;++x) {
                            bool hit=x>=x0&&x<=x1&&
                                (pattern&(0x8000u>>((rev?x1-x:x-x0)&15)));
                            unsigned expected=hit?(mode<2?6:mode==3?4:7):5;
                            for(unsigned p=0;p<3;++p)
                                if(bool(bus.readPhysicalVram(p*0x10000+
                                    y*80+x/8)&(0x80u>>(x&7)))!=
                                    bool(expected&(1u<<p)))return 449;
                        }
                    }
        call(0x21,7);call(0x25,0);
        // Command-end mode: event 01 carries command/result.
        call(0x11,1);
        auto checkEnd=[&](BYTE command,BYTE status) {
            for(unsigned i=0;i<200000;++i) {
                if((m.systemBoard().eventStatus()&1) &&
                   main->readCpu(0xfd20)==1 &&
                   main->readCpu(0xfd21)==command &&
                   main->readCpu(0xfd22)==status)return true;
                m.executeOne();
            }
            return false;
        };
        if(!checkEnd(0x11,0))return 384;
        (void)main->readCpu(0xfd04);main->writeCpu(0xfd04,0);
        call(0x0a);
        if(!checkEnd(0x0a,0))return 385;
        (void)main->readCpu(0xfd04);main->writeCpu(0xfd04,0);
        // Stock CACB reports 64/00 for intermediate chunks;
        // CA88 reports the original command on final completion.
        auto ackEnd=[&] {
            (void)main->readCpu(0xfd04);
            main->writeCpu(0xfd04,0);
        };
        auto endString=[&](BYTE cmd,BYTE flags) {
            wait();
            main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);
            main->writeCpu(0xfc81,flags);
            main->writeCpu(0xfc82,cmd);
            main->writeCpu(0xfc83,0); // empty counted string
            main->writeCpu(0xfd05,0);
            wait();
        };
        endString(3,0x80);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(1)!=0x80 ||
           !checkEnd(0x64,0))return 657;
        // Final request before the intermediate ACK must queue
        // behind it without replacing the in-flight event.
        endString(0x64,0);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(1)!=0 ||
           !checkEnd(0x64,0))return 658;
        ackEnd();
        if(!checkEnd(3,0))return 659;
        ackEnd();
        // 06h GET crosses a mailbox boundary (160 characters).
        graphicsCall(0x06,{0,0,79,1});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(1)!=0x80 ||
           !checkEnd(0x64,0))return 660;
        ackEnd();
        call(0x64);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(1)!=0 ||
           !checkEnd(0x06,0))return 661;
        ackEnd();
        call(0x64);
        if(m.displaySharedByte(0)!=0x46 || !checkEnd(0x64,0x46))return 662;
        ackEnd();
        // A different command abandons a pending transfer.
        endString(3,0x80);
        if(!checkEnd(0x64,0))return 663;
        ackEnd();
        call(0x0a);
        if(!checkEnd(0x0a,0))return 664;
        ackEnd();
        call(0x64);
        if(!checkEnd(0x64,0x46))return 665;
        ackEnd();
        call(0x11,0);
        for(unsigned i=0;i<1000;++i)m.executeOne();
        if(m.systemBoard().eventStatus()&1)return 386;
        out(0x0c);
        // 3Dh/3Eh use fixed slots. The clock and down-counter
        // progress asynchronously, so test immutable slots separately.
        const auto timerSet=[&](BYTE mask,BYTE base) {
            wait();
            main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);
            main->writeCpu(0xfc81,0);
            main->writeCpu(0xfc82,0x3d);
            main->writeCpu(0xfc83,mask);
            for(unsigned i=0;i<17;++i)
                main->writeCpu(0xfc84+i,static_cast<BYTE>(base+i));
            main->writeCpu(0xfd05,0);
            wait();
        };
        timerSet(0x1f,0x10);
        if(m.displaySharedByte(0)!=0)return 328;
        call(0x3e,0xa5);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0xa5 ||
           m.displaySharedByte(4)!=0x10)return 329;
        for(unsigned i=5;i<=16;++i)
            if((i<=8 || i>=13) && m.displaySharedByte(4+i)!=0x10+i)return 330;
        timerSet(0x14,0x40);
        timerSet(0xe0,0x70);
        call(0x3e);
        for(unsigned i=5;i<=16;++i)
            if((i<=8 || i>=13) && m.displaySharedByte(4+i)!=0x40+i)return 331;
        timerSet(0x01,0x80);
        call(0x3e);
        if(m.displaySharedByte(4)!=0x80 ||
           m.displaySharedByte(9)!=0x45)return 334;
        // Configure a rollover near midnight and a short binary timer.
        graphicsCall(0x3d,{0x1f,0x0f,23,59,59,49,0,0,0,0,
                            0,0,0,1,0,0,0,8});
        // Wait until at least one 20 ms virtual-time NMI completed.
        for(unsigned i=0;i<200000 && bus.readMemory(0x9ce4)==23;++i)
            m.executeOne();
        call(0x3e);
        if(m.displaySharedByte(5)!=0 || m.displaySharedByte(6)!=0 ||
           m.displaySharedByte(7)!=0 || m.displaySharedByte(8)>2)return 335;
        if(m.displaySharedByte(4)!=0x0d ||
           m.displaySharedByte(13)!=0 || m.displaySharedByte(14)!=0 ||
           m.displaySharedByte(15)!=0 || m.displaySharedByte(16)>8 ||
           m.displaySharedByte(16)<6)return 336;
        // Timer notification must not depend on keyboard flag 12.
        for(unsigned i=0;i<200000 && !(m.systemBoard().eventStatus()&1);++i)
            m.executeOne();
        if(!(m.systemBoard().eventStatus()&1) ||
           main->readCpu(0xfd20)!=0x70)return 337;
        // New alarm and timer expiration while previous event is unacked.
        graphicsCall(0x3d,{0x1f,3,12,34,56,0,12,34,56,1,
                            0,0,0,1,0,0,0,0});
        for(unsigned i=0;i<200000 && (bus.readMemory(0x9cf6)&0x30)!=0x30;++i)
            m.executeOne();
        if(main->readCpu(0xfd20)!=0x70 ||
           (bus.readMemory(0x9cf6)&0x30)!=0x30)return 338;
        (void)main->readCpu(0xfd04);
        main->writeCpu(0xfd04,0);
        // FD20 is written before the ROM asserts ATTENTION via AFE7.
        // Wait for both parts of the publication, not just the data latch.
        for(unsigned i=0;i<200000 &&
            (!(m.systemBoard().eventStatus()&1) || main->readCpu(0xfd20)!=0x30);++i)
            m.executeOne();
        if(main->readCpu(0xfd20)!=0x30 ||
           !(m.systemBoard().eventStatus()&1))return 339;
        (void)main->readCpu(0xfd04);
        main->writeCpu(0xfd04,0);
        timerSet(0x1f,0);
        for(int i=0;i<1000;++i)m.executeOne();
        // 40h: next seconds carry displays HH:MM:SS without changing
        // console coordinates or field-boundary attribute bit.
        go(7,3);
        const unsigned clockAddress=0x8000+2*(2*80+10);
        bus.writeMemory(clockAddress+1,0x80);
        graphicsCall(0x40,{1,0x45,10,2});
        graphicsCall(0x3d,{0x1f,0,12,34,55,49,0,0,0,0,
                            0,0,0,0,0,0,0,0});
        for(unsigned i=0;i<200000 && bus.readMemory(clockAddress)!='1';++i)
            m.executeOne();
        for(unsigned i=0;i<1000;++i)m.executeOne();
        const char expectedClock[]="12:34:56";
        for(unsigned i=0;i<8;++i)
            if(bus.readMemory(clockAddress+2*i)!=expectedClock[i] ||
               bus.readMemory(clockAddress+2*i+1)!=(i?5:0x85))return 340;
        call(0x0a);
        if(m.displaySharedByte(3)!=7 || m.displaySharedByte(4)!=3)return 341;
        call(0x40,0);
        graphicsCall(0x3d,{2,0,1,2,3,49});
        for(unsigned i=0;i<200000 && bus.readMemory(0x9ce6)==3;++i)
            m.executeOne();
        for(unsigned i=0;i<1000;++i)m.executeOne();
        for(unsigned i=0;i<8;++i)
            if(bus.readMemory(clockAddress+2*i)!=expectedClock[i])return 342;
        // F-BASIC86 immediately enters blocking 04h after CLOCK ON.
        // The clock must update while BUSY, before a key terminates input.
        graphicsCall(0x40,{1,5,10,2});
        graphicsCall(0x3d,{2,0,12,34,57,0});
        wait();
        main->writeCpu(0xfd05,0x80);
        main->writeCpu(0xfc80,0);
        main->writeCpu(0xfc81,0);
        main->writeCpu(0xfc82,4);
        main->writeCpu(0xfc83,0);
        main->writeCpu(0xfd05,0);
        // Run the same instruction-by-instruction timebase used by
        // the other mailbox tests; allow up to two virtual seconds.
        // Match the actual text, not just the time counter.
        const std::string nextClock="12:34:58";
        auto clockText=[&] {
            std::string s;
            for(unsigned i=0;i<8;++i)
                s+=static_cast<char>(bus.readMemory(clockAddress+2*i));
            return s;
        };
        bool clockUpdated=false;
        for(unsigned i=0;i<1400000;++i) {
            m.executeOne();
            if(clockText()==nextClock && (m.mainFd05Status()&0x80)) {
                clockUpdated=true;
                break;
            }
        }
        if(!clockUpdated) {
            std::cerr<<"Clock while 04h BUSY: text='"<<clockText()
                     <<"' expected='"<<nextClock<<"' time="
                     <<unsigned(bus.readMemory(0x9ce4))<<':'
                     <<unsigned(bus.readMemory(0x9ce5))<<':'
                     <<unsigned(bus.readMemory(0x9ce6))<<'.'
                     <<unsigned(bus.readMemory(0x9ce7))
                     <<" flags="<<unsigned(bus.readMemory(0x9cf7))
                     <<" lock="<<unsigned(bus.readMemory(0x9cf4))
                     <<" pending="<<unsigned(bus.readMemory(0x9cf5))
                     <<" FD05="<<std::hex<<unsigned(m.mainFd05Status())
                     <<" subPC="<<m.displayCpuPc()<<'\n';
            return 344;
        }
        m.enqueueDisplayKeyCode(0x000d);
        wait();
        call(0x40,0);
        timerSet(0x1f,0);
        out(0x0c);
        // 26h absolute/relative origins, independent active/display pages.
        call(0x21,7);call(0x22,0x47);
        call(0x26,0,0x01,0x20);
        if(d.graphicsOffset()!=0x120 || d.graphicsDisplayAddress()!=0x120)return 315;
        call(0x26,1,0xff,0xe0);
        if(d.graphicsOffset()!=0x100 || d.graphicsDisplayAddress()!=0x100)return 316;
        call(0x21,0x0f);
        if(d.graphicsOffset()!=0 || d.graphicsDisplayAddress()!=0x100)return 317;
        call(0x26,0,0x02,0x00);
        if(d.graphicsOffset()!=0x200 || d.graphicsDisplayAddress()!=0x100)return 318;
        call(0x22,0x4f);
        if(d.graphicsDisplayAddress()!=0x200)return 319;
        call(0x21,7);call(0x22,0x47);
        if(d.graphicsOffset()!=0x100 || d.graphicsDisplayAddress()!=0x100)return 320;
        // Drawing at logical (0,0) must use the hardware origin once.
        graphicsCall(0x17,{1,0,0,0,0,1,0});
        if(bus.readPhysicalVram(0x100)!=0x80 || bus.readPhysicalVram(0)!=0)return 321;
        call(0x26,0,0,0);call(0x25,0);
        call(0x21,0x0f);call(0x26,0,0,0);call(0x21,7);
        // Flag 6 hardware text scroll: flag 14 independently couples graphics.
        call(0x0c,0,0x43);go(0,24);out(0x0a);
        if(d.graphicsDisplayAddress()!=0 || d.textStartAddress()!=160)return 322;
        call(0x0f,14);go(0,24);out(0x0a);
        if(d.graphicsDisplayAddress()!=1280 || d.graphicsOffset()!=1280 ||
           d.textStartAddress()!=320)return 323;
        call(0x0c,0,3);out(0x1b);out('*');
        // Alternate control table (stock CC3Eh).
        go(5,3);call(0x0f,8);out(0x0b);
        call(0x0a);
        if(m.displaySharedByte(3)!=5 || m.displaySharedByte(4)!=2)return 324;
        out(0x0c);call(0x0a);
        if(m.displaySharedByte(3)!=6 || m.displaySharedByte(4)!=2)return 325;
        out(0x1e);call(0x0a);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=0)return 326;
        call(0x0e,8);out(0x1b);out('*');
        call(0x0f,5);go(7,3);out(0x0d);call(0x0a);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=4)return 471;
        go(7,3);out(0x0a);call(0x0a);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=4)return 472;
        call(0x0e,5);go(7,3);out(0x0d);call(0x0a);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=3)return 473;
        go(7,3);out(0x0a);call(0x0a);
        if(m.displaySharedByte(3)!=7 || m.displaySharedByte(4)!=4)return 474;
        call(0x0f,13);go(79,4);out('A');out('B');call(0x0a);
        if(m.displaySharedByte(3)!=79 || m.displaySharedByte(4)!=4)return 475;
        call(0x0e,13);out('C');call(0x0a);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=5)return 476;
        out(0x1b);out('*');
        // D1D4: flag 1 selects raw characters vs control execution.
        go(3,2);call(0x0e,1);out(0x0d);out(0x1b);out(0x7f);
        if(d.textByte(2*160+6)!=0x0d ||
           d.textByte(2*160+8)!=0x1b)return 479;
        call(0x0a);
        if(m.displaySharedByte(3)!=5 || m.displaySharedByte(4)!=2)return 480;
        call(0x0f,1);out(0x0d);call(0x0a);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=2)return 481;
        // Native repeat consumes the count and character, including
        // across separate mailbox calls; alternate table ignores 13h.
        go(8,2);out(0x13);out(3);out('R');call(0x0a);
        for(unsigned x=8;x<11;++x)
            if(d.textByte(2*160+x*2)!='R')return 482;
        if(m.displaySharedByte(3)!=11)return 483;
        // D324: TAB writes blanks. Flag 2 activates the bitmap.
        go(0,3);out('A');out('B');out('C');out('D');
        go(1,3);out(9);call(0x0a);
        if(d.textByte(3*160+2)!=' ' || m.displaySharedByte(3)!=2)return 484;
        graphicsCall(0x0b,{0x08,0,0,0,0,0,0,0,0,0});
        call(0x0f,2);go(0,3);out(9);call(0x0a);
        if(m.displaySharedByte(3)!=4)return 485;
        // Last byte of the ten-byte bitmap, including column 79.
        graphicsCall(0x0b,{0,0,0,0,0,0,0,0,0,1});
        go(76,3);out(9);call(0x0a);
        if(m.displaySharedByte(3)!=79 || m.displaySharedByte(4)!=3)return 600;
        out(9);call(0x0a);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=4)return 601;
        call(0x0e,2);
        // D96D/D98C/D9BA constrain vertical movement to region.
        graphicsCall(0x01,{7,80,25,2,3,0,0});
        go(0,2);out(0x1e);call(0x0a);
        if(m.displaySharedByte(4)!=4)return 486;
        out(0x1f);call(0x0a);
        if(m.displaySharedByte(4)!=2)return 487;
        graphicsCall(0x01,{7,80,25,0,0,0,1});
        // 15h fills graphics with the saved erase color without
        // changing text; 16h additionally clears the console.
        call(0x21,7);call(0x22,0x47);call(0x25,1);
        go(3,3);out('Q');bus.writeMemory(0,0);
        out(0x15);
        if(bus.readPhysicalVram(0)!=0xff ||
           d.textByte(3*160+6)!='Q')return 488;
        call(0x25,0);bus.writeMemory(0,0xff);out(0x16);
        if(bus.readPhysicalVram(0)!=0 || d.textByte(3*160+6)!=0)return 489;
        call(0x21,7);
        call(0x22,0x47);
        graphicsCall(0x17,{1,0,9,0,2,1,0});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(161)!=0x40)return 112;
        graphicsCall(0x15,{2,0,0,0,0,3,0,9,0,3,0});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(0x10000+240)!=0xff ||
           bus.readPhysicalVram(0x10000+241)!=0xc0)return 113;
        graphicsCall(0x16,{4,0,3,0,0,0,4,0,2,0,4,0,2,0,6});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(0x20000+320)!=0xe0 ||
           bus.readPhysicalVram(0x20000+480)!=0x20)return 114;
        graphicsCall(0x17,{1,0,9,0,2,1,4});
        if(bus.readPhysicalVram(161)!=0)return 115;
        call(0x25,0);
        // Filled rectangle (reversed endpoints), AND/OR and shared XOR
        // vertex. Test raw VRAM rather than visual approximation.
        graphicsCall(0x15,{3,0,0,11,0,11,0,9,0,9,2});
        for(unsigned y=9;y<=11;++y) {
            if(bus.readPhysicalVram(y*80+1)!=0x70 ||
               bus.readPhysicalVram(0x10000 + y*80+1)!=0x70 ||
               bus.readPhysicalVram(0x20000 + y*80+1)!=0)return 116;
        }
        graphicsCall(0x17,{1,0,10,0,10,4,2});
        graphicsCall(0x17,{1,0,10,0,10,5,3});
        if(bus.readPhysicalVram(801)!=0x70 ||
           bus.readPhysicalVram(0x10000+801)!=0x50 ||
           bus.readPhysicalVram(0x20000+801)!=0x20)return 117;
        graphicsCall(0x16,{1,4,3,0,0,0,20,0,2,0,20,0,2,0,22});
        if(bus.readPhysicalVram(1600)!=0xe0 ||
           bus.readPhysicalVram(1680)!=0x20 ||
           bus.readPhysicalVram(1760)!=0x20)return 118;
        graphicsCall(0x16,{1,4,3,0,0,0,20,0,2,0,20,0,2,0,22});
        if(bus.readPhysicalVram(1600)!=0 ||
           bus.readPhysicalVram(1680)!=0 ||
           bus.readPhysicalVram(1760)!=0)return 119;
        // Draw on page 1 (400-line physical slot 2) without changing
        // display page 0. Then switch scanout only.
        call(0x21,0x17);
        graphicsCall(0x17,{1,0,0,0,0,4,0});
        if(bus.readPhysicalVram(0x28000)!=0x80 ||
           bus.readPhysicalVram(0x20000)!=0)return 120;
        call(0x22,0x57);
        if(DisplayBitmap::captureGuestFrame(bus,true).argb[0]!=0xff0000ffu)
            return 121;
        call(0x22,0x47);
        if(DisplayBitmap::captureGuestFrame(bus,true).argb[0]!=0xff000000u)
            return 122;
        call(0x25,0);
        if(bus.readPhysicalVram(0x28000)!=0)return 185;
        call(0x21,7);
        call(0x25,0);
        // 200-line erase must affect only its selected 16KiB page.
        call(0x22,7);
        call(0x21,0x17);
        bus.writeMemory(0xafe1,7);
        bus.writeMemory(0,0xa5);
        call(0x21,0x1f);
        bus.writeMemory(0xafe1,7);
        bus.writeMemory(0,0x5a);
        call(0x21,0x17);
        call(0x25,0);
        if(bus.readPhysicalVram(0x8000)!=0 ||
           bus.readPhysicalVram(0xc000)!=0x5a)return 186;
        call(0x21,0x1f);
        call(0x25,0);
        call(0x21,7);
        call(0x22,0x47);
        // DEMO-1 4450/4480 specify &HCFFC, a 16-bit LINE style.
        // 15h shape 3, mask +14/+15. Check MSB-first phase on
        // horizontal and diagonal lines, transparent gaps and reset.
        graphicsCall(0x15,{7,0,0,16,0,4,0,47,0,4,3,0xcf,0xfc});
        if(m.displaySharedByte(0)!=0)return 218;
        for(unsigned x=16;x<=47;++x) {
            bool expected=bool(0xcffcu&(0x8000u>>((x-16)&15)));
            for(unsigned p=0;p<3;++p)
                if(bool(bus.readPhysicalVram(p*0x10000+4*80+x/8)&
                        (0x80u>>(x&7)))!=expected)return 219;
        }
        graphicsCall(0x15,{2,0,0,40,0,8,0,24,0,24,3,0x80,0x01});
        if(m.displaySharedByte(0)!=0)return 220;
        for(unsigned i=0;i<=16;++i) {
            unsigned x=40-i,y=8+i;
            if(bool(bus.readPhysicalVram(0x10000+y*80+x/8)&
                    (0x80u>>(x&7)))!=(i==0||i==15||i==16))return 221;
        }
        graphicsCall(0x15,{1,0,0,16,0,5,0,31,0,5,3,0,0});
        if(m.displaySharedByte(0)!=0||bus.readPhysicalVram(5*80+2)!=0)
            return 222;
        graphicsCall(0x15,{1,0,0,16,0,5,0,31,0,5,0});
        if(bus.readPhysicalVram(5*80+2)!=0xff)return 223;
        call(0x25,0);
        // Patterned axis fast path: all start phases, both directions,
        // non-periodic asymmetric masks, edge masks and inactive planes.
        for(unsigned phase=0;phase<8;++phase)
            for(bool rev:{false,true})
                for(bool vert:{false,true})
                    for(BYTE mode:{BYTE{0},BYTE{2},BYTE{3},BYTE{4}}) {
                        call(0x21,7);
                        graphicsCall(0x15,{5,0,0,0,0,0,0,63,0,63,2});
                        call(0x21,3);
                        unsigned a=phase+8,b=phase+37;
                        unsigned x0=vert?phase+3:(rev?b:a);
                        unsigned y0=vert?(rev?b:a):phase+3;
                        unsigned x1=vert?x0:(rev?a:b);
                        unsigned y1=vert?(rev?a:b):y0;
                        graphicsCall(0x15,{2,mode,0,BYTE(x0),0,BYTE(y0),
                            0,BYTE(x1),0,BYTE(y1),3,0x96,0x21});
                        if(m.displaySharedByte(0)!=0)return 428;
                        for(unsigned y=0;y<64;++y)
                            for(unsigned x=0;x<64;++x) {
                                bool in=vert?(x==x0&&y>=a&&y<=b):
                                             (y==y0&&x>=a&&x<=b);
                                unsigned pos=vert?y:x;
                                unsigned n=rev?b-pos:pos-a;
                                bool hit=in&&(0x9621u&(0x8000u>>(n&15)));
                                unsigned expected=5;
                                if(hit)expected=mode<2?6:mode==3?4:7;
                                for(unsigned p=0;p<3;++p)
                                    if(bool(bus.readPhysicalVram(p*0x10000+
                                        y*80+x/8)&(0x80u>>(x&7)))!=
                                        bool(expected&(1u<<p)))return 429;
                            }
                    }
        call(0x21,7);call(0x25,0);
        // Stock patterned rectangle walks the perimeter, starting
        // down the left edge. Use an asymmetric pattern and XOR to
        // detect phase discontinuities or duplicate corners.
        for(bool reverse:{false,true}) {
            for(const auto& size:std::array<std::array<unsigned,2>,4>{{
                    {{13,9}},{{0,9}},{{13,0}},{{0,0}}}}) {
                const unsigned left=9,top=11;
                const unsigned right=left+size[0],bottom=top+size[1];
                std::array<std::array<bool,40>,40> hit{};
                unsigned n=0;
                auto pixel=[&](unsigned x,unsigned y) {
                    hit[y][x]=bool(0x9621u&(0x8000u>>(n++&15)));
                };
                for(unsigned y=top;y<=bottom;++y)pixel(left,y);
                if(right>left) {
                    for(unsigned x=left+1;x<=right;++x)pixel(x,bottom);
                    for(unsigned y=bottom;y>top;--y)pixel(right,y-1);
                    if(bottom>top)
                        for(unsigned x=right;x>left+1;--x)pixel(x-1,top);
                }
                for(unsigned pass=0;pass<2;++pass) {
                    graphicsCall(0x15,{7,4,0,BYTE(reverse?right:left),
                        0,BYTE(reverse?bottom:top),0,BYTE(reverse?left:right),
                        0,BYTE(reverse?top:bottom),4,0x96,0x21});
                    if(m.displaySharedByte(0)!=0)return 632;
                    for(unsigned y=0;y<40;++y)
                        for(unsigned x=0;x<40;++x)
                            for(unsigned p=0;p<3;++p)
                                if(bool(bus.readPhysicalVram(p*0x10000+
                                    y*80+x/8)&(0x80u>>(x&7)))!=
                                    (pass==0&&hit[y][x]))return 633;
                }
            }
        }
        call(0x25,0);
        // DEMO-2 CIRCLE ...,F emits 36h radial segments. Stock
        // EFD7 uses inclusive axis lengths and paints intermediate
        // Y steps before X advances (not ordinary Bresenham).
        call(0x21,7);
        graphicsCall(0x15,{5,0,0,0,0,0,0,79,0,79,2});
        for(const auto& end:std::array<std::array<int,2>,4>{{
                {{52,65}},{{14,65}},{{52,15}},{{14,15}}}}) {
            graphicsCall(0x15,{5,0,0,0,0,0,0,79,0,79,2});
            int x=32,y=40,ex=end[0],ey=end[1];
            int sx=ex<x?-1:1,sy=ey<y?-1:1;
            int nx=(ex<x?x-ex:ex-x)+1,ny=(ey<y?y-ey:ey-y)+1;
            int err=0;
            std::array<std::array<bool,80>,80> hit{};
            for(int col=0;col<nx;++col) {
                hit[y][x]=true;
                err+=ny;
                while(err>nx){err-=nx;y+=sy;hit[y][x]=true;}
                if(err==nx){err=0;y+=sy;}
                x+=sx;
            }
            graphicsCall(0x36,{0,0,0,32,0,40,0,BYTE(ex),
                               0,BYTE(ey),0});
            if(m.displaySharedByte(0)!=0)return 230;
            for(unsigned yy=0;yy<80;++yy)
                for(unsigned xx=0;xx<80;++xx)
                    for(unsigned p:{0u,2u})
                        if(bool(bus.readPhysicalVram(p*0x10000+
                            yy*80+xx/8)&(0x80u>>(xx&7)))==hit[yy][xx])
                            return 231;
        }
        // Black radial fan across a colored field: no holes.
        graphicsCall(0x15,{5,0,0,0,0,0,0,79,0,79,2});
        for(unsigned x=12;x<=52;++x) {
            graphicsCall(0x36,{0,0,0,32,0,40,0,BYTE(x),0,20,0});
            graphicsCall(0x36,{0,0,0,32,0,40,0,BYTE(x),0,60,0});
        }
        for(unsigned y=20;y<=60;++y) {
            graphicsCall(0x36,{0,0,0,32,0,40,0,12,0,BYTE(y),0});
            graphicsCall(0x36,{0,0,0,32,0,40,0,52,0,BYTE(y),0});
        }
        for(unsigned yy=23;yy<=57;++yy)
            for(unsigned xx=29;xx<=35;++xx)
                if(bus.readPhysicalVram(yy*80+xx/8)&(0x80u>>(xx&7)))
                    return 232;
        call(0x25,0);
        // Incremental line engine: reference Bresenham with the
        // original tie rules, all octants, byte crossings, modes,
        // active planes, styles, zero-length lines and reverse order.
        const int endpoints[][2]={{59,32},{59,75},{32,75},{5,75},
            {5,48},{5,21},{32,21},{59,21},{32,48},{59,48},{32,76},
            {5,35},{48,75}};
        for(BYTE mode:{BYTE{0},BYTE{1},BYTE{2},BYTE{3},BYTE{4}}) {
            for(bool styled:{false,true}) {
                for(const auto& end:endpoints) {
                    call(0x21,7);
                    graphicsCall(0x15,{5,0,0,0,0,20,0,63,0,77,2});
                    call(0x21,3);
                    std::array<std::array<bool,80>,80> hit{};
                    int x=32,y=48,ex=end[0],ey=end[1];
                    int dx=x<ex?ex-x:x-ex,dy=y<ey?ey-y:y-ey;
                    int sx=x<ex?1:-1,sy=y<ey?1:-1,err=dx-dy;
                    unsigned n=0;
                    for(;;) {
                        if(!styled||(0xcffcu&(0x8000u>>(n&15))))
                            hit[y][x]=true;
                        if(x==ex&&y==ey)break;
                        int e2=2*err;
                        if(e2>=-dy){err-=dy;x+=sx;}
                        if(e2<=dx){err+=dx;y+=sy;}
                        ++n;
                    }
                    graphicsCall(0x15,{2,mode,0,32,0,48,0,BYTE(ex),
                        0,BYTE(ey),BYTE(styled?3:0),0xcf,0xfc});
                    if(m.displaySharedByte(0)!=0)return 227;
                    for(unsigned yy=20;yy<78;++yy)
                        for(unsigned xx=0;xx<64;++xx) {
                            unsigned expected=5;
                            if(hit[yy][xx]) {
                                if(mode==0)expected=6;
                                else if(mode==1)expected=4; // erase color 0, plane 2 retained
                                else if(mode==3)expected=4;
                                else expected=7;
                            }
                            for(unsigned p=0;p<3;++p)
                                if(bool(bus.readPhysicalVram(p*0x10000+
                                      yy*80+xx/8)&(0x80u>>(xx&7)))!=
                                      bool(expected&(1u<<p)))return 228;
                        }
                }
            }
        }
        call(0x21,7);
        call(0x25,0);
        // Diagonal CONNECT XOR joints, including a repeated point.
        graphicsCall(0x16,{1,4,4,0,8,0,8,0,16,0,16,
                            0,16,0,16,0,24,0,8});
        for(unsigned yy=7;yy<=17;++yy)
            for(unsigned xx=7;xx<=25;++xx) {
                bool expected=(xx>=8&&xx<=16&&yy==xx)||
                              (xx>=16&&xx<=24&&yy==32-xx);
                if(bool(bus.readPhysicalVram(yy*80+xx/8)&
                        (0x80u>>(xx&7)))!=expected)return 229;
            }
        call(0x25,0);
        // 6309 Q bulk stores: all interior lengths modulo four,
        // partial edges, nonselected planes, last byte of aperture.
        // Same checks run with the 6809 firmware.
        for(unsigned n=1;n<=12;++n) {
            call(0x21,7);
            graphicsCall(0x15,{5,0,0,0,0,70,0,119,0,70,2});
            call(0x21,3);
            const unsigned right=8*n+5;
            graphicsCall(0x15,{2,0,0,3,0,70,0,BYTE(right),0,70,2});
            for(unsigned x=0;x<120;++x) {
                unsigned expected=x>=3&&x<=right?6:5;
                for(unsigned p=0;p<3;++p)
                    if(bool(bus.readPhysicalVram(p*0x10000+
                        70*80+x/8)&(0x80u>>(x&7)))!=
                        bool(expected&(1u<<p)))return 239;
            }
        }
        call(0x21,7);
        call(0x25,0);
        // Fast solid axis/rectangle paths: compare every affected
        // pixel and surrounding bits, all modes and active planes.
        for(BYTE mode:{BYTE{0},BYTE{1},BYTE{2},BYTE{3},BYTE{4}}) {
            for(BYTE shape:{BYTE{0},BYTE{1},BYTE{2}}) {
                for(bool vertical:{false,true}) {
                    call(0x21,7);
                    call(0x25,5);
                    call(0x21,3);
                    const unsigned x0=5,y0=10;
                    const unsigned x1=vertical?5:29;
                    const unsigned y1=(shape||vertical)?15:10;
                    // reversed endpoints exercise normalization.
                    graphicsCall(0x15,{2,mode,0,BYTE(x1),0,BYTE(y1),
                                       0,BYTE(x0),0,BYTE(y0),shape});
                    if(m.displaySharedByte(0)!=0)return 224;
                    for(unsigned y=9;y<=16;++y)
                        for(unsigned x=0;x<40;++x) {
                            bool covered=x>=x0&&x<=x1&&y>=y0&&y<=y1;
                            if(shape==1)covered=covered&&
                                (x==x0||x==x1||y==y0||y==y1);
                            unsigned expected=5;
                            if(covered) {
                                switch(mode) {
                                case 0:expected=6;break;
                                case 1:expected=5;break; // erase color 5
                                case 2:expected=7;break;
                                case 3:expected=4;break;
                                case 4:expected=7;break;
                                }
                            }
                            for(unsigned p=0;p<3;++p)
                                if(bool(bus.readPhysicalVram(p*0x10000+
                                      y*80+x/8)&(0x80u>>(x&7)))!=
                                      bool(expected&(1u<<p)))return 225;
                        }
                }
            }
        }
        call(0x21,7);
        call(0x25,0);
        // CONNECT reverse horizontal/vertical XOR: shared point once.
        graphicsCall(0x16,{1,4,3,0,29,0,10,0,5,0,10,0,5,0,15});
        for(unsigned y=9;y<=16;++y)
            for(unsigned x=0;x<40;++x) {
                bool expected=(y==10&&x>=5&&x<=29)||
                              (x==5&&y>=10&&y<=15);
                if(bool(bus.readPhysicalVram(y*80+x/8)&
                        (0x80u>>(x&7)))!=expected)return 226;
            }
        call(0x25,0);
        // 18h solid fill inside an outline with two boundary colors.
        graphicsCall(0x15,{7,0,0,8,0,8,0,15,0,15,1});
        graphicsCall(0x15,{4,0,0,8,0,8,0,15,0,8,0});
        graphicsCall(0x18,{0,10,0,10,2,2,7,4});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(0x10000+10*80+1)!=0xff ||
           bus.readPhysicalVram(10*80+1)!=0x81 ||
           bus.readPhysicalVram(0x20000+8*80+1)!=0xff ||
           bus.readPhysicalVram(0x10000+7*80+1)!=0)return 123;
        // Starting on a boundary is a no-op.
        graphicsCall(0x18,{0,8,0,8,1,1,4});
        if(bus.readPhysicalVram(8*80+1)!=0)return 124;
        call(0x25,0);
        // PAINT byte fast path: unaligned edges, multiple complete bytes,
        // and a pre-existing differently colored internal pixel.
        graphicsCall(0x15,{7,0,0,5,0,30,0,35,0,35,1});
        graphicsCall(0x17,{1,0,19,0,32,4,0});
        graphicsCall(0x18,{0,10,0,32,2,1,7});
        for(unsigned y=31;y<35;++y) {
            for(unsigned x=0;x<40;++x) {
                const unsigned addr=y*80+x/8, bit=0x80u>>(x&7);
                unsigned color=0;
                for(unsigned plane=0;plane<3;++plane)
                    if(bus.readPhysicalVram(plane*0x10000 + addr)&bit)
                        color|=1u<<plane;
                const unsigned expected=(x==5||x==35)?7:
                    (x>5&&x<35)?2:0;
                if(color!=expected)return 125;
            }
        }
        // Full span written with active planes 0/1 only: preserve
        // plane 2 throughout, including its nonzero bytes.
        call(0x25,0);
        graphicsCall(0x15,{7,0,0,5,0,40,0,35,0,45,1});
        graphicsCall(0x17,{1,0,16,0,42,4,0});
        call(0x21,3);
        graphicsCall(0x18,{0,10,0,42,1,1,3});
        if(bus.readPhysicalVram(42*80+2)!=0xff ||
           bus.readPhysicalVram(0x10000+42*80+2)!=0 ||
           bus.readPhysicalVram(0x20000+42*80+2)!=0x80)return 126;
        call(0x21,7);
        call(0x25,0);
        // Mixed-color boundaries and a black fill on a colored
        // background (do not treat all nonzero colors as boundary).
        call(0x25,5);
        graphicsCall(0x15,{7,0,0,7,0,30,0,34,0,37,1});
        graphicsCall(0x15,{2,0,0,7,0,30,0,34,0,30,0});
        graphicsCall(0x18,{0,12,0,33,0,2,7,2});
        if(m.displaySharedByte(0)!=0)return 233;
        for(unsigned yy=29;yy<=38;++yy)
            for(unsigned xx=5;xx<=36;++xx) {
                unsigned expected=5;
                if(xx>=7&&xx<=34&&yy>=30&&yy<=37) {
                    if(yy==30)expected=2;
                    else if(yy==37||xx==7||xx==34)expected=7;
                    else expected=0;
                }
                for(unsigned p=0;p<3;++p)
                    if(bool(bus.readPhysicalVram(p*0x10000+
                        yy*80+xx/8)&(0x80u>>(xx&7)))!=
                        bool(expected&(1u<<p)))return 234;
            }
        call(0x25,0);
        // Stock tile ABI: fixed eight boundary slots, height at
        // +17, three MSB-first plane bytes per row at +18.
        // Nonzero absolute phase, unaligned edges, multiple rows
        // and background-colored pixels. Repeat must be a no-op.
        graphicsCall(0x15,{7,0,0,12,0,4,0,47,0,19,1});
        const BYTE tile[3][3]={{0xaa,0x44,0x11},
                               {0x55,0x88,0x22},
                               {0x81,0x24,0x18}};
        auto tilePaint=[&] {
            graphicsCall(0x18,{0,18,0,7,0xff,1,7,0,0,0,0,0,0,0,
                              3,0xaa,0x44,0x11,0x55,0x88,0x22,
                              0x81,0x24,0x18});
        };
        auto checkTile=[&] {
            for(unsigned y=3;y<=20;++y)
                for(unsigned x=8;x<=49;++x) {
                    const unsigned addr=y*80+x/8, bit=0x80u>>(x&7);
                    const bool edge=x>=12&&x<=47&&y>=4&&y<=19&&
                        (x==12||x==47||y==4||y==19);
                    const bool inside=x>12&&x<47&&y>4&&y<19;
                    for(unsigned p=0;p<3;++p) {
                        bool expected=edge||(inside&&(tile[y%3][p]&bit));
                        if(bool(bus.readPhysicalVram(p*0x10000+addr)&bit)
                            !=expected)return false;
                    }
                }
            return true;
        };
        tilePaint();
        if(m.displaySharedByte(0)!=0||!checkTile())return 214;
        tilePaint();
        if(m.displaySharedByte(0)!=0||!checkTile())return 215;
        // Tile height is rejected before changing VRAM.
        for(BYTE h:{BYTE{0},BYTE{37}}) {
            graphicsCall(0x18,{0,18,0,7,0xff,1,7,0,0,0,0,0,0,0,h});
            if(m.displaySharedByte(0)==0||!checkTile())return 216;
        }
        call(0x25,0);
        // Tile with one active plane: inactive plane data survives.
        graphicsCall(0x15,{7,0,0,8,0,40,0,31,0,44,1});
        graphicsCall(0x17,{1,0,16,0,42,4,0});
        call(0x21,1);
        graphicsCall(0x18,{0,10,0,42,0xff,1,1,0,0,0,0,0,0,0,
                          1,0xaa,0xff,0xff});
        if(m.displaySharedByte(0)!=0||
           bus.readPhysicalVram(42*80+2)!=0xaa||
           bus.readPhysicalVram(0x10000+42*80+2)!=0||
           bus.readPhysicalVram(0x20000+42*80+2)!=0x80)return 217;
        call(0x21,7);
        call(0x25,0);
        // PAINT at the lower/right screen boundary, on a nonzero
        // active page, with a maximum-height tile. Use 200/400-line
        // modes and verify the adjacent physical page is untouched.
        for(bool high:{false,true}) {
            call(0x22,high?0x47:0x07);
            call(0x21,0x17);call(0x25,0);
            const unsigned bottom=high?399:199;
            const unsigned top=bottom-5;
            auto hi=[](unsigned n){return BYTE(n>>8);};
            auto lo=[](unsigned n){return BYTE(n);};
            graphicsCall(0x15,{7,0,2,0x70,hi(top),lo(top),
                               2,0x7f,hi(bottom),lo(bottom),1});
            // The 36 rows are deliberately asymmetric; none equals
            // the white boundary. Absolute Y phase exceeds 255 in
            // the 400-line case.
            const BYTE maxTile[36][3]={
                {0x80,0x01,0x24},
                {0x40,0x02,0x24},
                {0x20,0x04,0x24},
                {0x10,0x08,0x24},
                {0x08,0x10,0x24},
                {0x04,0x20,0x24},
                {0x02,0x40,0x24},
                {0x01,0x80,0x24},
                {0x80,0x01,0x24},
                {0x40,0x02,0x24},
                {0x20,0x04,0x24},
                {0x10,0x08,0x24},
                {0x08,0x10,0x24},
                {0x04,0x20,0x24},
                {0x02,0x40,0x24},
                {0x01,0x80,0x24},
                {0x80,0x01,0x24},
                {0x40,0x02,0x24},
                {0x20,0x04,0x24},
                {0x10,0x08,0x24},
                {0x08,0x10,0x24},
                {0x04,0x20,0x24},
                {0x02,0x40,0x24},
                {0x01,0x80,0x24},
                {0x80,0x01,0x24},
                {0x40,0x02,0x24},
                {0x20,0x04,0x24},
                {0x10,0x08,0x24},
                {0x08,0x10,0x24},
                {0x04,0x20,0x24},
                {0x02,0x40,0x24},
                {0x01,0x80,0x24},
                {0x80,0x01,0x24},
                {0x40,0x02,0x24},
                {0x20,0x04,0x24},
                {0x10,0x08,0x24}
            };
            graphicsCall(0x18,{2,0x75,hi(top+2),lo(top+2),0xff,1,
                7,0,0,0,0,0,0,0,36,
                0x80,0x01,0x24,
                0x40,0x02,0x24,
                0x20,0x04,0x24,
                0x10,0x08,0x24,
                0x08,0x10,0x24,
                0x04,0x20,0x24,
                0x02,0x40,0x24,
                0x01,0x80,0x24,
                0x80,0x01,0x24,
                0x40,0x02,0x24,
                0x20,0x04,0x24,
                0x10,0x08,0x24,
                0x08,0x10,0x24,
                0x04,0x20,0x24,
                0x02,0x40,0x24,
                0x01,0x80,0x24,
                0x80,0x01,0x24,
                0x40,0x02,0x24,
                0x20,0x04,0x24,
                0x10,0x08,0x24,
                0x08,0x10,0x24,
                0x04,0x20,0x24,
                0x02,0x40,0x24,
                0x01,0x80,0x24,
                0x80,0x01,0x24,
                0x40,0x02,0x24,
                0x20,0x04,0x24,
                0x10,0x08,0x24,
                0x08,0x10,0x24,
                0x04,0x20,0x24,
                0x02,0x40,0x24,
                0x01,0x80,0x24,
                0x80,0x01,0x24,
                0x40,0x02,0x24,
                0x20,0x04,0x24,
                0x10,0x08,0x24});
            if(m.displaySharedByte(0)!=0)return 634;
            for(unsigned y=top-1;y<=bottom;++y)
                for(unsigned x=623;x<=639;++x) {
                    const bool edge=x>=624&&
                        (x==624||x==639||y==top||y==bottom)&&y>=top;
                    const bool inside=x>624&&x<639&&y>top&&y<bottom;
                    for(unsigned p=0;p<3;++p) {
                        const unsigned addr=p*0x10000+0x8000+y*80+x/8;
                        const unsigned bit=0x80u>>(x&7);
                        const bool expected=edge||(inside&&(maxTile[y%36][p]&bit));
                        if(bool(bus.readPhysicalVram(addr)&bit)!=expected) {
                            std::cerr<<"18h max tile: mode="<<high
                                     <<" x="<<x<<" y="<<y<<" plane="<<p<<'\n';
                            return 635;
                        }
                        if(bus.readPhysicalVram(p*0x10000+y*80+x/8)&bit)
                            return 636;
                    }
                }
            call(0x25,0);
            // Solid paint with no explicit boundary colors: existing
            // fill-color pixels form the boundary (stock solid path).
            graphicsCall(0x15,{2,0,2,0x70,hi(top),lo(top),
                               2,0x7f,hi(bottom),lo(bottom),1});
            graphicsCall(0x18,{2,0x75,hi(top+2),lo(top+2),2,0});
            if(m.displaySharedByte(0)!=0)return 637;
            for(unsigned y=top;y<=bottom;++y)
                for(unsigned x=624;x<=639;++x) {
                    const unsigned addr=0x8000+y*80+x/8;
                    const unsigned bit=0x80u>>(x&7);
                    if((bus.readPhysicalVram(addr)&bit)||
                       !(bus.readPhysicalVram(0x10000+addr)&bit)||
                       (bus.readPhysicalVram(0x20000+addr)&bit))return 638;
                }
            call(0x25,0);
        }
        call(0x21,7);call(0x22,0x47);call(0x25,0);
        // RAM-5 / SUBOPT-3: a comb between two open rows. The first
        // row creates 240 isolated crossings, exceeding the old 232
        // seed limit. The hierarchy must retain every crossing.
        // Keep the generated kernel intact while reusing the
        // foreground workspace; guard both ends of the seed stack.
        graphicsCall(0x15,{3,4,0,8,0,90,0,31,0,90,3,0x88,0x88});
        if(m.displaySharedByte(0)!=0)return 456;
        std::array<BYTE,37> savedKernel{};
        for(unsigned i=0;i<savedKernel.size();++i)
            savedKernel[i]=bus.readMemory(0x9020+i);
        for(unsigned i=0x92c3;i<0x92c3+800;++i)bus.writeMemory(i,0xa5);
        // All three planes have the same boundary bits. Outside
        // the 480-pixel comb is closed on every side.
        bus.writeMemory(0xafe1,7);
        for(unsigned y=100;y<=104;++y)
            for(unsigned x=0;x<80;++x) {
                BYTE v=0xff;
                if(x<60 && (y==101||y==103))v=0;
                if(x<60 && y==102)v=0x55;
                bus.writeMemory(y*80+x,v);
            }
        const auto combStart=deterministicInstructions;
        const auto combCycles=deterministicMainCycles;
        graphicsCall(0x18,{0,0,0,101,2,1,7});
        std::cout<<"PAINT benchmark comb-480: "<<
            deterministicInstructions-combStart<<" sub instructions, "<<
            (deterministicMainCycles-combCycles)/2000.0<<" emulated ms\n";
        if(m.displaySharedByte(0)!=0) {
            std::cerr<<"RAM-5 comb PAINT failed, status="
                     <<unsigned(m.displaySharedByte(0))<<'\n';
            return 457;
        }
        for(unsigned y=100;y<=104;++y)
            for(unsigned x=0;x<80;++x)
                for(unsigned p=0;p<3;++p) {
                    BYTE boundary=0xff;
                    if(x<60 && (y==101||y==103))boundary=0;
                    if(x<60 && y==102)boundary=0x55;
                    BYTE expected=p==1?0xff:boundary;
                    if(bus.readPhysicalVram(p*0x10000+y*80+x)!=expected)
                        return 458;
                }
        // All nine bitmaps and nonempty-byte counters must be
        // empty, and the tail of the shared buffer untouched.
        for(unsigned a=0x92c3;a<0x92c3+747;++a)
            if(bus.readMemory(a)!=0)return 459;
        for(unsigned a=0x92c3+771;a<0x92c3+800;++a)
            if(bus.readMemory(a)!=0xa5)return 459;
        for(unsigned i=0;i<savedKernel.size();++i)
            if(bus.readMemory(0x9020+i)!=savedKernel[i])return 461;
        for(unsigned i=0x9045;i<0x9048;++i)
            if(bus.readMemory(i)!=0)return 462;
        for(unsigned i=0;i<16;++i)
            if(bus.readMemory(0x9e80+i)!=(i&1?0x5a:0xa5))return 463;
        // The same workspace is now overwritten by another
        // foreground command. No stale PAINT/GET state survives.
        graphicsCall(0x1b,{0,0,0,101,0,7,0,101,1,2});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=1 ||
           m.displaySharedByte(4)!=0xff)return 464;
        call(0x25,0);
        // SUBOPT-3: independent four-connected pixel oracle.  The
        // input is a full screen so edge behavior, disconnected open
        // regions and inactive plane data are checked, not only samples.
        // Tile colors 1 and 2 are both nonzero and below the boundary
        // color, so each reached original open span must change.
        auto paintCase=[&](const char* label,unsigned height,
                           const std::vector<BYTE>& input,
                           unsigned sx,unsigned sy,bool tiled,BYTE planes,
                           bool tileBoundary=false) {
            call(0x22,height==400?0x47:0x07);
            call(0x21,planes);
            std::vector<BYTE> expected=input;
            std::vector<unsigned> queue;
            const BYTE boundary=planes;
            const BYTE fill=2;
            auto open=[&](unsigned i){
                const auto c=input[i]&planes;
                return c!=boundary&&(tiled||c!=fill);
            };
            if(open(sy*640+sx)) {
                std::vector<BYTE> seen(input.size());
                auto visit=[&](unsigned i){
                    if(!seen[i]&&open(i)){
                        seen[i]=1;queue.push_back(i);
                    }
                };
                visit(sy*640+sx);
                for(unsigned q=0;q<queue.size();++q) {
                    const auto i=queue[q], x=i%640, y=i/640;
                    const BYTE color=tiled?((x&1)?2:(tileBoundary?7:1)):fill;
                    expected[i]=(input[i]&~planes)|(color&planes);
                    if(x)visit(i-1);
                    if(x<639)visit(i+1);
                    if(y)visit(i-640);
                    if(y+1<height)visit(i+640);
                }
            }
            for(unsigned p=0;p<3;++p) {
                bus.writeMemory(0xafe1,0x38|(1u<<p));
                for(unsigned y=0;y<height;++y)
                    for(unsigned bx=0;bx<80;++bx) {
                        BYTE v=0;
                        for(unsigned b=0;b<8;++b)
                            if(input[y*640+bx*8+b]&(1u<<p))v|=0x80u>>b;
                        bus.writeMemory(y*80+bx,v);
                    }
            }
            // The working area and released tail must be disjoint.
            for(unsigned a=0x92c3;a<0x92c3+800;++a)bus.writeMemory(a,0xa5);
            auto hi=[](unsigned v){return BYTE(v>>8);};
            auto lo=[](unsigned v){return BYTE(v);};
            const auto start=deterministicInstructions;
            const auto cycles=deterministicMainCycles;
            const BYTE tileP1=tileBoundary?0xff:0x55;
            const BYTE tileP2=tileBoundary?0xaa:0;
            if(tiled)
                graphicsCall(0x18,{hi(sx),lo(sx),hi(sy),lo(sy),
                    0xff,1,boundary,0,0,0,0,0,0,0,1,0xaa,tileP1,tileP2},
                    5000000);
            else
                graphicsCall(0x18,{hi(sx),lo(sx),hi(sy),lo(sy),
                    fill,1,boundary},5000000);
            std::cout<<"PAINT benchmark "<<label<<": "<<
                deterministicInstructions-start<<" sub instructions, "<<
                (deterministicMainCycles-cycles)/2000.0<<" emulated ms, status="<<
                unsigned(m.displaySharedByte(0))<<"\n";
            if(m.displaySharedByte(0)!=0)
                throw std::runtime_error(std::string("PAINT case failed: ")+label);
            auto check=[&]{
                for(unsigned p=0;p<3;++p)
                    for(unsigned y=0;y<height;++y)
                        for(unsigned bx=0;bx<80;++bx) {
                            BYTE v=0;
                            for(unsigned b=0;b<8;++b)
                                if(expected[y*640+bx*8+b]&(1u<<p))v|=0x80u>>b;
                            if(bus.readPhysicalVram(p*0x10000+y*80+bx)!=v)
                                throw std::runtime_error(std::string("PAINT oracle mismatch: ")+
                                    label+" row="+std::to_string(y)+" byte="+
                                    std::to_string(bx)+" plane="+std::to_string(p));
                        }
            };
            check();
            for(unsigned a=0x92c3+771;a<0x92c3+800;++a)
                if(bus.readMemory(a)!=0xa5)
                    throw std::runtime_error("PAINT exceeds 771-byte workspace");
            for(unsigned a=0x92c3;a<0x92c3+747;++a)
                if(bus.readMemory(a)!=0)
                    throw std::runtime_error("PAINT interface bitmap not drained");
            if(tiled) {
                // Repeating on the already matching span must not
                // alter any pixel, even if that span remains open.
                graphicsCall(0x18,{hi(sx),lo(sx),hi(sy),lo(sy),
                    0xff,1,boundary,0,0,0,0,0,0,0,1,0xaa,tileP1,tileP2},
                    5000000);
                if(m.displaySharedByte(0)!=0)
                    throw std::runtime_error("PAINT tile repeat failed");
                check();
            }
            for(unsigned i=0;i<16;++i)
                if(bus.readMemory(0x9e80+i)!=(i&1?0x5a:0xa5))
                    throw std::runtime_error("PAINT stack guard overwritten");
        };
        for(unsigned height:{200u,400u}) {
            std::vector<BYTE> pixels(640*height,7);
            auto pixel=[&](unsigned x,unsigned y,BYTE c){pixels[y*640+x]=c;};
            // 319 separate runs crossing a higher-level cut; a second
            // open row connects the opposite ends of all the teeth.
            const unsigned y=height==400?254:126;
            for(unsigned x=1;x<639;++x) {
                pixel(x,y,0);pixel(x,y+2,0);
                if(x&1)pixel(x,y+1,0);
            }
            pixel(0,y+4,0); // independent open pixel outside component
            paintCase(height==400?"comb-638-400":"comb-638-200",
                      height,pixels,1,y,false,7);
            paintCase(height==400?"tile-comb-638-400":"tile-comb-638-200",
                      height,pixels,1,y,true,7);
            // An alternating, single-pixel connector crosses every
            // depth of the hierarchy; starts on the physical top edge.
            std::fill(pixels.begin(),pixels.end(),7);
            for(unsigned yy=0;yy<height;++yy) {
                if(!(yy&1))
                    for(unsigned x=0;x<48;++x)pixel(x,yy,0);
                else pixel((yy&2)?0:47,yy,0);
                pixel(60,yy,0); // disconnected one-pixel-wide channel
            }
            paintCase(height==400?"winding-400":"winding-200",
                      height,pixels,0,0,false,7);
        }
        // Deterministic irregular maze: branches, loops, pre-existing
        // fill-color barriers, and an inactive plane with mixed data.
        std::vector<BYTE> maze(640*200,7);
        std::uint32_t random=0x2468ace1;
        for(unsigned y=32;y<112;++y)
            for(unsigned x=20;x<116;++x) {
                random=random*1664525u+1013904223u;
                const unsigned r=random>>24;
                maze[y*640+x]=BYTE((r<178?0:r<196?2:3)|((r&1)?4:0));
            }
        maze[32*640+20]=4;
        paintCase("irregular-inactive-plane",200,maze,20,32,false,3);
        // A representative large solid rectangle for before/after
        // performance comparison, bounded away from the screen edge.
        std::vector<BYTE> rectangle(640*200,7);
        for(unsigned y=32;y<112;++y)
            for(unsigned x=16;x<272;++x)rectangle[y*640+x]=0;
        paintCase("solid-256x80",200,rectangle,16,32,false,7);
        paintCase("tile-256x80",200,rectangle,16,32,true,7);
        // Tiles may include an explicit boundary color. Those newly
        // blocked pixels must not prevent discovery of adjacent runs.
        paintCase("tile-boundary-color",200,rectangle,17,32,true,7,true);
        // Stock semantics: an entirely matching starting span is a
        // no-op even when an adjacent unpainted span is open.
        call(0x21,7);call(0x22,0x07);call(0x25,7);
        bus.writeMemory(0xafe1,0x39);bus.writeMemory(20*80+1,0xaa);
        bus.writeMemory(0xafe1,0x3a);bus.writeMemory(20*80+1,0x55);
        bus.writeMemory(0xafe1,0x3c);bus.writeMemory(20*80+1,0);
        bus.writeMemory(0xafe1,7);bus.writeMemory(21*80+1,0);
        graphicsCall(0x18,{0,9,0,20,0xff,1,7,0,0,0,0,0,0,0,1,0xaa,0x55,0});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(21*80+1)!=0 ||
           bus.readPhysicalVram(0x10000+21*80+1)!=0 ||
           bus.readPhysicalVram(0x20000+21*80+1)!=0)
            throw std::runtime_error("PAINT matching starting span propagated");
        call(0x21,7);call(0x22,0x47);call(0x25,0);
        // 1Dh/1Eh initial byte-aligned planar block subset.
        // 3 planes, two bytes per row, two rows: plane-major reply.
        call(0x21,7);
        graphicsCall(0x17,{3,0,8,0,50,1,0,0,16,0,51,2,0,0,15,0,50,4,0});
        graphicsCall(0x1d,{0,8,0,50,0,23,0,51});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=12 ||
           m.displaySharedByte(4)!=0x80 || m.displaySharedByte(5)!=0 ||
           m.displaySharedByte(11)!=0x80 ||
           m.displaySharedByte(12)!=0x01)return 127;
        graphicsCall(0x1e,{0,32,0,60,0,47,0,61,0,0,12,
                            0x80,0,0,0,0,0,0,0x80,1,0,0,0});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(60*80+4)!=0x80 ||
           bus.readPhysicalVram(0x10000+61*80+5)!=0x80 ||
           bus.readPhysicalVram(0x20000+60*80+4)!=1)return 128;
        // Unaligned GET: 15 pixels per row, zero padded.
        graphicsCall(0x1d,{0,9,0,50,0,23,0,51});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=12 ||
           m.displaySharedByte(4)!=0 || m.displaySharedByte(10)!=1 ||
           m.displaySharedByte(11)!=0 || m.displaySharedByte(12)!=2)return 129;
        // Cross-byte PUT, x=5..14: preserve surrounding pixels.
        call(0x21,1);
        bus.writeMemory(0xafe1,1);
        bus.writeMemory(80*65,0xf8);
        bus.writeMemory(80*65+1,0x01);
        graphicsCall(0x1e,{0,5,0,65,0,14,0,65,0,0,2,0xaa,0xff});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(80*65)!=0xfd ||
           bus.readPhysicalVram(80*65+1)!=0x57)return 132;
        graphicsCall(0x1d,{0,5,0,65,0,14,0,65});
        if(m.displaySharedByte(3)!=2 || m.displaySharedByte(4)!=0xaa ||
           m.displaySharedByte(5)!=0xc0)return 133;
        graphicsCall(0x1e,{0,5,0,65,0,14,0,65,0,4,2,0xaa,0xff});
        if(bus.readPhysicalVram(80*65)!=0xf8 ||
           bus.readPhysicalVram(80*65+1)!=0x01)return 134;
        // Rightmost pixel: padding must not touch next row.
        bus.writeMemory(0xafe1,1);
        bus.writeMemory(80*66+79,0xfe);
        bus.writeMemory(80*67,0xa5);
        graphicsCall(0x1e,{2,127,0,66,2,127,0,66,0,0,1,0xff});
        if(bus.readPhysicalVram(80*66+79)!=0xff ||
           bus.readPhysicalVram(80*67)!=0xa5)return 135;
        graphicsCall(0x1d,{2,127,0,66,2,127,0,66});
        if(m.displaySharedByte(3)!=1 || m.displaySharedByte(4)!=0x80)
            return 136;
        // Mode 1 uses saved erase color, not requested color.
        // Select B/R/G; erase color 2, overwrite with 7 before drawing.
        call(0x21,7);call(0x25,2);
        graphicsCall(0x15,{7,0,0,8,0,60,0,31,0,63,2});
        graphicsCall(0x15,{4,1,0,8,0,60,0,31,0,60,0});
        graphicsCall(0x15,{4,1,0,8,0,61,0,8,0,63,0});
        graphicsCall(0x15,{4,1,0,9,0,61,0,11,0,63,0});
        graphicsCall(0x17,{1,0,12,0,63,4,1});
        graphicsCall(0x1c,{0,16,0,61,0,23,0,61,4,1,1,0xa5});
        if(m.displaySharedByte(0)!=0)return 602;
        const unsigned addr=60*80+1;
        if(bus.readPhysicalVram(addr)!=0 ||
           bus.readPhysicalVram(0x10000+addr)!=0xff ||
           bus.readPhysicalVram(0x20000+addr)!=0 ||
           bus.readPhysicalVram(61*80+2)!=0x5a ||
           bus.readPhysicalVram(0x10000+61*80+2)!=0xff ||
           bus.readPhysicalVram(0x20000+61*80+2)!=0x5a ||
           (bus.readPhysicalVram(63*80+1)&0x98)!=0 ||
           (bus.readPhysicalVram(0x20000+63*80+1)&0x98)!=0)
            return 603;
        graphicsCall(0x1e,{0,8,0,60,0,15,0,60,0,1,1,0xff});
        if(m.displaySharedByte(0)!=0x41)return 604;
        call(0x25,0);
        // 160 bytes of one plane: 124 + 36, with a 64h continuation.
        call(0x21,1);
        bus.writeMemory(0xafe1,1);
        bus.writeMemory(70*80,0xa5);
        bus.writeMemory(71*80+44,0x5a);
        graphicsCall(0x1d,{0,0,0,70,2,127,0,71});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(1)!=0x80 ||
           m.displaySharedByte(3)!=124 || m.displaySharedByte(4)!=0xa5)
            return 130;
        graphicsCall(0x64,{});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(1)!=0 ||
           m.displaySharedByte(3)!=36 || m.displaySharedByte(4)!=0x5a)
            return 131;
        call(0x21,7);
        call(0x25,0);
        // 1Bh selected-color bitmap: mixed colors, unaligned start,
        // inactive planes ignored, and zero padding at right edge.
        graphicsCall(0x17,{4,0,9,0,75,1,0,0,10,0,75,2,0,
                           0,11,0,75,4,0,0,12,0,75,3,0});
        graphicsCall(0x1b,{0,9,0,75,0,13,0,75,2,1,4});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=1 ||
           m.displaySharedByte(4)!=0xa0)return 137;
        graphicsCall(0x1b,{0,9,0,75,0,13,0,75,1,0});
        if(m.displaySharedByte(3)!=1 || m.displaySharedByte(4)!=8)
            return 138;
        // 1Ch transparent mask: replace selected pixels with color 2,
        // preserve other pixels and padding, then XOR with same mask.
        graphicsCall(0x1c,{0,9,0,75,0,13,0,75,2,0,1,0xa7});
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(75*80+1)!=0x08 ||
           bus.readPhysicalVram(0x10000+75*80+1)!=0x78 ||
           bus.readPhysicalVram(0x20000+75*80+1)!=0)return 139;
        graphicsCall(0x1c,{0,9,0,75,0,13,0,75,2,4,1,0xa7});
        if(bus.readPhysicalVram(0x10000+75*80+1)!=0x28)
            return 140;
        call(0x25,0);
        // 23h ORs selected text pixels into the graphics selection.
        graphicsCall(0x17,{2,0,9,0,76,1,0,0,11,0,76,4,0});
        graphicsCall(0x23,{0,9,0,76,0,13,0,76,2,1,4,0,0,0,0,0,0,0});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=1 ||
           m.displaySharedByte(4)!=0xa0)return 141;
        // Stock 23h reads the 8-row ANK font even at 400 lines,
        // duplicating each row vertically. Compatible raw rows
        // 01h/40h merge to 82h after reversing bit order.
        call(0x22,0x47);
        graphicsCall(0x09,{1,4,1,4,0,2,7,'A'});
        if(m.displaySharedByte(0)!=0)return 142;
        for(unsigned y=64;y<=65;++y) {
            graphicsCall(0x23,{0,8,0,BYTE(y),0,15,0,BYTE(y),
                                0,0,0,0,0,0,0,0,0,1,7});
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=1 ||
               m.displaySharedByte(4)!=0x82) {
                std::cerr<<"23h text raster: y="<<y
                         <<" result="<<unsigned(m.displaySharedByte(0))
                         <<" count="<<unsigned(m.displaySharedByte(3))
                         <<" data="<<unsigned(m.displaySharedByte(4))<<'\n';
                return 142;
            }
        }
        // Unaligned 8-bit capture across two physical bytes:
        // glyph 82h shifted left 1, following blank cell.
        graphicsCall(0x09,{2,4,2,4,0,2,7,' '});
        graphicsCall(0x23,{0,9,0,64,0,16,0,64,0,0,0,0,0,0,0,0,0,1,7});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=1 ||
           m.displaySharedByte(4)!=0x04)return 606;
        graphicsCall(0x23,{0,8,0,64,0,15,0,64,0,0,0,0,0,0,0,0,0,1,8});
        if(m.displaySharedByte(0)!=0x41)return 605;
        // In 200 lines the same glyph row is not doubled.
        call(0x22,7);
        graphicsCall(0x23,{0,8,0,32,0,15,0,32,0,0,0,0,0,0,0,0,0,1,7});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=1 ||
           m.displaySharedByte(4)!=0x82)return 607;
        call(0x22,0x47);
        // 40-column expansion of 82h is C00Ch.
        graphicsCall(0x01,{7,40,25,0,0,0,1});
        graphicsCall(0x09,{1,4,1,4,0,2,7,'A'});
        graphicsCall(0x23,{0,16,0,64,0,31,0,64,0,0,0,0,0,0,0,0,0,1,7});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=2 ||
           m.displaySharedByte(4)!=0xc0 || m.displaySharedByte(5)!=0x0c)return 608;
        // Two 80-byte rows cross the 124-byte reply boundary.
        // Last column of first row and column 44 of second are blank.
        graphicsCall(0x23,{0,0,0,64,2,127,0,65,0,0,0,0,0,0,0,0,0,1,7});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(1)!=0x80 ||
           m.displaySharedByte(3)!=124 || m.displaySharedByte(6)!=0xc0 ||
           m.displaySharedByte(7)!=0x0c || m.displaySharedByte(86)!=0xc0 ||
           m.displaySharedByte(87)!=0x0c)return 609;
        graphicsCall(0x64,{});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(1)!=0 ||
           m.displaySharedByte(3)!=36)return 610;
        // Stock F6E5..F703: 20-row cells contain 16 glyph
        // rasters plus four blank rasters in 400-line mode.
        graphicsCall(0x01,{7,80,20,0,0,0,1});
        graphicsCall(0x09,{1,4,2,4,0,4,7,'A',0x0f,' '});
        for(unsigned y:{80u,95u,96u,99u}) {
            graphicsCall(0x23,{0,8,0,BYTE(y),0,23,0,BYTE(y),
                                0,0,0,0,0,0,0,0,0,1,7});
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=2 ||
               m.displaySharedByte(4)!=(y<96?0x82:0) ||
               m.displaySharedByte(5)!=(y<96?0xff:0)) {
                std::cerr<<"23h 20-row padding/inverse: y="<<y
                         <<" data="<<unsigned(m.displaySharedByte(4))
                         <<","<<unsigned(m.displaySharedByte(5))<<'\n';
                return 611;
            }
        }
        // Independent graphics/text predicates must OR together.
        call(0x21,7);call(0x25,0);
        graphicsCall(0x17,{1,0,9,0,80,1,0});
        graphicsCall(0x23,{0,8,0,80,0,15,0,80,1,1,0,0,0,0,0,0,1,7});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=1 ||
           m.displaySharedByte(4)!=0xc2)return 612;
        // A subsequent 1Bh must not inherit the text predicate.
        graphicsCall(0x1b,{0,8,0,80,0,15,0,80,1,1});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=1 ||
           m.displaySharedByte(4)!=0x40)return 613;
        call(0x25,0);
        // Last legal scanline in both modes, and first illegal one.
        for(unsigned height:{200u,400u}) {
            call(0x22,height==200?7:0x47);
            const unsigned y=height-1;
            graphicsCall(0x1e,{2,127,BYTE(y>>8),BYTE(y),2,127,
                                BYTE(y>>8),BYTE(y),0,0,3,0x80,0x80,0x80});
            if(m.displaySharedByte(0)!=0)return 614;
            graphicsCall(0x1d,{2,127,BYTE(y>>8),BYTE(y),2,127,
                                BYTE(y>>8),BYTE(y)});
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=3 ||
               m.displaySharedByte(4)!=0x80 || m.displaySharedByte(5)!=0x80 ||
               m.displaySharedByte(6)!=0x80)return 615;
            graphicsCall(0x1d,{2,127,BYTE(height>>8),BYTE(height),2,127,
                                BYTE(height>>8),BYTE(height)});
            if(m.displaySharedByte(0)!=0x41)return 616;
            graphicsCall(0x64,{});
            if(m.displaySharedByte(0)!=0x46)return 617;
        }
        call(0x22,0x47);call(0x25,0);
        graphicsCall(0x01,{7,80,25,0,0,0,1});
        // Explicit multi-chunk PUT: initial block 114 bytes, then
        // continuation 46 bytes. One active plane, two 80-byte rows.
        call(0x21,1);
        wait();
        main->writeCpu(0xfd05,0x80);
        main->writeCpu(0xfc80,0);
        main->writeCpu(0xfc81,0x80);
        main->writeCpu(0xfc82,0x1e);
        const BYTE putHeader[]={0,0,0,80,2,127,0,81,0,0,114};
        for(unsigned i=0;i<sizeof(putHeader);++i)
            main->writeCpu(0xfc83 + i,putHeader[i]);
        for(unsigned i=0;i<114;++i)
            main->writeCpu(0xfc8e + i,static_cast<BYTE>(i+1));
        main->writeCpu(0xfd05,0);
        wait();
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(1)!=0x80)
            return 143;
        wait();
        main->writeCpu(0xfd05,0x80);
        main->writeCpu(0xfc80,0);
        main->writeCpu(0xfc81,0);
        main->writeCpu(0xfc82,0x64);
        main->writeCpu(0xfc83,46);
        for(unsigned i=0;i<46;++i)
            main->writeCpu(0xfc84 + i,static_cast<BYTE>(115+i));
        main->writeCpu(0xfd05,0);
        wait();
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(1)!=0)
            return 144;
        for(unsigned i=0;i<160;++i)
            if(bus.readPhysicalVram(80*80+i)!=static_cast<BYTE>(i+1))
                return 145;
        call(0x21,7);
        call(0x25,0);
        // F-BASIC GET@/PUT@ 130x21: no per-row padding on wire.
        // Compare GET stream to independent bit-by-bit reference,
        // then feed the stream back through 1Ch OR, with continuation.
        graphicsCall(0x15,{4,0,0,100,0,100,0,229,0,120,1});
        graphicsCall(0x15,{4,0,0,100,0,100,0,229,0,120,0});
        BYTE maskWire[342]={};
        unsigned maskSize=0;
        graphicsCall(0x1b,{0,100,0,100,0,229,0,120,1,4});
        for(unsigned chunk=0;chunk<3;++chunk) {
            if(m.displaySharedByte(0)!=0)return 146;
            unsigned n=m.displaySharedByte(3);
            if(n!=(chunk<2?124u:94u) ||
               m.displaySharedByte(1)!=(chunk<2?0x80:0))return 147;
            for(unsigned i=0;i<n;++i)maskWire[maskSize++]=m.displaySharedByte(4+i);
            if(chunk<2)graphicsCall(0x64,{});
        }
        if(maskSize!=342)return 148;
        for(unsigned k=0;k<2730;++k) {
            unsigned x=k%130,y=k/130;
            bool expected=x==0||x==129||y==0||y==20||
                (bus.readPhysicalVram(0x20000+(100+y)*80+(100+x)/8)
                    &(0x80u>>((100+x)&7)));
            if(bool(maskWire[k/8]&(0x80u>>(k&7)))!=expected)return 149;
        }
        if(maskWire[341]&0x3f)return 150;
        unsigned sent=0;
        for(unsigned chunk=0;chunk<3;++chunk) {
            unsigned n=chunk==0?114:chunk==1?124:104;
            wait();
            main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);
            main->writeCpu(0xfc81,chunk<2?0x80:0);
            main->writeCpu(0xfc82,chunk==0?0x1c:0x64);
            unsigned base=0xfc84;
            if(chunk==0) {
                const BYTE hdr[]={1,44,0,200,1,173,0,220,1,2,114};
                for(unsigned i=0;i<sizeof(hdr);++i)
                    main->writeCpu(0xfc83 + i,hdr[i]);
                base=0xfc8e;
            } else main->writeCpu(0xfc83,n);
            for(unsigned i=0;i<n;++i)
                main->writeCpu(base+i,maskWire[sent++]);
            main->writeCpu(0xfd05,0);
            wait();
            if(m.displaySharedByte(0)!=0 ||
               m.displaySharedByte(1)!=(chunk<2?0x80:0))return 151;
        }
        for(unsigned k=0;k<2730;++k) {
            unsigned x=k%130,y=k/130;
            bool actual=bus.readPhysicalVram((200+y)*80+(300+x)/8)
                        &(0x80u>>((300+x)&7));
            if(actual!=bool(maskWire[k/8]&(0x80u>>(k&7))))return 152;
        }
        call(0x25,0);
        // RAM-4 block stream: every destination bit alignment, small
        // rows (several per wire byte), full bytes, and DEMO 501x2.
        for(unsigned shift=0;shift<8;++shift)
            for(unsigned width:{1u,2u,3u,5u,7u,8u,9u,15u,16u,17u,501u})
                for(BYTE mode:{BYTE{0},BYTE{2},BYTE{3},BYTE{4},BYTE{5}}) {
                    const unsigned x0=8+shift,x1=x0+width-1;
                    const unsigned y0=30,rows=width==501?2:3;
                    const unsigned count=(width*rows+7)/8;
                    std::array<BYTE,126> wire{};
                    for(unsigned j=0;j<count;++j)
                        wire[j]=BYTE(0x96u+j*53u+shift);
                    call(0x21,7);
                    graphicsCall(0x15,{5,0,0,0,0,BYTE(y0),2,127,
                                        0,BYTE(y0+rows-1),2});
                    call(0x21,3);
                    unsigned sent=0;
                    while(sent<count) {
                        const bool first=sent==0;
                        const unsigned n=std::min(count-sent,first?114u:124u);
                        wait();
                        main->writeCpu(0xfd05,0x80);
                        main->writeCpu(0xfc80,0);
                        main->writeCpu(0xfc81,sent+n<count?0x80:0);
                        main->writeCpu(0xfc82,first?0x1c:0x64);
                        unsigned base=0xfc84;
                        if(first) {
                            const BYTE hdr[]={BYTE(x0>>8),BYTE(x0),0,BYTE(y0),
                                BYTE(x1>>8),BYTE(x1),0,BYTE(y0+rows-1),
                                2,mode,BYTE(n)};
                            for(unsigned j=0;j<sizeof(hdr);++j)
                                main->writeCpu(0xfc83+j,hdr[j]);
                            base=0xfc8e;
                        } else main->writeCpu(0xfc83,BYTE(n));
                        for(unsigned j=0;j<n;++j)
                            main->writeCpu(base+j,wire[sent+j]);
                        sent+=n;
                        main->writeCpu(0xfd05,0);wait();
                        if(m.displaySharedByte(0)!=0 ||
                           m.displaySharedByte(1)!=(sent<count?0x80:0))
                            return 450;
                    }
                    for(unsigned y=0;y<rows;++y)
                        for(unsigned x=0;x<640;++x) {
                            bool hit=false;
                            if(x>=x0&&x<=x1) {
                                const unsigned k=y*width+x-x0;
                                hit=bool(wire[k/8]&(0x80u>>(k&7)));
                                if(mode==5)hit=!hit;
                            }
                            unsigned expected=5;
                            if(hit)expected=mode==3?4:
                                (mode==2||mode==4)?7:6;
                            for(unsigned p=0;p<3;++p)
                                if(bool(bus.readPhysicalVram(p*0x10000+
                                    (y0+y)*80+x/8)&(0x80u>>(x&7)))!=
                                    bool(expected&(1u<<p))) {
                                    std::cerr<<"RAM-4 mask PUT width="<<width
                                        <<" shift="<<shift<<" mode="<<unsigned(mode)
                                        <<" x="<<x<<" y="<<y<<" plane="<<p<<'\n';
                                    return 451;
                                }
                        }
                    // GET color set 2/3 (inactive green ignored).
                    graphicsCall(0x1b,{BYTE(x0>>8),BYTE(x0),0,BYTE(y0),
                        BYTE(x1>>8),BYTE(x1),0,BYTE(y0+rows-1),2,2,3});
                    unsigned got=0;
                    while(true) {
                        if(m.displaySharedByte(0)!=0)return 452;
                        const unsigned n=m.displaySharedByte(3);
                        if(!n||got+n>count)return 453;
                        for(unsigned j=0;j<n;++j,++got) {
                            BYTE expected=0;
                            for(unsigned bit=0;bit<8;++bit) {
                                unsigned k=got*8+bit;
                                if(k>=width*rows)break;
                                unsigned y=y0+k/width,x=x0+k%width;
                                if(bus.readPhysicalVram(0x10000+y*80+x/8)&
                                    (0x80u>>(x&7)))expected|=BYTE(0x80u>>bit);
                            }
                            if(m.displaySharedByte(4+j)!=expected)return 454;
                        }
                        if(!(m.displaySharedByte(1)&0x80))break;
                        graphicsCall(0x64,{});
                    }
                    if(got!=count)return 455;
                }
        call(0x21,7);call(0x25,0);
        // 28h JIS READ FONT and 27h KANJI SYMBOL: compare raster
        // returned by firmware against the same glyph in graphics VRAM.
        // JIS 2346h is the full-width F used by existing Kanji tests.
        graphicsCall(0x28,{0xff,0x23,0x46});
        if(m.displaySharedByte(0)!=0)return 153;
        BYTE symbolRaster[32]={};
        for(unsigned i=0;i<32;++i) {
            symbolRaster[i]=m.displaySharedByte(3+i);
            // Independent known glyph bytes; not merely a comparison
            // of two potentially identically wrong rendering paths.
            if(symbolRaster[i]!=(i%2?0x80:0x3c))return 191;
        }
        // F-BASIC86 PRINT@ (sorted raw disk 22769h..227EEh):
        // READ FONT -> 16x16 mask PUT, color byte unchanged,
        // mode 0 for colors 0..7 and mode 5 for colors 8..15.
        // Seed mixed colors and test every pixel, including guards,
        // for an unaligned X coordinate and an inactive plane.
        for(unsigned color=0;color<16;++color) {
            call(0x21,7);
            bus.writeMemory(0xafe1,7);
            for(unsigned y=0;y<16;++y)
                for(unsigned j=0;j<3;++j)
                    bus.writeMemory((90+y)*80+10+j,0xff);
            // Preserve the middle plane (mask bit 1).
            call(0x21,5);
            graphicsCall(0x1c,{0,83,0,90,0,98,0,105,
                static_cast<BYTE>(color),static_cast<BYTE>(color>=8?5:0),32,
                symbolRaster[0],symbolRaster[1],symbolRaster[2],symbolRaster[3],
                symbolRaster[4],symbolRaster[5],symbolRaster[6],symbolRaster[7],
                symbolRaster[8],symbolRaster[9],symbolRaster[10],symbolRaster[11],
                symbolRaster[12],symbolRaster[13],symbolRaster[14],symbolRaster[15],
                symbolRaster[16],symbolRaster[17],symbolRaster[18],symbolRaster[19],
                symbolRaster[20],symbolRaster[21],symbolRaster[22],symbolRaster[23],
                symbolRaster[24],symbolRaster[25],symbolRaster[26],symbolRaster[27],
                symbolRaster[28],symbolRaster[29],symbolRaster[30],symbolRaster[31]});
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(1)!=0)return 313;
            for(unsigned y=0;y<16;++y)
                for(unsigned x=80;x<104;++x) {
                    bool selected=false;
                    if(x>=83 && x<=98) {
                        unsigned sx=x-83;
                        selected=(symbolRaster[y*2+sx/8]&(0x80u>>(sx&7)))!=0;
                        if(color>=8)selected=!selected;
                    }
                    for(unsigned p=0;p<3;++p) {
                        const bool expected=p==1 || !selected || (color&(1u<<p));
                        const bool actual=(bus.readPhysicalVram(p*0x10000+(90+y)*80+x/8)
                                           &(0x80u>>(x&7)))!=0;
                        if(actual!=expected) {
                            std::cerr<<"PRINT@ color "<<color<<" plane "<<p
                                     <<" x "<<x<<" row "<<y<<"\n";
                            return 314;
                        }
                    }
                }
        }
        call(0x21,7);call(0x25,0);
        // PRINT@ sends JIS 0000 between real characters. Prefill
        // the entire result area with garbage, as a previous READ FONT
        // would do. Every byte must be overwritten, with status OK.
        for(const auto code:{0x0000,0x2020,0x2120,0x7421,0x2321}) {
            wait();
            main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);
            main->writeCpu(0xfc81,0);
            main->writeCpu(0xfc82,0x28);
            for(unsigned i=3;i<36;++i)
                main->writeCpu(0xfc80+i,0xa5);
            main->writeCpu(0xfc83,0xff);
            main->writeCpu(0xfc84,static_cast<BYTE>(code>>8));
            main->writeCpu(0xfc85,static_cast<BYTE>(code));
            main->writeCpu(0xfd05,0);
            wait();
            if(m.displaySharedByte(0)!=0)return 193;
            for(unsigned i=3;i<35;++i)
                if(m.displaySharedByte(i)!=0)return 194;
            if(m.displaySharedByte(35)!=0xa5)return 195;
        }
        // DEMO 4390 calls 4980; lines 5010/5030 use KANJI
        // (token F7), not PRINT@. Exercise the console drawing
        // path as well as READ FONT, using its actual JIS pair.
        graphicsCall(0x28,{0xff,0x23,0x31});
        if(m.displaySharedByte(0)!=0)return 208;
        for(unsigned i=0;i<32;++i)
            if(m.displaySharedByte(3+i)!=(i%2?0x80:0x01))
                return 209;
        // Stock 34h calls E868 at E605: sentinel blanks must
        // also replace existing graphics pixels in both cells.
        // Simulate the 4390 LOCATE 74,2 and two KANJI outputs.
        call(0x02,0,7);
        go(74,2);
        bus.writeMemory(0xafe1,7);
        for(unsigned y=0;y<16;++y) {
            bus.writeMemory((32+y)*80+74,0xff);
            bus.writeMemory((32+y)*80+75,0xff);
        }
        call(0x34,0x23,0x21);
        for(unsigned y=0;y<16;++y)
            if(bus.readPhysicalVram((32+y)*80+74)!=0 ||
               bus.readPhysicalVram((32+y)*80+75)!=0)return 210;
        out(' ');out(' ');
        call(0x34,0x23,0x31);
        for(unsigned y=0;y<16;++y)
            if(bus.readPhysicalVram((32+y)*80+76)!=0x01 ||
               bus.readPhysicalVram((32+y)*80+77)!=0x80)return 211;
        call(0x02,0,7);
        call(0x25,0);
        // Graphics KANJI SYMBOL uses the same font source.
        graphicsCall(0x27,{1,0,0,1,1,0,80,0,90,2,0x23,0x21,0x23,0x31});
        if(m.displaySharedByte(0)!=0)return 212;
        for(unsigned y=0;y<16;++y) {
            const unsigned p=(90+y)*80+10;
            if(bus.readPhysicalVram(p)!=0 || bus.readPhysicalVram(p+1)!=0 ||
               bus.readPhysicalVram(p+2)!=0x01 ||
               bus.readPhysicalVram(p+3)!=0x80)return 213;
        }
        call(0x25,0);
        // Valid character immediately following the blank must still
        // read the ROM and produce its original raster.
        graphicsCall(0x28,{0xff,0x23,0x46});
        if(m.displaySharedByte(0)!=0)return 196;
        for(unsigned i=0;i<32;++i)
            if(m.displaySharedByte(3+i)!=symbolRaster[i])return 197;
        graphicsCall(0x27,{1,0,0,1,1,0,80,0,90,1,0x23,0x46});
        if(m.displaySharedByte(0)!=0)return 154;
        for(unsigned y=0;y<16;++y)
            for(unsigned b=0;b<2;++b)
                if(bus.readPhysicalVram((90+y)*80+10+b)!=symbolRaster[y*2+b])
                    return 155;
        // ANK ROM injection must preserve reset vectors and use the
        // configured font. Two raw rows 01/40 become MSB-left 82.
        for(BYTE mode:{BYTE{0},BYTE{8},BYTE{16}}) {
            // Sentinel immediately beyond the specified raster length.
            const unsigned len=mode==16?16:8;
            wait();
            main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);
            main->writeCpu(0xfc81,0);
            main->writeCpu(0xfc82,0x28);
            main->writeCpu(0xfc83,mode);
            main->writeCpu(0xfc84,0x41);
            main->writeCpu(0xfc85,0x99);
            main->writeCpu(0xfc83 + len,0x5a);
            main->writeCpu(0xfd05,0);
            wait();
            if(m.displaySharedByte(0)!=0)return 156;
            for(unsigned y=0;y<len;++y)
                if(m.displaySharedByte(3+y)!=0x82)return 157;
            if(m.displaySharedByte(3+len)!=0x5a)return 192;
        }
        graphicsCall(0x19,{2,0,0,1,1,0,112,0,90,2,0x41,0x41});
        if(m.displaySharedByte(0)!=0)return 158;
        for(unsigned y=0;y<8;++y)
            for(unsigned b=0;b<2;++b)
                if(bus.readPhysicalVram(0x10000+(90+y)*80+14+b)!=0x82)
                    return 159;
        // Raster acceleration: all X alignments, partial right/bottom
        // clipping, logical modes, inactive planes, scaled runs.
        call(0x21,7);call(0x25,0);
        for(BYTE mode:{BYTE{0},BYTE{1},BYTE{2},BYTE{3},BYTE{4}}) {
            for(unsigned shift=0;shift<8;++shift) {
                for(bool jis:{false,true}) {
                    for(unsigned scale:{1u,2u}) {
                        const unsigned x0=608+shift,y0=384;
                        const unsigned width=jis?16:8,height=jis?16:8;
                        const unsigned sy=scale==1?1:2;
                        call(0x21,7);
                        graphicsCall(0x15,{5,0,2,88,1,126,2,127,1,143,2});
                        call(0x21,3);
                        if(jis)graphicsCall(0x27,{2,mode,0,BYTE(scale),
                            BYTE(sy),BYTE(x0>>8),BYTE(x0),BYTE(y0>>8),
                            BYTE(y0),1,0x23,0x46});
                        else graphicsCall(0x19,{2,mode,0,BYTE(scale),
                            BYTE(sy),BYTE(x0>>8),BYTE(x0),BYTE(y0>>8),
                            BYTE(y0),1,0x41});
                        if(m.displaySharedByte(0)!=0)return 235;
                        for(unsigned yy=382;yy<400;++yy)
                            for(unsigned xx=600;xx<640;++xx) {
                                bool hit=false;
                                if(xx>=x0&&yy>=y0&&
                                   (xx-x0)/scale<width&&
                                   (yy-y0)/sy<height) {
                                    unsigned bit=(xx-x0)/scale;
                                    hit=jis?bool(0x3c80u&(0x8000u>>bit)):
                                            bool(0x82u&(0x80u>>bit));
                                }
                                unsigned expected=5;
                                if(hit)expected=mode==0?6:(mode==1||mode==3)?4:7;
                                for(unsigned p=0;p<3;++p)
                                    if(bool(bus.readPhysicalVram(p*0x10000+
                                      yy*80+xx/8)&(0x80u>>(xx&7)))!=
                                      bool(expected&(1u<<p)))return 236;
                            }
                    }
                }
            }
        }
        call(0x21,7);
        call(0x25,0);
        // Reverse load order: configured font survives later ROM load.
        // Exercise directly with a separate board, including stock
        // ROM without marker (must not be modified).
        {
            auto isolated=std::make_unique<DisplaySubsystem>();
            DisplaySubsystem::RomImage image{};
            image.fill(0x5a);
            isolated->loadAnkRom(ank);
            isolated->loadRom(image);
            if(isolated->readMemory(0xeff0+0x41*16)!=0x5a)return 160;
            const char marker[]="FM11ANK1";
            for(unsigned i=0;i<8;++i)image[0xefe8-0xb000+i]=marker[i];
            isolated->loadRom(image);
            if(isolated->readMemory(0xeff0+0x41*16)!=0x01 ||
               isolated->readMemory(0xfff0)!=0x5a)return 161;
        }
        call(0x25,0);
        // ANK SYMBOL scaling and all four quarter turns. 82h has
        // two distinct set columns (0 and 6); unequal replication
        // factors detect an accidental swap of the source axes.
        const int dx[4]={1,0,-1,0},dy[4]={0,-1,0,1};
        const int rx[4]={0,1,0,-1},ry[4]={1,0,-1,0};
        for(unsigned rot=0;rot<4;++rot) {
            call(0x25,0);
            graphicsCall(0x19,{1,0,static_cast<BYTE>(rot),2,3,
                               0,120,0,120,2,0x41,0x41});
            if(m.displaySharedByte(0)!=0)return 162;
            // Compare the whole bounding square, not just set bits.
            std::array<bool,80*80> expected{};
            for(int sy=0;sy<24;++sy)
                for(int sx=0;sx<32;++sx)
                    if((sx/2)%8==0 || (sx/2)%8==6) {
                        int x=120+dx[rot]*sx+rx[rot]*sy;
                        int y=120+dy[rot]*sx+ry[rot]*sy;
                        expected[(y-80)*80+x-80]=true;
                    }
            for(int y=80;y<160;++y)
                for(int x=80;x<160;++x) {
                    bool pixel=(bus.readPhysicalVram(y*80+x/8)
                                &(0x80u>>(x&7)))!=0;
                    if(pixel!=expected[(y-80)*80+x-80])return 163;
                }
        }
        call(0x25,0);
        // Flag bit7 requests 16 ANK scanlines, duplicated base rows.
        graphicsCall(0x19,{1,0,0x80,1,1,0,120,0,120,1,0x41});
        if(m.displaySharedByte(0)!=0)return 164;
        for(unsigned y=0;y<16;++y)
            if(bus.readPhysicalVram((120+y)*80+15)!=0x82)return 165;
        if(bus.readPhysicalVram(136*80+15)!=0)return 166;
        call(0x25,0);
        // Nonuniform rotated JIS glyph uses the shared path.
        graphicsCall(0x27,{4,0,1,2,1,0,160,0,160,1,0x23,0x46});
        if(m.displaySharedByte(0)!=0)return 167;
        for(int sy=0;sy<16;++sy)
            for(int sx=0;sx<32;++sx) {
                int x=160+sy,y=160-sx;
                bool pixel=bus.readPhysicalVram(0x20000+y*80+x/8)
                           &(0x80u>>(x&7));
                unsigned bit=sx/2;
                bool expected=symbolRaster[sy*2+bit/8]&(0x80u>>(bit&7));
                if(pixel!=expected)return 168;
            }
        call(0x25,0);
        // Stock E868 supplies a blank raster for an invalid JIS
        // word. PRINT@-style strings may contain zero between glyphs.
        // Keep the full-width gap and render subsequent characters.
        call(0x25,0);
        graphicsCall(0x27,{1,0,0,1,1,0,80,0,100,4,
                           0x23,0x46,0,0,0xa3,0x46,0x23,0x46});
        if(m.displaySharedByte(0)!=0)return 187;
        for(unsigned y=0;y<16;++y) {
            const unsigned p=(100+y)*80+10;
            if(bus.readPhysicalVram(p)!=0x3c ||
               bus.readPhysicalVram(p+1)!=0x80 ||
               bus.readPhysicalVram(p+2)!=0 ||
               bus.readPhysicalVram(p+3)!=0 ||
               bus.readPhysicalVram(p+4)!=0x3c ||
               bus.readPhysicalVram(p+5)!=0x80 ||
               bus.readPhysicalVram(p+6)!=0x3c ||
               bus.readPhysicalVram(p+7)!=0x80)return 188;
        }
        // Invalid codes at start must not abort a scaled
        // string. Flag bits other than orientation are ignored for JIS.
        call(0x25,0);
        graphicsCall(0x27,{1,0,0x40,2,1,0,80,0,100,2,
                           0,0,0x23,0x46});
        if(m.displaySharedByte(0)!=0)return 189;
        for(unsigned y=0;y<16;++y)
            for(unsigned x=0;x<64;++x) {
                const bool actual=bus.readPhysicalVram((100+y)*80+(80+x)/8)
                                  &(0x80u>>((80+x)&7));
                const unsigned bit=x>=32?(x-32)/2:16;
                const bool expected=bit<16 && (0x3c80u&(0x8000u>>bit));
                if(actual!=expected)return 190;
            }
        call(0x25,0);
        // 35h external glyph storage and 28h/27h consumption.
        // Independent data, first and last legal code, active page
        // restoration. Do not clear reserved VRAM between definition
        // and readback.
        auto defineExternal=[&](BYTE high,BYTE low,BYTE seed) {
            wait();
            main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);
            main->writeCpu(0xfc81,0);
            main->writeCpu(0xfc82,0x35);
            main->writeCpu(0xfc83,high);
            main->writeCpu(0xfc84,low);
            for(unsigned i=0;i<32;++i)
                main->writeCpu(0xfc85 + i,static_cast<BYTE>(seed+i));
            main->writeCpu(0xfd05,0);
            wait();
        };
        call(0x22,0x47);
        call(0x21,7);
        defineExternal(0x75,0x21,0x81);
        if(m.displaySharedByte(0)!=0 ||
           bus.graphicsAccessPage()!=0 ||
           bus.readPhysicalVram(0x28000)!=0x81)return 169;
        for(unsigned i=0;i<32;++i) {
            if(bus.readPhysicalVram(0x28000+i)!=static_cast<BYTE>(0x81+i)) {
                std::cerr<<"DEFINE FONT byte "<<i<<" mismatch\n";
                return 240;
            }
        }
        defineExternal(0x7e,0x7e,0x31);
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(0x28000+939*32)!=0x31)return 170;
        graphicsCall(0x28,{0xff,0x75,0x21});
        if(m.displaySharedByte(0)!=0)return 171;
        for(unsigned i=0;i<32;++i)
            if(m.displaySharedByte(3+i)!=static_cast<BYTE>(0x81+i)) {
                std::cerr<<"READ FONT byte "<<i<<" expected "
                         <<unsigned(0x81+i)<<" got "
                         <<unsigned(m.displaySharedByte(3+i))<<'\n';
                return 172;
            }
        graphicsCall(0x27,{1,0,0,1,1,0,80,0,90,1,0x75,0x21});
        if(m.displaySharedByte(0)!=0)return 173;
        for(unsigned y=0;y<16;++y)
            for(unsigned b=0;b<2;++b)
                if(bus.readPhysicalVram((90+y)*80+10+b)!=0x81+2*y+b)
                    return 174;
        call(0x22,7);
        defineExternal(0x7a,0x3e,0x21);
        defineExternal(0x7a,0x3f,0x42);
        if(m.displaySharedByte(0)!=0 ||
           bus.readPhysicalVram(0x28000+499*32)!=0x21 ||
           bus.readPhysicalVram(0x2c000)!=0x42 ||
           bus.graphicsAccessPage()!=0)return 175;
        graphicsCall(0x28,{0xff,0x7a,0x3f});
        for(unsigned i=0;i<32;++i)
            if(m.displaySharedByte(3+i)!=static_cast<BYTE>(0x42+i))
                return 176;
        defineExternal(0x74,0x21,0x77);
        if(m.displaySharedByte(0)!=0x41)return 177;
        call(0x22,0x47);
        call(0x25,0);
        // Stock AFE2 bit 6 selects guest scanout height, low bits mask
        // graphics before palette lookup. Host height stays independent.
        call(0x22,0x09);
        bus.writeMemory(0xafe3,8);
        bus.writeMemory(0xafe1,7);
        bus.writeMemory(80,0x80);
        auto lowFrame=DisplayBitmap::captureGuestFrame(bus,true);
        if(lowFrame.height!=400 || lowFrame.argb[2*640]!=0xffff0000u ||
           lowFrame.argb[3*640]!=0xffff0000u)return 110;
        call(0x22,0x0a);
        lowFrame=DisplayBitmap::captureGuestFrame(bus,true);
        if(lowFrame.argb[2*640]!=0xff00ff00u)return 111;
        call(0x22,0x47);
        bus.writeMemory(0xafe1,7);
        bus.writeMemory(80,0);
        bus.writeMemory(0xafe3,0);
        call(0x25,0);
        call(0x02,0,7);
        if(d.crtcRegister(1)!=40||d.crtcRegister(6)!=25)return 3;
        const auto shape=d.textCursor();
        if(shape.first!=0 || shape.last!=15 || shape.mode!=2) {
            std::cerr<<"Incorrect cursor shape: first="<<shape.first
                     <<" last="<<shape.last<<" mode="<<shape.mode<<"\n";
            return 14;
        }
        // 01h geometry: 40x20 and 80x25, cursor bounds and packed
        // text row stride must follow geometry, not hardcoded 80.
        graphicsCall(0x01,{0,40,20,0,0,0,0});
        if(d.crtcRegister(1)!=20 || d.crtcRegister(6)!=20)return 106;
        out(0x12);out(0);out(1);out('G');
        if(d.textByte(80)!='G')return 107;
        // 0Ah is a live logical cursor query, not a cached CRTC
        // offset. Stock DE58 writes +3/+4, +5, +7..+13 only.
        auto consoleParams=[&] {
            wait();
            main->writeCpu(0xfd05,0x80);
            for(unsigned i=0;i<15;++i)
                main->writeCpu(0xfc80+i,i<2?0:0xa5);
            main->writeCpu(0xfc82,0x0a);
            main->writeCpu(0xfd05,0);
            wait();
        };
        consoleParams();
        const BYTE params40[]={1,1,7,0xa5,40,20,0,20,0,0,3,0xa5};
        if(m.displaySharedByte(0)!=0)return 198;
        for(unsigned i=0;i<sizeof(params40);++i)
            if(m.displaySharedByte(3+i)!=params40[i])return 199;
        out(0x12);out(39);out(19);out('X');
        // Last cell wraps and scrolls, leaving a blank bottom row.
        out(0x12);out(0);out(19);out('Y');
        if(d.crtcRegister(6)!=20)return 108;
        graphicsCall(0x01,{0,80,25,0,0,0,0});
        if(d.crtcRegister(1)!=40 || d.crtcRegister(6)!=25 ||
           d.textCursor().offset!=0)return 109;
        // F-BASIC D69D compares the target with the 0Ah reply and
        // omits the position escape on equality. Reproduce this
        // optimization rather than unconditionally calling go().
        auto basicLocate=[&](BYTE x,BYTE y) {
            consoleParams();
            if(m.displaySharedByte(0)!=0)
                throw std::runtime_error("console parameters unavailable");
            if(m.displaySharedByte(3)!=x || m.displaySharedByte(4)!=y)
                go(x,y);
        };
        go(34,17);out('Z');
        consoleParams();
        if(m.displaySharedByte(3)!=35 || m.displaySharedByte(4)!=17 ||
           m.displaySharedByte(7)!=80 || m.displaySharedByte(8)!=25)
            return 200;
        basicLocate(0,0);
        out('A');out('4');
        if(d.textByte(0)!='A' || d.textByte(2)!='4')return 201;
        // Sales slip dates use high, non-symmetric column coordinates.
        basicLocate(62,2);
        out('5');out('9');
        basicLocate(68,2);
        out('0');out('2');
        basicLocate(74,2);
        out('0');out('1');
        if(d.textByte(2*160+62*2)!='5' ||
           d.textByte(2*160+68*2)!='0' ||
           d.textByte(2*160+74*2+2)!='1')return 202;
        // Status inquiry during a partially received position sequence
        // must not consume the pending row argument.
        out(0x12);out(13);
        consoleParams();
        if(m.displaySharedByte(3)!=76 || m.displaySharedByte(4)!=2)
            return 203;
        out(0);out('L');
        if(d.textByte(26)!='L')return 204;
        // Scroll changes physical start, not the returned logical row.
        go(0,24);out(0x0a);
        consoleParams();
        if(d.textStartAddress()!=160 || m.displaySharedByte(3)!=0 ||
           m.displaySharedByte(4)!=24)return 205;
        out(0x1b);out('*');
        // Japanese CP/M-86 loader raw 1626h selects ESC . 4F 0F
        // when command 24h reports 400 lines. R9 must cover raster 15.
        if(d.crtcRegister(4)!=0x1a || d.crtcRegister(5)!=8 ||
           d.crtcRegister(9)!=15)return 74;
        for(BYTE c:{0x1b,0x2e,0x4f,0x0f})out(c);
        if(d.crtcRegister(10)!=0x4f || d.crtcRegister(11)!=15 ||
           d.textCursor().offset!=0)return 75;
        // Verify actual composed pixels, not only the cursor registers.
        // Use the underlying frame as reference, independent of palette.
        for(bool high:{true,false}) {
            auto frame=DisplayBitmap::captureFrame(d,high);
            const auto before=frame.argb;
            DisplayBitmap::compositeCursor(frame,d,0);
            const unsigned last=high?15:7;
            for(unsigned y=0;y<=last;++y)
                for(unsigned x=0;x<16;++x) {
                    const unsigned i=y*640+x;
                    const auto expected=before[i]^
                        ((y==last && x<8)?0x00ffffffu:0u);
                    if(frame.argb[i]!=expected)return 76;
                }
            frame.argb=before;
            DisplayBitmap::compositeCursor(frame,d,16);
            if(frame.argb!=before)return 77;
        }
        // Real Japanese mode console flags (CPM.SYS 50B0h).
        call(0x0c,0x56,0xd3);
        if(d.crtcRegister(10)!=0x4f)return 78;
        consoleParams();
        if(m.displaySharedByte(12)!=0x56 || m.displaySharedByte(13)!=0xd3)
            return 206;
        call(0x0e,0);
        if(d.crtcRegister(10)!=0x20)return 79;
        call(0x0f,0);
        if(d.crtcRegister(10)!=0x4f)return 80;
        call(0x0c,0,3);
        // 04h: empty FIFO must not finish a line input request.
        out(0x0c);
        wait();
        main->writeCpu(0xfd05,0x80);
        main->writeCpu(0xfc80,0);
        main->writeCpu(0xfc81,0);
        main->writeCpu(0xfc82,4);
        main->writeCpu(0xfc83,0);
        main->writeCpu(0xfd05,0);
        for(int i=0;i<20000;++i)m.executeOne();
        if(main->readCpu(0xfd05)==0)return 99;
        for(BYTE key:std::array<BYTE,5>{'1','2',0x08,'3',0x0d}) {
            m.enqueueDisplayKeyCode(key);
            for(int i=0;i<30000;++i)m.executeOne();
        }
        wait();
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0 ||
           m.displaySharedByte(4)!=5 || m.displaySharedByte(5)!=0x12 ||
           m.displaySharedByte(6)!=0 || m.displaySharedByte(7)!=0 ||
           m.displaySharedByte(8)!='1' || m.displaySharedByte(9)!='3')return 100;
        // Shift-JIS 04h: PF strings carry encoded pairs, ordinary
        // keys carry raw ANK. Cursor/BS must operate on whole glyphs.
        auto startJapaneseEdit=[&]() {
            wait();
            main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);
            main->writeCpu(0xfc81,0);
            main->writeCpu(0xfc82,4);
            main->writeCpu(0xfc83,0);
            main->writeCpu(0xfd05,0);
        };
        auto editKey=[&](unsigned key) {
            m.enqueueDisplayKeyCode(key);
            for(int i=0;i<100000;++i)m.executeOne();
        };
        call(0x37,0xff);
        graphicsCall(0x2a,{10,5,'A',0x82,0xa0,0xf9,0xc0});
        go(0,10);startJapaneseEdit();editKey(0x010a);
        if(d.textCursor().offset!=(10*80+4)*2 ||
           d.textByte((10*80)*2)!='A' ||
           d.textByte((10*80+3)*2)!=0x80)return 546;
        editKey(0x1d);
        if(d.textCursor().offset!=(10*80+3)*2)return 547;
        editKey(8);
        if(d.textCursor().offset!=(10*80+1)*2 ||
           d.textByte((10*80+1)*2)!=0x80 ||
           d.readPhysicalVram(10*1280+1)!=0 ||
           d.readPhysicalVram(10*1280+2)!=0)return 548;
        editKey(0x1c);editKey(0x010a);editKey(0x0d);wait();
        const BYTE editReply[]={0x12,10,0,'A',0xf9,0xc0,
                               'A',0x82,0xa0,0xf9,0xc0};
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0 ||
           m.displaySharedByte(4)!=sizeof(editReply))return 549;
        for(unsigned i=0;i<sizeof(editReply);++i)
            if(m.displaySharedByte(5+i)!=editReply[i])return 550;
        // 40 columns: one physical cell for each glyph; replacing
        // a JIS record with a raw ANK byte retires its raster.
        graphicsCall(0x01,{7,40,25,0,0,0,1});
        go(0,2);startJapaneseEdit();editKey(0x010a);
        editKey(0x1d);editKey(0x1d);
        editKey(0x9f);editKey(0x0d);wait();
        const BYTE edit40[]={0x12,2,0,'A',0xf9,0xdf,0xf9,0xc0};
        if(m.displaySharedByte(4)!=sizeof(edit40))return 551;
        for(unsigned i=0;i<sizeof(edit40);++i)
            if(m.displaySharedByte(5+i)!=edit40[i])return 552;
        graphicsCall(0x01,{7,80,25,0,0,0,1});
        // An explicit inline field boundary limits the editable span.
        // A wide PF glyph must not overwrite the following field.
        call(0x37,0xff);
        go(4,12);out('Z');go(4,12);out(0x11);out(7);
        graphicsCall(0x2a,{10,3,'A',0x82,0xa0});
        go(2,12);startJapaneseEdit();editKey(0x010a);
        if(d.textCursor().offset!=(12*80+3)*2)return 567;
        editKey('B');editKey('C');editKey(0x0d);wait();
        if(m.displaySharedByte(4)!=5 ||
           m.displaySharedByte(8)!='A' || m.displaySharedByte(9)!='B' ||
           d.textByte((12*80+4)*2)!='Z' ||
           !(d.textByte((12*80+4)*2+1)&0x80))return 568;
        // Native JIS mode: 01h + row + column is a single glyph.
        call(0x37,1);
        graphicsCall(0x2a,{10,5,'A',1,0x24,0x22,'B'});
        go(0,10);startJapaneseEdit();editKey(0x010a);
        if(d.textCursor().offset!=(10*80+4)*2)return 553;
        editKey(0x1d);
        if(d.textCursor().offset!=(10*80+3)*2)return 554;
        editKey(0x0d);wait();
        const BYTE nativeEdit[]={0x12,10,0,'A',1,0x24,0x22,'B'};
        if(m.displaySharedByte(4)!=sizeof(nativeEdit))return 555;
        for(unsigned i=0;i<sizeof(nativeEdit);++i)
            if(m.displaySharedByte(5+i)!=nativeEdit[i])return 556;
        go(0,10);call(0x05);
        if(m.displaySharedByte(4)!=sizeof(nativeEdit))return 557;
        for(unsigned i=0;i<sizeof(nativeEdit);++i)
            if(m.displaySharedByte(5+i)!=nativeEdit[i])return 558;
        go(0,11);startJapaneseEdit();editKey(0x010a);
        editKey(0x1d);editKey(8);editKey(0x0d);wait();
        if(m.displaySharedByte(4)!=5 || m.displaySharedByte(8)!='A' ||
           m.displaySharedByte(9)!='B')return 559;
        // Physical-row wrapping within a bounded 04h field.
        call(0x37,0xff);
        graphicsCall(0x2a,{10,4,'A',0x82,0xa0,'B'});
        go(78,14);startJapaneseEdit();editKey(0x010a);
        if(d.textCursor().offset!=(15*80+3)*2 ||
           d.textByte((14*80+78)*2)!='A' ||
           d.textByte((14*80+79)*2)!=0x20)return 569;
        editKey(0x1d);editKey(8);
        if(d.textCursor().offset!=(14*80+79)*2 ||
           d.textByte((14*80+79)*2)!='B' ||
           d.textByte((15*80)*2)!=0)return 570;
        editKey(0x0d);wait();
        if(m.displaySharedByte(4)!=5 || m.displaySharedByte(6)!=14 ||
           m.displaySharedByte(7)!=78 || m.displaySharedByte(8)!='A' ||
           m.displaySharedByte(9)!='B')return 571;
        // Read a completed multirow field from either occupied row.
        go(78,14);startJapaneseEdit();editKey(0x010a);editKey(0x0d);wait();
        for(const auto& pos:std::array<std::array<BYTE,2>,2>{{{{78,14}},{{1,15}}}}) {
            go(pos[0],pos[1]);call(0x05);
            const BYTE multiRead[]={0x12,14,78,'A',' ',0x82,0xa0,'B'};
            if(m.displaySharedByte(4)!=sizeof(multiRead))return 575;
            for(unsigned i=0;i<sizeof(multiRead);++i)
                if(m.displaySharedByte(5+i)!=multiRead[i])return 576;
            if(d.textCursor().offset!=(pos[1]*80+pos[0])*2)return 577;
        }
        // An explicit boundary on the next row stops the scan.
        go(1,18);out('Z');go(1,18);out(0x11);out(7);
        go(79,17);startJapaneseEdit();editKey('X');editKey('Y');
        editKey('Q');editKey(0x0d);wait();
        if(m.displaySharedByte(4)!=5 || m.displaySharedByte(8)!='X' ||
           m.displaySharedByte(9)!='Y' ||
           d.textByte((18*80+1)*2)!='Z')return 572;
        call(0x2a,10,0);
        call(0x37,0);
        out(0x0c);
        // Edit at the bottom of a partial console region. The
        // active field moves up one row before the next glyph draws.
        graphicsCall(0x01,{7,80,25,20,3,0,0});
        go(0,19);out('U');go(0,23);out('L');
        go(78,22);startJapaneseEdit();editKey('A');editKey('B');
        if(d.textCursor().offset!=(22*80)*2 ||
           d.textByte((21*80+78)*2)!='A' ||
           d.textByte((21*80+79)*2)!='B' ||
           d.textByte(19*160)!='U' || d.textByte(23*160)!='L')return 578;
        editKey('C');editKey(0x1d);editKey(8);
        if(d.textCursor().offset!=(21*80+79)*2)return 579;
        editKey(0x0d);wait();
        if(m.displaySharedByte(4)!=5 || m.displaySharedByte(6)!=21 ||
           m.displaySharedByte(7)!=78 || m.displaySharedByte(8)!='A' ||
           m.displaySharedByte(9)!='C')return 580;
        graphicsCall(0x01,{7,80,25,0,0,0,1});
        // 05h extracts the field containing the cursor, not its neighbors.
        go(0,3);out('L');go(3,3);out('A');out('B');
        go(7,3);out('R');go(3,3);out(0x11);out(7);
        go(7,3);out(0x11);out(7);
        go(5,3);call(0x05);
        if(m.displaySharedByte(4)!=5 || m.displaySharedByte(6)!=3 ||
           m.displaySharedByte(7)!=3 || m.displaySharedByte(8)!='A' ||
           m.displaySharedByte(9)!='B' ||
           d.textCursor().offset!=(3*80+5)*2)return 573;
        go(7,3);call(0x05);
        if(m.displaySharedByte(4)!=4 || m.displaySharedByte(7)!=7 ||
           m.displaySharedByte(8)!='R')return 574;
        out(0x0c);
        // 05h reads the displayed row without consuming a key or
        // moving the cursor. Interior spaces remain; trailing blanks
        // are omitted. Empty rows have count zero.
        go(0,2);
        for(BYTE c:std::array<BYTE,3>{'A',' ','B'})out(c);
        go(7,2);
        const auto readCursor=d.textCursor().offset;
        call(0x05);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0 ||
           m.displaySharedByte(4)!=6 || m.displaySharedByte(5)!=0x12 ||
           m.displaySharedByte(6)!=2 || m.displaySharedByte(7)!=0 ||
           m.displaySharedByte(8)!='A' || m.displaySharedByte(9)!=' ' ||
           m.displaySharedByte(10)!='B' ||
           d.textCursor().offset!=readCursor)return 101;
        go(0,3);
        call(0x05);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(4)!=0)return 102;
        out(0x0c);
        // Stock 6809 ROM's Loading suffix begins ESC G 07 ESC . 40 13.
        // Both shape arguments must be consumed, not printed as ASCII.
        // A following 13h starts native repeat and needs two more bytes;
        // do not leave that unrelated command pending for the next test.
        for(BYTE c:{0x1b,0x47,0x07,0x1b,0x2e,0x40,0x13})out(c);
        if(d.textCursor().offset!=0 || d.textByte(0)!=0 ||
           d.crtcRegister(10)!=0x40 || d.crtcRegister(11)!=0x13)return 39;
        // Exact CP/M-80 banner suffix: ESC . 67 07 (single raster).
        // Exercise counted strings as well as CHARACTER OUT.
        wait();
        main->writeCpu(0xfd05,0x80);
        main->writeCpu(0xfc80,0);
        main->writeCpu(0xfc81,0);
        main->writeCpu(0xfc82,0x03);
        main->writeCpu(0xfc83,4);
        main->writeCpu(0xfc84,0x1b);
        main->writeCpu(0xfc85,0x2e);
        main->writeCpu(0xfc86,0x67);
        main->writeCpu(0xfc87,0x07);
        main->writeCpu(0xfd05,0);
        wait();
        if(d.crtcRegister(10)!=0x67 || d.crtcRegister(11)!=0x07 ||
           d.textCursor().offset!=0)return 45;
        // Stock CP/M sends a 171-byte banner as 124+47 bytes, with
        // 03h followed by 64h. Its cursor escape is in the second block.
        auto stringChunk=[&](BYTE cmd,BYTE flags,const BYTE* bytes,unsigned count) {
            wait();
            main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);
            main->writeCpu(0xfc81,flags);
            main->writeCpu(0xfc82,cmd);
            main->writeCpu(0xfc83,BYTE(count));
            for(unsigned i=0;i<count;++i)main->writeCpu(0xfc84 + i,bytes[i]);
            main->writeCpu(0xfd05,0);
            wait();
        };
        BYTE first[124]={},last[47]={};
        first[0]='A';
        last[0]='B';
        last[43]=0x1b;last[44]=0x2e;last[45]=0x67;last[46]=0x07;
        for(BYTE c:{0x1b,0x2e,0x40,0x0f})out(c);
        stringChunk(0x03,0x80,first,124);
        if(m.displaySharedByte(0)!=0 || d.textByte(0)!='A' ||
           d.crtcRegister(10)!=0x40)return 51;
        stringChunk(0x64,0,last,47);
        if(m.displaySharedByte(0)!=0 || d.textByte(2)!='B' ||
           d.crtcRegister(10)!=0x67 || d.crtcRegister(11)!=7)return 52;
        // Continuation is no longer valid after the final block.
        stringChunk(0x64,0,last,47);
        if(m.displaySharedByte(0)!=0x46)return 53;
        // Escape sequence can also span the physical mailbox boundary.
        const BYTE escape[]={0x1b,0x2e};
        const BYTE shapeBytes[]={0x4e,0x0f};
        stringChunk(0x03,0x80,escape,2);
        stringChunk(0x64,0,shapeBytes,2);
        if(m.displaySharedByte(0)!=0 || d.crtcRegister(10)!=0x4e ||
           d.crtcRegister(11)!=15)return 54;
        out(0x16);
        for(BYTE c:{0x1b,0x2e,0x67,0x07})out(c);
        call(0x0e,0); // clear cursor-enable flag
        if(d.crtcRegister(10)!=0x20 || d.crtcRegister(11)!=7)return 46;
        for(BYTE c:{0x1b,0x2e,0x4e,0x0f})out(c);
        if(d.crtcRegister(10)!=0x20 || d.crtcRegister(11)!=15)return 47;
        call(0x0f,0);
        if(d.crtcRegister(10)!=0x4e || d.crtcRegister(11)!=15)return 48;
        call(0x0c,0,0);
        if(d.crtcRegister(10)!=0x20)return 49;
        call(0x0c,0x06,0xd3); // exact CP/M-80 console flags
        if(d.crtcRegister(10)!=0x4e)return 50;
        call(0x0c,0,3); // restore ordinary console flags
        // FM Calc A178h sends 03h count=2, payload 11h/color,
        // followed by positioned counted text (A094h). Its startup
        // title is yellow, copyright magenta, prompt white.
        out(0x16);
        const BYTE yellow[]={0x11,0x06};
        const BYTE magenta[]={0x11,0x05};
        const BYTE white[]={0x11,0x07};
        const BYTE fmc[]={'F','M','C','A','L','C'};
        stringChunk(0x03,0,yellow,2);
        if(d.textCursor().offset!=0 || !(d.textByte(1)&0x80))return 81;
        stringChunk(0x03,0,fmc,6);
        for(unsigned i=0;i<6;++i)
            if(d.textByte(i*2)!=fmc[i] || d.textByte(i*2+1)!=6)return 82;
        stringChunk(0x03,0,magenta,2);
        out('C');
        if(d.textByte(13)!=5)return 83;
        stringChunk(0x03,0,white,2);
        out('?');
        if(d.textByte(15)!=7)return 84;
        // The parser must retain the argument state across chunks.
        const BYTE control[]={0x11};
        const BYTE red[]={0x02,'R'};
        stringChunk(0x03,0x80,control,1);
        stringChunk(0x64,0,red,2);
        if(d.textByte(16)!='R' || d.textByte(17)!=2)return 85;
        // Alternate console table: 11h is ignored, not a prefix.
        call(0x0c,1,3);
        const BYTE alt[]={0x11,'X'};
        stringChunk(0x03,0,alt,2);
        if(d.textByte(18)!='X' || d.textByte(19)!=2)return 86;
        call(0x0c,0,3);
        out(0x16);
        out(0x1b);out('G');out(7);
        // Restore default full-height cursor for remaining tests.
        for(BYTE c:{0x1b,0x2e,0x40,0x0f})out(c);
        out('A');out('B');
        if(d.textByte(0)!='A'||d.textByte(2)!='B'||d.textCursor().offset!=4)return 4;
        out(0x1b);out('G');out(0x1a);out('C');
        if(d.textByte(4)!='C'||d.textByte(5)!=0x1a)return 5;
        go(1,0);out(0x1b);out('T');
        if(d.textByte(0)!='A'||d.textByte(2)!=0||d.textCursor().offset!=2)return 6;
        go(0,24);out(0x0a);
        if(d.textStartAddress()!=160)return 7;
        out(0x1b);out('*');
        if(d.textStartAddress()!=0||d.textCursor().offset!=0) {
            std::cerr<<"ESC *: start="<<d.textStartAddress()
                     <<" cursor="<<d.textCursor().offset
                     <<" subPC="<<std::hex<<m.displayCpuPc()
                     <<" mailbox command="<<unsigned(m.displaySharedByte(2))
                     <<" parser="<<unsigned(m.displayMemory(0x9c03))
                     <<" col="<<unsigned(m.displayMemory(0x9c00))
                     <<" row="<<unsigned(m.displayMemory(0x9c01))
                     <<" shadow="<<unsigned(m.displayMemory(0x9c0b))<<"\n";
            return 8;
        }
        call(0x2d);
        if(m.displaySharedByte(3)!=0x80)return 9;
        m.enqueueDisplayKeyCode(0x0041);
        m.enqueueDisplayKeyCode(0x0116);
        // Host keys reach AFEC/AFED on the periodic display NMI (60000
        // sub-CPU cycles), not immediately on enqueue. Allow multiple ticks.
        for(int i=0;i<100000;++i)m.executeOne();
        call(0x2d);
        if(m.displaySharedByte(3)!=0||m.displaySharedByte(4)!=0x41) {
            std::cerr<<"First key: expected 0041, got "<<std::hex
                     <<unsigned(m.displaySharedByte(3))<<":"
                     <<unsigned(m.displaySharedByte(4))
                     <<" subPC="<<m.displayCpuPc()<<" FIFO head="
                     <<unsigned(m.displayMemory(0x9c09))<<" tail="
                     <<unsigned(m.displayMemory(0x9c0a))<<"\n";
            return 10;
        }
        call(0x2d);
        if(m.displaySharedByte(3)!=1||m.displaySharedByte(4)!=0x16) {
            std::cerr<<"Second key: expected 0116, got "<<std::hex
                     <<unsigned(m.displaySharedByte(3))<<":"
                     <<unsigned(m.displaySharedByte(4))<<"\n";
            return 11;
        }
        call(0x2d);
        if(m.displaySharedByte(3)!=0x80)return 12;
        // Legacy CP/M BIOS uses 29h for ordinary characters and 2Dh
        // for raw events. Empty input must not look like ASCII NUL.
        call(0x29);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0x80 ||
           m.displaySharedByte(4)!=0)return 41;
        m.enqueueDisplayKeyCode(0x0042);
        for(int i=0;i<100000;++i)m.executeOne();
        call(0x29);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!='B' ||
           m.displaySharedByte(4)!=1)return 42;
        call(0x2d);
        if(m.displaySharedByte(3)!=0x80)return 43;
        // F-BASIC V5.0 calls the input vector with B=07h.
        // 29h status modes must return success and count zero when
        // empty, not 46h or the ordinary-read 8000h sentinel.
        for(BYTE mode:{5,7}) {
            call(0x29,mode);
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0 ||
               m.displaySharedByte(4)!=0)return 87;
        }
        for(BYTE mode:{4,6}) {
            call(0x29,mode);
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0x80 ||
               m.displaySharedByte(4)!=0) {
                std::cerr<<"29h empty status mode "<<unsigned(mode)
                         <<": "<<unsigned(m.displaySharedByte(0))<<' '
                         <<unsigned(m.displaySharedByte(3))<<' '
                         <<unsigned(m.displaySharedByte(4))<<'\n';
                return 88;
            }
        }
        m.enqueueDisplayKeyCode(0x0031);
        m.enqueueDisplayKeyCode(0x0032);
        for(int i=0;i<100000;++i)m.executeOne();
        // Bit 1 must not flush the queue in either status mode.
        for(BYTE mode:{5,7}) {
            call(0x29,mode);
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0 ||
               m.displaySharedByte(4)!=2)return 89;
        }
        for(BYTE mode:{4,6}) {
            call(0x29,mode);
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!='1' ||
               m.displaySharedByte(4)!=1)return 90;
        }
        for(BYTE ch:{'1','2'}) {
            call(0x29,0);
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=ch ||
               m.displaySharedByte(4)!=1)return 91;
        }
        call(0x29,7);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0 ||
           m.displaySharedByte(4)!=0)return 92;
        // Stock 2Eh stores the allocation byte; E239 rejects all
        // cooked modes while allocation is nonzero or flag 12 is set.
        m.enqueueDisplayKeyCode(0x0033);
        for(int i=0;i<100000;++i)m.executeOne();
        call(0x2e,1);
        if(m.displaySharedByte(0)!=0)return 93;
        for(BYTE mode:{0,1,2,3,4,5,6,7}) {
            call(0x29,mode,0x5a);
            if(m.displaySharedByte(0)!=0x46 ||
               m.displaySharedByte(3)!=mode ||
               m.displaySharedByte(4)!=0x5a)return 94;
        }
        call(0x2e,0xff);
        call(0x29,0);
        if(m.displaySharedByte(0)!=0x46)return 95;
        call(0x2e,0);
        call(0x29,0);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!='3' ||
           m.displaySharedByte(4)!=1)return 96;
        call(0x0f,12);
        for(BYTE mode:{0,1,4,7}) {
            call(0x29,mode,0xa5);
            if(m.displaySharedByte(0)!=0x46 ||
               m.displaySharedByte(3)!=mode ||
               m.displaySharedByte(4)!=0xa5)return 97;
        }
        call(0x0e,12);
        call(0x29,7);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0 ||
           m.displaySharedByte(4)!=0)return 98;
        // 37h auxiliary settings: ordinary keyboard bytes only.
        auto queueAnk=[&](BYTE ch) {
            m.enqueueDisplayKeyCode(ch);
            for(int i=0;i<100000;++i)m.executeOne();
        };
        auto expectCooked=[&](BYTE mode,BYTE ch) {
            call(0x29,mode);
            return m.displaySharedByte(0)==0 &&
                   m.displaySharedByte(3)==ch && m.displaySharedByte(4)==1;
        };
        call(0x37,0xff,0,0);
        // Synchronize with the firmware FIFO, not an assumed number
        // of scheduler iterations. PAINT coverage changes timer phase.
        const BYTE sjHead=bus.readMemory(0x9c09);
        m.enqueueDisplayKeyCode(0x80);
        for(unsigned i=0;i<500000 &&
            bus.readMemory(0x9c0a)==sjHead;++i)m.executeOne();
        if(bus.readMemory(0x9c0a)==sjHead) {
            std::cerr<<"29h SJIS: raw key delivery timeout\n";
            return 526;
        }
        call(0x29,5);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0 ||
           m.displaySharedByte(4)!=2) {
            std::cerr<<"29h SJIS count: status="
                     <<unsigned(m.displaySharedByte(0))
                     <<" count="<<((unsigned(m.displaySharedByte(3))<<8) |
                                    unsigned(m.displaySharedByte(4)))
                     <<" head="<<unsigned(bus.readMemory(0x9c09))
                     <<" tail="<<unsigned(bus.readMemory(0x9c0a))
                     <<" sjmode="<<unsigned(bus.readMemory(0x9c1a))
                     <<" sjaux="<<unsigned(bus.readMemory(0x9c2f))
                     <<" pending="<<unsigned(bus.readMemory(0x9c30))
                     <<" raw="<<unsigned(bus.readMemory(0x9e00+2*sjHead))
                     <<':'<<unsigned(bus.readMemory(0x9e01+2*sjHead))<<'\n';
            return 526;
        }
        if(!expectCooked(4,0x81) || !expectCooked(6,0x81) ||
           !expectCooked(0,0x81))return 527;
        call(0x29,5);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=1)return 528;
        if(!expectCooked(4,0xc0) || !expectCooked(0,0xc0))return 529;
        // Explicit flush discards the pending SJIS trail as well
        // as raw FIFO data and unfinished PF expansion.
        queueAnk(0x80);
        if(!expectCooked(0,0x81))return 639;
        queueAnk('Q');
        call(0x29,2);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0x80 ||
           m.displaySharedByte(4)!=0)return 640;
        call(0x29,5);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=0)return 641;
        call(0x37,0xff,0xff,0);
        queueAnk(0x9f);queueAnk(0xfc);queueAnk(0xa6);
        if(!expectCooked(0,0xf9) || !expectCooked(0,0xdf) ||
           !expectCooked(0,0xf9) || !expectCooked(0,0xfc) ||
           !expectCooked(0,0xa6))return 530;
        // +5 is independent of +3; unsupported selectors retain state.
        call(0x37,2,0,1);
        queueAnk(0x80);
        if(!expectCooked(4,0x80) || !expectCooked(0,0x80))return 531;
        call(0x37,2,0,2);
        queueAnk(0xfc);
        if(!expectCooked(0,0xfc))return 532;
        call(0x37,2,0,0);
        queueAnk(0xe0);
        if(!expectCooked(0,0xf9) || !expectCooked(0,0xe0))return 533;
        // Raw 2Dh never converts, and native mode clears pending trail.
        queueAnk(0x9f);call(0x2d);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=0x9f)return 534;
        queueAnk(0x80);
        if(!expectCooked(0,0xf9))return 535;
        call(0x37,1,0,0);
        queueAnk(0x80);
        if(!expectCooked(0,0x80))return 536;
        call(0x37,0);
        // C9B5 reset allocation clears every PF slot.
        for(BYTE pf=1;pf<=10;++pf) {
            call(0x2b,pf);
            if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=0) {
                std::cerr<<"PF initial definition not empty: "<<unsigned(pf)<<'\n';
                return 360;
            }
        }
        // PF1 definition, fixed-length readback and cooked expansion.
        graphicsCall(0x2a,{1,3,'X','Y','Z'});
        if(m.displaySharedByte(0)!=0)return 351;
        call(0x2b,1);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=3 ||
           m.displaySharedByte(4)!='X' || m.displaySharedByte(5)!='Y' ||
           m.displaySharedByte(6)!='Z' || m.displaySharedByte(7)!=0)return 352;
        call(0x2a,0,1,'A');
        if(m.displaySharedByte(0)!=0x46)return 353;
        call(0x2a,1,16);
        if(m.displaySharedByte(0)!=0x46)return 354;
        m.enqueueDisplayKeyCode(0x0101);
        for(int i=0;i<100000;++i)m.executeOne();
        call(0x29,5);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=3)return 355;
        call(0x29,4);
        if(m.displaySharedByte(3)!='X' || m.displaySharedByte(4)!=1)return 356;
        for(BYTE ch:{'X','Y','Z'}) {
            call(0x29);
            if(m.displaySharedByte(3)!=ch || m.displaySharedByte(4)!=1)return 357;
        }
        // Updating an unrelated PF definition or the interrupt mask
        // must preserve the suffix of a partially consumed PF string.
        m.enqueueDisplayKeyCode(0x0101);
        for(unsigned i=0;i<100000;++i)m.executeOne();
        if(!expectCooked(0,'X'))return 645;
        graphicsCall(0x2a,{2,1,'K'});
        call(0x2c,0,2);
        call(0x29,5);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=2)return 646;
        if(!expectCooked(4,'Y') || !expectCooked(0,'Y') ||
           !expectCooked(0,'Z'))return 647;
        call(0x2c,0,0);
        call(0x2a,2,0);
        // Redefining the actual expanding slot cancels its old suffix.
        m.enqueueDisplayKeyCode(0x0101);
        for(unsigned i=0;i<100000;++i)m.executeOne();
        if(!expectCooked(0,'X'))return 648;
        graphicsCall(0x2a,{1,1,'N'});
        call(0x29,5);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=0)return 649;
        graphicsCall(0x2a,{1,3,'X','Y','Z'});
        // PF definitions are already encoded bytes, not raw ANK keys.
        graphicsCall(0x2a,{1,2,0xf9,0xc0});
        call(0x37,0xff,0xff,0);
        m.enqueueDisplayKeyCode(0x0101);
        for(int i=0;i<100000;++i)m.executeOne();
        call(0x29,5);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=2)return 537;
        if(!expectCooked(4,0xf9) || !expectCooked(0,0xf9) ||
           !expectCooked(0,0xc0))return 538;
        call(0x37,0);
        graphicsCall(0x2a,{1,3,'X','Y','Z'});
        // Raw 2Dh must still return the unexpanded hardware key.
        m.enqueueDisplayKeyCode(0x0101);
        for(int i=0;i<100000;++i)m.executeOne();
        call(0x2d);
        if(m.displaySharedByte(3)!=1 || m.displaySharedByte(4)!=1)return 358;
        // Shift-PF1 uses the same definition (E460 low nibble).
        m.enqueueDisplayKeyCode(0x0121);
        for(int i=0;i<100000;++i)m.executeOne();
        call(0x29,5);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=3)return 361;
        for(BYTE ch:{'X','Y','Z'}) {
            call(0x29);
            if(m.displaySharedByte(3)!=ch || m.displaySharedByte(4)!=1)return 362;
        }
        // Native/alternate special key tables, including modifier groups.
        for(BYTE mode:{0,1}) {
            call(0x0c,mode,3);
            const std::array<std::array<BYTE,2>,3> cases{{
                {{0x16,static_cast<BYTE>(mode?0x0b:0x1e)}},
                {{0x38,static_cast<BYTE>(mode?0x08:0x02)}},
                {{0x59,static_cast<BYTE>(mode?0x0c:0x1c)}}}};
            for(auto entry:cases) {
                m.enqueueDisplayKeyCode(0x0100|entry[0]);
                for(int i=0;i<100000;++i)m.executeOne();
                call(0x29,5);
                if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=1)return 363;
                call(0x29,4);
                if(m.displaySharedByte(3)!=entry[1] || m.displaySharedByte(4)!=1)return 364;
                call(0x29);
                if(m.displaySharedByte(3)!=entry[1] || m.displaySharedByte(4)!=1)return 365;
            }
        }
        call(0x0c,0,3);
        call(0x2c,0,1);
        call(0x2b,1);
        if(m.displaySharedByte(3)!=3)return 359;
        // PF IRQ is independent of console flag 12 and must not
        // expand or occupy the raw input FIFO. Shift code is retained.
        m.enqueueDisplayKeyCode(0x0101);
        m.enqueueDisplayKeyCode(0x0121);
        auto waitPfEvent=[&](BYTE code) {
            for(int i=0;i<300000;++i) {
                if((m.systemBoard().eventStatus()&1) &&
                   main->readCpu(0xfd20)==8 &&
                   main->readCpu(0xfd21)==1 &&
                   main->readCpu(0xfd22)==code)return true;
                m.executeOne();
            }
            return false;
        };
        if(!waitPfEvent(1))return 366;
        for(int i=0;i<100000;++i)m.executeOne();
        if(main->readCpu(0xfd22)!=1)return 367;
        call(0x29,5);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=0)return 368;
        call(0x2d);
        if(m.displaySharedByte(3)!=0x80)return 369;
        (void)main->readCpu(0xfd04);
        main->writeCpu(0xfd04,0);
        if(!waitPfEvent(0x21))return 370;
        (void)main->readCpu(0xfd04);
        main->writeCpu(0xfd04,0);
        for(int i=0;i<1000;++i)m.executeOne();
        call(0x2c,0,0);
        call(0x2a,1,0);
        // Stock Japanese CP/M-86 enables flag 12 with 0Fh, disables
        // it with 0Eh (CPM.SYS 7920h). Exercise the real ROM FIRQ,
        // event latches, and explicit main-side ACK, not a host injection.
        auto waitEvent=[&] {
            for(int i=0;i<300000;++i) {
                if(m.systemBoard().eventStatus()&1)return true;
                m.executeOne();
            }
            return false;
        };
        call(0x0f,12);
        m.enqueueDisplayKeyCode(0x0043);
        m.enqueueDisplayKeyCode(0x0044);
        if(!waitEvent() || main->readCpu(0xfd20)!=8 ||
           main->readCpu(0xfd21)!=0 || main->readCpu(0xfd22)!='C')return 55;
        for(int i=0;i<100000;++i)m.executeOne();
        if(main->readCpu(0xfd22)!='C')return 56; // no overwrite before ACK
        const BYTE firstStatus=main->readCpu(0xfd04);
        if(!(firstStatus&1)) {
            std::cerr<<"First ATTENTION lost before ACK: FD04="
                     <<std::hex<<unsigned(firstStatus)
                     <<" mainPC="<<main->cpu().pc()
                     <<" subPC="<<m.displayCpuPc()
                     <<" ACK="<<unsigned(m.systemBoard().eventControl())<<"\n";
            return 57;
        }
        main->writeCpu(0xfd04,0);
        if(!waitEvent() || main->readCpu(0xfd20)!=8 ||
           main->readCpu(0xfd21)!=0 || main->readCpu(0xfd22)!='D')return 58;
        if(!(main->readCpu(0xfd04)&1))return 59;
        main->writeCpu(0xfd04,0);
        for(int i=0;i<1000;++i)m.executeOne();
        if(m.systemBoard().eventStatus()&1)return 60;
        // OPT-4D: repeat BackSpace across the actual ROM event/ACK
        // path, including interleaved text and the native cursor map.
        // No synthetic ESC, CR, NUL or duplicate byte is permitted.
        call(0x0e,8);
        auto expectKeyEvent=[&](BYTE expected) {
            if(!waitEvent() || !(main->readCpu(0xfd04)&1))return false;
            const bool ok=main->readCpu(0xfd20)==8 &&
                          main->readCpu(0xfd21)==0 &&
                          main->readCpu(0xfd22)==expected;
            main->writeCpu(0xfd04,0);
            return ok;
        };
        // Raw allocation takes precedence over ordinary flag-12
        // delivery. An interrupt PF retains its dedicated event path.
        call(0x2e,1);
        call(0x2c,0,1);
        m.enqueueDisplayKeyCode(0x0047);
        m.enqueueDisplayKeyCode(0x0119);
        m.enqueueDisplayKeyCode(0x0101);
        if(!waitPfEvent(1))return 650;
        (void)main->readCpu(0xfd04);
        main->writeCpu(0xfd04,0);
        for(unsigned i=0;i<100000;++i)m.executeOne();
        if(m.systemBoard().eventStatus()&1)return 651;
        call(0x29,5);
        if(m.displaySharedByte(0)!=0x46)return 652;
        call(0x2d);
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!='G')return 653;
        call(0x2d);
        if(m.displaySharedByte(3)!=1 || m.displaySharedByte(4)!=0x19)return 654;
        m.enqueueDisplayKeyCode(0x0048);
        for(unsigned i=0;i<100000;++i)m.executeOne();
        if(m.systemBoard().eventStatus()&1)return 655;
        call(0x2e,0);
        if(!expectKeyEvent('H'))return 656;
        call(0x2c,0,0);
        // Wire encoding must also apply to unsolicited keyboard
        // events, independently of the most recent mailbox command.
        call(0x37,0xff,0,0);
        m.enqueueDisplayKeyCode(0x0080);
        m.enqueueDisplayKeyCode(0x0041);
        if(!expectKeyEvent(0x81) || !expectKeyEvent(0xc0) ||
           !expectKeyEvent('A')) {
            std::cerr<<"SJIS keyboard event byte sequence failed\n";
            return 642;
        }
        call(0x37,0xff,0xff,0);
        m.enqueueDisplayKeyCode(0x009f);
        if(!expectKeyEvent(0xf9) || !expectKeyEvent(0xdf))return 643;
        call(0x37,0xff,0,1);
        m.enqueueDisplayKeyCode(0x0080);
        if(!expectKeyEvent(0x80))return 644;
        call(0x37,0);
        for(unsigned burst=0;burst<4;++burst) {
            m.enqueueDisplayKeyCode(0x0061);
            for(unsigned i=0;i<24;++i)m.enqueueDisplayKeyCode(0x0008);
            m.enqueueDisplayKeyCode(0x0062);
            if(!expectKeyEvent('a'))return 501;
            for(unsigned i=0;i<24;++i)
                if(!expectKeyEvent(8))return 502;
            if(!expectKeyEvent('b'))return 503;
        }
        for(const auto& key:std::array<std::pair<unsigned,BYTE>,9>{{
            {0x0114,0x7f},{0x0116,0x1e},{0x0117,0x1f},
            {0x0118,0x1d},{0x0119,0x1c},{0x001c,0x1c},
            {0x001d,0x1d},{0x0009,9},{0x000d,13}}}) {
            m.enqueueDisplayKeyCode(key.first);
            if(!expectKeyEvent(key.second))return 504;
        }
        for(unsigned i=0;i<100000;++i)m.executeOne();
        if(m.systemBoard().eventStatus()&1)return 505;
        call(0x0e,12);
        m.enqueueDisplayKeyCode(0x0045);
        for(int i=0;i<100000;++i)m.executeOne();
        if(m.systemBoard().eventStatus()&1)return 61;
        call(0x29);
        if(m.displaySharedByte(3)!='E' || m.displaySharedByte(4)!=1)return 62;
        // 0Ch must also select the mode through its high byte.
        call(0x0c,0x10,3);
        m.enqueueDisplayKeyCode(0x0046);
        if(!waitEvent() || main->readCpu(0xfd22)!='F')return 63;
        (void)main->readCpu(0xfd04);
        main->writeCpu(0xfd04,0);
        for(int i=0;i<1000;++i)m.executeOne();
        call(0x0c,0,3);
        // Stock command 0B: ten bytes of horizontal tab positions.
        // CP/M sends a zero bitmap during startup.
        wait();
        main->writeCpu(0xfd05,0x80);
        for(unsigned i=0;i<13;++i)main->writeCpu(0xfc80 + i,0);
        main->writeCpu(0xfc82,0x0b);
        main->writeCpu(0xfd05,0);
        wait();
        if(m.displaySharedByte(0)!=0)return 44;
        // Layer enable is owned by the main CPU, not the sub-ROM.
        out(0x1b);out('G');out(7);
        main->writeCpu(0xfda0,3);
        go(2,1);call(0x34,0x24,0x22);
        consoleParams();
        if(m.displaySharedByte(3)!=2 || m.displaySharedByte(4)!=1)
            return 207;
        if(m.mainDisplayControl()!=3 || d.textCursor().offset!=164 ||
           d.readPhysicalVram(1282)!=0x81 || d.readPhysicalVram(1283)!=0x42)
            return 15;
        main->writeCpu(0xfda0,15);
        go(4,1);call(0x34,0x50,0x21);
        if(d.readPhysicalVram(1284)!=0x18 || d.readPhysicalVram(1285)!=0x24)
            return 16;
        go(3,1);out('X');
        if(d.readPhysicalVram(1282)!=0 || d.readPhysicalVram(1283)!=0)
            return 17;
        go(0,24);out(0x0a);
        if(d.graphicsDisplayAddress()!=1280 || d.textStartAddress()!=160 ||
           d.readPhysicalVram(1284)!=0x18)return 18;
        out(0x1b);out('*');
        if(d.graphicsDisplayAddress()!=0 || d.readPhysicalVram(1284)!=0)
            return 19;
        // Exact Shift-JIS sample bytes from NitrOS-9 kanjitest.
        main->writeCpu(0xfda0,0x0d);
        call(0x37,0xff);
        if(m.displaySharedByte(0)!=0)return 21;
        const BYTE samples[][4]={
            {0x8a,0xbf,0x30,0x70},
            {0x8e,0x9a,0x31,0x71},
            {0x93,0xfa,0x32,0x72},
            {0x96,0x7b,0x33,0x73},
            {0x8c,0xea,0x34,0x74},
            {0x88,0x9f,0x35,0x75},
            {0x98,0x9f,0x18,0x24},
            {0x98,0xa0,0x37,0x77},
            {0x98,0xa1,0x38,0x78},
            {0x98,0xa2,0x39,0x79},
            {0x98,0xa3,0x3a,0x7a}
        };
        unsigned x=0;
        for(const auto& s:samples) {
            const auto before=d.kanjiStatistics().selections;
            out(s[0]);
            if(d.kanjiStatistics().selections!=before ||
               d.textCursor().offset!=x*2)return 22;
            out(s[1]);
            if(d.kanjiStatistics().selections!=before+1 ||
               d.readPhysicalVram(x)!=s[2] ||
               d.readPhysicalVram(x+1)!=s[3] ||
               d.textCursor().offset!=(x+2)*2) {
                std::cerr<<"Shift-JIS pair failed at column "<<x<<"\n";
                return 23;
            }
            x+=2;
        }
        out('A');out(0xa6);
        if(d.textByte(x*2)!='A'||d.textByte((x+1)*2)!=0xa6)return 24;
        go(79,2);out(0x98);out(0x9f);
        if(d.readPhysicalVram(3*1280)!=0x18 ||
           d.textCursor().offset!=(3*80+2)*2)return 25;
        go(78,4);out(0x98);out(0x9f);
        if(d.readPhysicalVram(4*1280+78)!=0x18 ||
           d.textCursor().offset!=5*160)return 26;
        // Invalid trail reprocessed as a native control; no stale lead.
        out(0x98);out(0x0d);out('B');
        if(d.textByte(5*160)!='B')return 27;
        out(0x98);call(0x37,0);
        out(0x9f);
        if(d.textByte(5*160+2)!=0x9f)return 28;
        call(0x37,0xff);call(0x37,1);
        out(0x98);
        if(d.textByte(5*160+4)!=0x98)return 29;
        if(m.mainDisplayControl()!=0x0d)return 30;
        // FM-11 F9C0..F9FC extension: all 61 codes are single ANK cells.
        call(0x37,0xff);go(0,10);
        for(unsigned trail=0xc0;trail<=0xfc;++trail) {
            const auto before=d.kanjiStatistics().selections;
            const unsigned pos=(10*80+trail-0xc0)*2;
            out(0xf9);
            if(d.textCursor().offset!=pos ||
               d.kanjiStatistics().selections!=before)return 506;
            out(static_cast<BYTE>(trail));
            const auto code=static_cast<BYTE>(trail<0xe0?trail&0xbf:trail);
            if(d.textByte(pos)!=code || d.textCursor().offset!=pos+2 ||
               d.kanjiStatistics().selections!=before)return 507;
        }
        out('Q');out(0x82);out(0xa0);
        if(d.textByte((10*80+61)*2)!='Q' ||
           d.textCursor().offset!=(10*80+64)*2)return 508;
        // A converted 87h is an actual block, not a direct-JIS placeholder.
        go(0,11);call(0x34,0x24,0x22);out(0xf9);out(0xc7);
        if(d.textByte((11*80)*2)!=0x87 ||
           d.readPhysicalVram(11*1280)!=0 ||
           d.readPhysicalVram(11*1280+1)!=0)return 509;
        // Stock EB71: reserved row-22 codes alias FM-11 external glyphs.
        defineExternal(0x75,0x42,0x51);
        defineExternal(0x75,0x7e,0x61);
        const BYTE aliasTrails[]={0xc0,0xfc};
        go(0,12);
        for(unsigned i=0;i<2;++i) {
            out(0x81);out(aliasTrails[i]);
            if(d.textCursor().offset!=(12*80+(i+1)*2)*2)return 511;
            const unsigned p=12*1280+i*2;
            const BYTE seed=i?0x61:0x51;
            for(unsigned y=0;y<16;++y)
                if(d.readPhysicalVram(p+y*80)!=static_cast<BYTE>(seed+y*2) ||
                   d.readPhysicalVram(p+y*80+1)!=static_cast<BYTE>(seed+y*2+1))return 512;
        }
        graphicsCall(0x08,{0,12,3,12});
        if(m.displaySharedByte(3)!=8 ||
           m.displaySharedByte(5)!=0x75 || m.displaySharedByte(7)!=0x42 ||
           m.displaySharedByte(9)!=0x75 || m.displaySharedByte(11)!=0x7e)return 513;
        // All stock leads outside standard JIS map to a full-width blank,
        // except the explicitly converted F9 single-cell extension.
        go(0,13);
        unsigned blankCol=0;
        for(unsigned lead=0x80;lead<=0xfc;lead=lead==0x80?0xf0:lead+1) {
            const unsigned pos=(13*80+blankCol)*2;
            out(static_cast<BYTE>(lead));
            if(d.textCursor().offset!=pos)return 514;
            out(0x40);
            if(d.textCursor().offset!=pos+4)return 515;
            graphicsCall(0x08,{static_cast<BYTE>(blankCol),13,
                               static_cast<BYTE>(blankCol+1),13});
            if(m.displaySharedByte(3)!=4 || m.displaySharedByte(5)!=0x21 ||
               m.displaySharedByte(7)!=0x21)return 516;
            blankCol+=2;
        }
        // A0..DF and FD..FF remain one-byte codes, never pending leads.
        out(0xa0);out(0xdf);out(0xfd);out(0xfe);out(0xff);out('Q');
        if(d.textCursor().offset!=(13*80+blankCol+6)*2 ||
           d.textByte((13*80+blankCol+5)*2)!='Q')return 517;
        // GETC converts the saved JIS codes, not the raster or attributes.
        go(0,14);out(0x82);out(0xa0);out(0x81);out(0xc0);
        out(0xf9);out(0xc0);out(0xf9);out(0xfc);out(0x80);out(0x40);out('Z');
        call(0x05);
        const BYTE reverseExpected[]={0x12,14,0,0x82,0xa0,0x81,0xc0,
                                     0xf9,0xc0,0xf9,0xfc,0x20,0x20,'Z'};
        if(m.displaySharedByte(4)!=sizeof(reverseExpected))return 519;
        for(unsigned i=0;i<sizeof(reverseExpected);++i)
            if(m.displaySharedByte(5+i)!=reverseExpected[i])return 520;
        consoleParams();
        if(m.displaySharedByte(3)!=9 || m.displaySharedByte(4)!=14)return 521;
        // A full row of escaped ANK codes exceeds one mailbox reply.
        go(0,15);
        for(unsigned i=0;i<80;++i){out(0xf9);out(0xc0);}
        go(0,15);call(0x05);
        if(m.displaySharedByte(4)!=123 || !(m.displaySharedByte(1)&0x80))return 522;
        for(unsigned i=3;i<123;++i)
            if(m.displaySharedByte(5+i)!=((i-3)%2?0xc0:0xf9))return 523;
        call(0x64);
        if(m.displaySharedByte(4)!=40 || (m.displaySharedByte(1)&0x80))return 524;
        for(unsigned i=0;i<40;++i)
            if(m.displaySharedByte(5+i)!=(i%2?0xc0:0xf9))return 525;
        call(0x37,0);
        // Exercise metadata origin wrap and independent VRAM rings.
        out(0x1b);out('*');
        for(unsigned i=0;i<52;++i) {
            go(6,24);call(0x34,0x24,0x22);
            const auto addr=(d.graphicsDisplayAddress()+24*1280+6)&0x7fff;
            if(d.readPhysicalVram(addr)!=0x81 ||
               d.readPhysicalVram((addr+1)&0x7fff)!=0x42)return 31;
            go(0,24);out(0x0a);
            if(d.readPhysicalVram(addr)!=0x81)return 32;
            go(7,23);out('X');
            if(d.readPhysicalVram(addr)!=0 ||
               d.readPhysicalVram((addr+1)&0x7fff)!=0)return 33;
        }
        // Keep glyphs alive until they scroll off the top, across ring wrap.
        go(10,24);call(0x34,0x24,0x22);
        const auto old=(d.graphicsDisplayAddress()+24*1280+10)&0x7fff;
        for(unsigned i=0;i<24;++i) {
            go(0,24);out(0x0a);
            if(d.readPhysicalVram(old)!=0x81)return 34;
        }
        go(0,24);out(0x0a);
        if(d.readPhysicalVram(old)!=0 ||
           d.readPhysicalVram((old+1)&0x7fff)!=0)return 35;
        // Reverse rendering uses a distinct loop and must retain all rasters.
        out(0x1b);out('*');out(0x1b);out('G');out(0x0f);
        go(2,0);call(0x34,0x24,0x22);
        for(unsigned i=0;i<16;++i)
            if(d.readPhysicalVram(i*80+2)!=0x7e ||
               d.readPhysicalVram(i*80+3)!=0xbd)return 36;
        // Japanese CP/M-86 CPM.SYS 2F19h..2F6Ch:
        // prepare a cell, backspace, direct JIS draw, two ANK placeholders.
        // Its Japanese banner contains Shift-JIS 8265h -> JIS 2346h.
        out(0x1b);out('*');out(0x1b);out('G');out(7);
        out(' ');out(8);
        call(0x34,0x23,0x46);
        if(d.textCursor().offset!=0)return 64;
        out(' ');out(' ');
        if(d.textCursor().offset!=4)return 65;
        for(unsigned i=0;i<16;++i)
            if(d.readPhysicalVram(i*80)!=0x3c ||
               d.readPhysicalVram(i*80+1)!=0x80)return 66;
        // A second glyph immediately after the first must retain both.
        out(' ');out(8);call(0x34,0x24,0x22);out(' ');out(' ');
        if(d.textCursor().offset!=8 || d.readPhysicalVram(0)!=0x3c ||
           d.readPhysicalVram(2)!=0x81 || d.readPhysicalVram(3)!=0x42)return 67;
        // External JIS console glyph: 34h shares 35h/28h source,
        // cursor stays unchanged and selected glyph is rendered exactly.
        defineExternal(0x75,0x21,0x51);
        go(12,2);
        const auto extAddr=(d.graphicsDisplayAddress()+2*1280+12)&0x7fff;
        const auto extCursor=d.textCursor().offset;
        call(0x34,0x75,0x21);
        if(m.displaySharedByte(0)!=0 ||
           d.textCursor().offset!=extCursor)return 178;
        for(unsigned y=0;y<16;++y)
            for(unsigned b=0;b<2;++b)
                if(d.readPhysicalVram((extAddr+y*80+b)&0x7fff)
                   !=static_cast<BYTE>(0x51+y*2+b))return 179;
        // JIS 7521 = Shift-JIS EB40. Same source via stream output.
        call(0x37,0xff);
        go(16,2);
        out(0xeb);out(0x40);
        if(d.textCursor().offset!=(2*80+18)*2)return 180;
        for(unsigned y=0;y<16;++y)
            for(unsigned b=0;b<2;++b)
                if(d.readPhysicalVram((extAddr+4+y*80+b)&0x7fff)
                   !=static_cast<BYTE>(0x51+y*2+b))return 181;
        call(0x37,0);
        go(13,2);out('X');
        if(d.readPhysicalVram(extAddr)!=0 ||
           d.readPhysicalVram((extAddr+1)&0x7fff)!=0)return 182;
        // Explicit text overwrite still retires a direct glyph pair.
        go(1,0);out('X');
        if(d.readPhysicalVram(0)!=0 || d.readPhysicalVram(1)!=0 ||
           d.readPhysicalVram(2)!=0x81)return 68;
        // Same-cell overwrite must replace every raster, with no
        // stale bits and metadata still retired exactly once.
        out(0x1b);out('*');out(0x1b);out('G');out(7);
        go(4,2);call(0x34,0x24,0x22);
        go(4,2);call(0x34,0x23,0x46);
        for(unsigned y=0;y<16;++y)
            if(d.readPhysicalVram((32+y)*80+4)!=0x3c ||
               d.readPhysicalVram((32+y)*80+5)!=0x80)return 237;
        go(5,2);out('X');
        for(unsigned y=0;y<16;++y)
            if(d.readPhysicalVram((32+y)*80+4)!=0 ||
               d.readPhysicalVram((32+y)*80+5)!=0)return 238;
        // Reverse video uses the stock solid-block ANK 87h placeholder.
        out(0x1b);out('*');out(0x1b);out('G');out(0x0f);
        call(0x34,0x24,0x22);out(0x87);out(0x87);
        if(d.textCursor().offset!=4 || d.textByte(0)!=0 || d.textByte(1)!=0x40 ||
           d.textByte(2)!=0 || d.textByte(3)!=0xc0)return 69;
        for(unsigned i=0;i<16;++i)
            if(d.readPhysicalVram(i*80)!=0x7e ||
               d.readPhysicalVram(i*80+1)!=0xbd)return 70;
        // F-BASIC86 may use either placeholder independently of reverse.
        out(0x1b);out('*');out(0x1b);out('G');out(7);
        call(0x34,0x24,0x22);out(0x87);out(' ');
        if(d.textCursor().offset!=4 || d.readPhysicalVram(0)!=0x81 ||
           d.readPhysicalVram(1)!=0x42)return 301;
        // Marker layout: direct placeholders consumed, both cells
        // remain transparent and own the graphics glyph.
        if(d.textByte(0)!=0 || d.textByte(1)!=0x40 ||
           d.textByte(2)!=0 || d.textByte(3)!=0xc0)return 430;
        // A consumed placeholder is no longer protected from overwrite.
        go(0,0);out(' ');
        if(d.readPhysicalVram(0)!=0 || d.readPhysicalVram(1)!=0)return 302;
        out(0x1b);out('*');out(0x1b);out('G');out(0x0f);
        call(0x34,0x24,0x22);out(' ');out(0x87);
        if(d.readPhysicalVram(0)!=0x7e || d.readPhysicalVram(1)!=0xbd)return 303;
        // 40 columns: one logical cell, two adjacent graphics bytes.
        graphicsCall(0x01,{0,40,25,0,0,0,0});out(0x1b);out('G');out(7);
        go(38,1);call(0x34,0x24,0x22);out(0x87);
        go(39,1);call(0x34,0x23,0x46);out(' ');
        for(unsigned y=0;y<16;++y) {
            const auto p=(16+y)*80+76;
            if(d.readPhysicalVram(p)!=0x81 || d.readPhysicalVram(p+1)!=0x42 ||
               d.readPhysicalVram(p+2)!=0x3c || d.readPhysicalVram(p+3)!=0x80)return 304;
        }
        go(38,1);out('X');
        if(d.readPhysicalVram(1280+76)!=0 || d.readPhysicalVram(1280+77)!=0 ||
           d.readPhysicalVram(1280+78)!=0x3c)return 305;
        call(0x37,0xff);go(39,2);out(0x82);out(0xa0);
        consoleParams();
        if(m.displaySharedByte(3)!=0 || m.displaySharedByte(4)!=3 ||
           d.readPhysicalVram(2560+78)!=0x81)return 306;
        go(0,0);out(0xf9);out(0xc0);out(0xf9);out(0xfc);out('Z');
        consoleParams();
        if(d.textByte(0)!=0x80 || d.textByte(2)!=0xfc ||
           d.textByte(4)!='Z' || m.displaySharedByte(3)!=3 ||
           m.displaySharedByte(4)!=0)return 510;
        go(4,0);out(0x80);out(0x40);out(0xfc);out(0x40);
        consoleParams();
        if(m.displaySharedByte(3)!=6 || m.displaySharedByte(4)!=0)return 518;
        call(0x37,0);graphicsCall(0x01,{0,80,25,0,0,0,0});
        // Active plane 1 only: draw and erase must preserve other planes.
        call(0x21,7);go(0,0);call(0x34,0x24,0x22);
        call(0x21,1);go(0,0);call(0x34,0x23,0x46);
        if(d.readPhysicalVram(0)!=0x3c || d.readPhysicalVram(0x10000)!=0x81 ||
           d.readPhysicalVram(0x20000)!=0x81)return 307;
        go(0,0);out('X');
        if(d.readPhysicalVram(0)!=0 || d.readPhysicalVram(0x10000)!=0x81 ||
           d.readPhysicalVram(0x20000)!=0x81)return 308;
        call(0x21,7);call(0x25,0);
        // F-BASIC86 ESC = uses row then column with 20h bias.
        out(0x1b);out('=');out(0x20+12);out(0x20+20);
        consoleParams();
        if(m.displaySharedByte(3)!=20 || m.displaySharedByte(4)!=12)return 309;
        out('H');out('I');out('G');out('H');
        out(0x1b);out('=');out(0x20+12);out(0x20+21);
        out('H');
        consoleParams();
        if(m.displaySharedByte(3)!=22 || m.displaySharedByte(4)!=12 ||
           d.textByte((12*80+21)*2)!='H')return 310;
        // Invalid coordinate consumes both bytes without moving.
        out(0x1b);out('=');out(0x20+25);out(0x20+5);
        consoleParams();
        if(m.displaySharedByte(3)!=22 || m.displaySharedByte(4)!=12)return 311;
        go(7,3);consoleParams();
        if(m.displaySharedByte(3)!=7 || m.displaySharedByte(4)!=3)return 312;
        // Stream-rendered glyphs are still erased by ordinary spaces.
        out(0x1b);out('*');out(0x1b);out('G');out(7);
        call(0x37,0xff);out(0x82);out(0xa0);
        go(0,0);out(' ');
        if(d.readPhysicalVram(0)!=0 || d.readPhysicalVram(1)!=0)return 71;
        call(0x37,0);
        // Stock 6809 boot ROM hands off to IPL after HALT/release
        // without a command, leaving FC80=80. READY must reassert.
        out(0x1b);out('*');
        wait();
        main->writeCpu(0xfd05,0x80);
        main->writeCpu(0xfc80,0x80);
        main->writeCpu(0xfc82,0);
        for(unsigned i=3;i<0x33;++i)main->writeCpu(0xfc80 + i,0);
        main->writeCpu(0xfd05,0);
        wait();
        if(m.displaySharedByte(0)!=0x80)return 37;
        // Command 03 is count-prefixed, not NUL-terminated.
        main->writeCpu(0xfd05,0x80);
        main->writeCpu(0xfc80,0x80);
        main->writeCpu(0xfc81,0);
        main->writeCpu(0xfc82,3);
        main->writeCpu(0xfc83,5);
        const BYTE msg[]={ 'R','O','M',0x0d,'!' };
        for(unsigned i=0;i<5;++i)main->writeCpu(0xfc84 + i,msg[i]);
        main->writeCpu(0xfd05,0);
        wait();
        if(m.displaySharedByte(0)!=0 || d.textByte(0)!='!' ||
           d.textByte(2)!='O' || d.textByte(4)!='M' ||
           d.textCursor().offset!=2)return 38;
        call(0x55);
        if(m.displaySharedByte(0)!=0x46)return 13;
        // SUBOPT-4: synthetic guest upload. Install a routine in
        // the guest interval via the standard 3Fh copy/call stream,
        // keep live state at 9B10, then run representative console,
        // graphics, PF and keyboard commands (with periodic NMI)
        // and call the routine again. Firmware must not clobber
        // the uploaded code, its state, or the canary intervals.
        bus.writeMemory(0x9b10,0);bus.writeMemory(0x9b11,0x55);
        graphicsCall(0x3f,{
            0,0,0,0,0,0,0,0,
            0x91,0x9f,0xa0,0x91,0x00,0,12,
            0x93,0x91,0x00,
            0x90,0,0,0,0,0,0,0,0,0,0,
            0x7c,0x9b,0x10,0xb6,0x9b,0x11,0x8b,0x11,
            0xb7,0x9b,0x11,0x39});
        if(m.displaySharedByte(0)!=0 || bus.readMemory(0x9b10)!=1 ||
           bus.readMemory(0x9b11)!=0x66)return 703;
        // Even the conditional workspace can contain uploaded code
        // during ordinary console, keyboard and periodic NMI activity.
        // Check it only across those operations, not PAINT/editor/GET.
        for(unsigned a=0x92c3;a<0x95e3;++a)bus.writeMemory(a,0x5a);
        out(0x0c);out('G');out(0x0d);
        m.enqueueDisplayKeyCode(0x0041);
        for(unsigned i=0;i<200000;++i)m.executeOne();
        call(0x2d);
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(4)!='A')
            return 705;
        for(unsigned a=0x92c3;a<0x95e3;++a)
            if(bus.readMemory(a)!=0x5a)
                throw std::runtime_error("Console/key activity modified conditional workspace");
        call(0x21,7);call(0x22,0x47);call(0x25,0);
        graphicsCall(0x15,{7,0,0,8,0,8,0,40,0,24,1});
        graphicsCall(0x18,{0,16,0,16,2,1,7});
        graphicsCall(0x2a,{1,3,'x','y','z'});
        graphicsCall(0x2b,{1});
        if(m.displaySharedByte(0)!=0 || m.displaySharedByte(3)!=3 ||
           m.displaySharedByte(4)!='x')return 704;
        graphicsCall(0x3f,{0,0,0,0,0,0,0,0,0x93,0x91,0x00,0x90});
        if(m.displaySharedByte(0)!=0 || bus.readMemory(0x9b10)!=2 ||
           bus.readMemory(0x9b11)!=0x77)return 706;
        for(auto [lo,hi]:guestCanary)
            for(unsigned a=lo;a<hi;++a)
                if(bus.readMemory(a)!=0x5a) {
                    std::cerr<<"SUBOPT-4 guest interval modified: "
                             <<std::hex<<a<<'\n';
                    return 707;
                }
        for(auto [lo,hi]:freed)
            for(unsigned a=lo;a<hi;++a)
                if(bus.readMemory(a)!=0x5a) {
                    std::cerr<<"SUBOPT-4 free scratch modified: "<<std::hex<<a<<'\n';
                    return 700;
                }
        for(unsigned i=0;i<16;++i)
            if(bus.readMemory(0x9e80+i)!=(i&1?0x5a:0xa5))return 701;
        std::cout<<"SUBOPT-5 ordinary stack high-water: "<<(stackTop-lowestS)
                 <<" bytes at S="<<std::hex<<lowestS<<" PC="<<lowestPc
                 <<" command="<<lowestCmd<<std::dec<<'\n';

        // Force a real light-pen FIRQ during deep PAINT recursion,
        // then deliver a clock-drawing NMI inside its handler. Use
        // the hardware vectors and stack depth rather than ROM PCs
        // so harmless code relocation cannot break the test.
        call(0x0f,11);
        graphicsCall(0x40,{1,5,10,2});
        graphicsCall(0x3d,{0x1f,0,12,34,55,0,0,0,0,0,
                            0,0,0,0,0,0,0,0});
        const auto vectorAt=[&](unsigned a) {
            return (unsigned(bus.readMemory(a))<<8)|bus.readMemory(a+1);
        };
        const unsigned firqVector=vectorAt(0xfff6), nmiVector=vectorAt(0xfffc);
        bool penInjected=false, firqEntered=false, nmiInjected=false, nmiEntered=false;
        unsigned foregroundS=stackTop, firqS=stackTop, nmiRequestS=stackTop;
        stackStress=[&](std::uint16_t pc,unsigned sp) {
            if(m.displaySharedByte(2)!=0x18)return;
            auto& sub=m.systemBoard().displayCpu();
            if(!penInjected && stackTop-sp>=72 && !(sub.registers().cc&0x40)) {
                foregroundS=sp;
                bus.setLightPen(false);
                if(!bus.setLightPen(true,79,24))
                    throw std::runtime_error("Could not latch test light pen");
                penInjected=true;
            } else if(penInjected && !firqEntered && pc==firqVector) {
                firqS=sp;
                firqEntered=true;
            } else if(firqEntered && !nmiInjected &&
                      (pc==nmiVector || sp>=foregroundS)) {
                throw std::runtime_error("FIRQ nesting window missed");
            } else if(firqEntered && !nmiInjected && sp<=foregroundS-15 &&
                      sp<firqS) {
                // The pen coordinate routine is now using its local
                // stack frame. Arrange a seconds carry at the NMI.
                bus.writeMemory(0x9ce7,49);
                nmiRequestS=sp;
                sub.advanceNmiTime(20000000);
                nmiInjected=true;
            } else if(nmiInjected && !nmiEntered && pc==nmiVector) {
                if(sp>=nmiRequestS)
                    throw std::runtime_error("NMI did not nest on FIRQ stack");
                nmiEntered=true;
            }
        };
        std::vector<BYTE> stressPixels(640*400,7);
        for(unsigned y=0;y<400;++y) {
            if(!(y&1)) {
                for(unsigned x=0;x<48;++x)stressPixels[y*640+x]=0;
            } else stressPixels[y*640+((y&2)?0:47)]=0;
        }
        paintCase("stack-nested-interrupts",400,stressPixels,0,0,false,7);
        stackStress={};
        if(!penInjected || !firqEntered || !nmiInjected || !nmiEntered)
            throw std::runtime_error("Nested PAINT/FIRQ/NMI test did not exercise all paths");
        const unsigned stressClockOffset=(d.textStartAddress()+
            2*(2*unsigned(bus.readMemory(0x9c3c))+10))&0xfff;
        const std::string stressClockPrefix="12:34:";
        for(unsigned i=0;i<stressClockPrefix.size();++i)
            if(bus.readMemory(0x8000+((stressClockOffset+2*i)&0xfff))!=
               static_cast<BYTE>(stressClockPrefix[i]))
                throw std::runtime_error("Nested interrupt clock was not drawn");
        for(unsigned i=0;i<16;++i)
            if(bus.readMemory(0x9e80+i)!=(i&1?0x5a:0xa5))
                throw std::runtime_error("Nested interrupts damaged stack guard");
        for(auto [lo,hi]:guestCanary)
            for(unsigned a=lo;a<hi;++a)
                if(bus.readMemory(a)!=0x5a)
                    throw std::runtime_error("Nested interrupts damaged guest area");
        std::cout<<"SUBOPT-5 nested interrupt stack high-water: "<<(stackTop-lowestS)
                 <<" bytes at S="<<std::hex<<lowestS<<" PC="<<lowestPc
                 <<" command="<<lowestCmd<<std::dec<<'\n';
        // The realtime section below begins with a full reset.
        m.setSubInstructionObserver({});
        // Exercise the actual realtime worker, not deterministic stepping.
        // READY waiting and the legacy ACK-polling marker must work
        // for both assembled personalities.
        using namespace std::chrono_literals;
        const auto idlePc=d.compatibleIdlePc();
        if(!idlePc)throw std::runtime_error("compatible idle marker missing");
        auto instructions=std::make_shared<std::atomic<unsigned>>(0);
        m.systemBoard().displayCpu().setInstructionObserver(
            [instructions](std::uint16_t){instructions->fetch_add(1,std::memory_order_relaxed);});
        m.setDisplayCpuSpeedMultiplier(0,0);
        m.setDisplayIdleMode(DisplayIdleDetector::Mode::Off);
        m.reset();
        m.startDisplayCpu();
        auto eventually=[&](auto pred) {
            const auto end=std::chrono::steady_clock::now()+2s;
            do {
                if(pred())return true;
                std::this_thread::sleep_for(1ms);
            } while(std::chrono::steady_clock::now()<end);
            return pred();
        };
        auto readyNow=[&]{return main->readCpu(0xfd05)==0;};
        auto readyWaitNow=[&] {
            auto lock=m.lockDisplay();
            return m.systemBoard().displayCpu().readyWaiting();
        };
        auto idleNow=[&] {
            auto lock=m.lockDisplay();
            // AFE0 READY can park the CPU before it reaches the legacy
            // ROM idle marker. Outstanding asynchronous ACKs may still
            // use that marker; accept either real waiting path.
            const auto& sub=m.systemBoard().displayCpu();
            return sub.readyWaiting() || sub.pc()==idlePc;
        };
        auto require=[&](bool ok,const char* reason) {
            if(!ok)throw std::runtime_error(reason);
        };
        require(eventually(readyNow) && eventually(readyWaitNow),"realtime AFE0 READY wait without idle optimization");
        const auto before=instructions->load(std::memory_order_relaxed);
        std::this_thread::sleep_for(100ms);
        const auto executed=instructions->load(std::memory_order_relaxed)-before;
        // Periodic NMI still runs. A busy 2 MHz polling loop would
        // execute tens of thousands of instructions over this interval.
        require(executed<2000,"AFE0 READY wait did not park with idle optimization off");
        auto realtimeCall=[&](BYTE cmd,BYTE arg=0) {
            require(eventually(readyNow),"realtime command pre-READY");
            main->writeCpu(0xfd05,0x80);
            main->writeCpu(0xfc80,0);
            main->writeCpu(0xfc81,0);
            main->writeCpu(0xfc82,cmd);
            main->writeCpu(0xfc83,arg);
            main->writeCpu(0xfc84,0);
            main->writeCpu(0xfd05,0);
            require(eventually(readyNow),"realtime command completion");
        };
        for(unsigned i=0;i<16;++i) {
            require(eventually(readyWaitNow),"AFE0 READY wait before command");
            realtimeCall(0x12,'A');
            require(m.displaySharedByte(0)==0,"realtime character result");
        }
        require(eventually(readyWaitNow),"AFE0 READY wait before empty HALT");
        main->writeCpu(0xfd05,0x80);
        main->writeCpu(0xfc82,0);
        main->writeCpu(0xfd05,0);
        require(eventually(readyNow),"empty HALT release while parked");
        // Recognition must have been consumed before READY even when
        // the first host-time NMI arrives after graphics initialization.
        // Do not discard a leaked P in the test harness.
        realtimeCall(0x2d);
        const auto startupKey=(unsigned(m.displaySharedByte(3))<<8) |
                              m.displaySharedByte(4);
        require(startupKey==0x8000,"unexpected realtime startup key");
        m.enqueueDisplayKeyCode(0x0050);
        std::this_thread::sleep_for(60ms);
        realtimeCall(0x2d);
        require(m.displaySharedByte(3)==0 && m.displaySharedByte(4)==0x50,
                "real P lost after recognition");
        // ACK is not an IRQ and therefore still needs the firmware's
        // opt-in polling hint. Re-enable Auto without resetting the guest.
        m.stopDisplayCpu();
        m.setDisplayIdleMode(DisplayIdleDetector::Mode::Auto);
        m.startDisplayCpu();
        realtimeCall(0x0f,12);
        require(eventually(readyWaitNow),"AFE0 READY wait with keyboard events enabled");
        m.enqueueDisplayKeyCode(0x0043);
        m.enqueueDisplayKeyCode(0x0044);
        auto attention=[&]{return (m.systemBoard().eventStatus()&1)!=0;};
        const bool firstAttention=eventually(attention);
        const auto firstType=main->readCpu(0xfd20);
        const auto firstFlags=main->readCpu(0xfd21);
        const auto firstKey=main->readCpu(0xfd22);
        if(!firstAttention || firstType!=8 || firstFlags!=0 || firstKey!='C') {
            auto lock=m.lockDisplay();
            std::cerr<<"realtime first key event: attention="<<firstAttention
                     <<" type="<<std::hex<<unsigned(firstType)
                     <<" flags="<<unsigned(firstFlags)
                     <<" key="<<unsigned(firstKey)
                     <<" startup="<<startupKey
                     <<" PC="<<m.displayCpuPc()
                     <<" CC="<<unsigned(m.systemBoard().displayCpu().registers().cc)
                     <<" head="<<unsigned(m.displayMemory(0x9c09))
                     <<" tail="<<unsigned(m.displayMemory(0x9c0a))
                     <<" eventbusy="<<unsigned(m.displayMemory(0x9c30))
                     <<" conflags="<<unsigned(m.displayMemory(0x9c2c))
                     <<std::dec<<"\n";
            throw std::runtime_error("realtime first key event");
        }
        std::this_thread::sleep_for(60ms);
        require(main->readCpu(0xfd22)=='C',"realtime event overwritten before ACK");
        require(eventually([&] {auto lock=m.lockDisplay();return m.displayCpuPc()==idlePc;}),
                "legacy idle marker while waiting for ACK");
        (void)main->readCpu(0xfd04);
        main->writeCpu(0xfd04,0);
        require(eventually(attention) && main->readCpu(0xfd22)=='D',
                "realtime second key event after ACK");
        (void)main->readCpu(0xfd04);
        main->writeCpu(0xfd04,0);
        realtimeCall(0x0e,12);
        require(eventually(idleNow),"idle after disabling keyboard events");
        m.pauseDisplayCpu();
        m.resumeDisplayCpu();
        require(eventually(idleNow),"idle after resume");
        realtimeCall(0x12,'Z');
        m.stopDisplayCpu();
        m.systemBoard().displayCpu().setInstructionObserver({});
        // Exercise missing/failed keyboard recognition without a ROM-type
        // switch in production. The test harness drains the hardware's
        // one-shot response immediately after the first AFE0 write, and
        // optionally substitutes a self-test error.
        for(unsigned error:{0xffu,1u,2u,3u}) {
            m.reset();
            for(unsigned i=0;i<100000 && bus.nmiMask();++i)
                m.advanceTimeNanoseconds(1000);
            require(!bus.nmiMask(),"keyboard initialization did not enable NMI");
            bus.processKeyCode();
            require(bus.readMemory(0xafe4)==1 &&
                    bus.readMemory(0xafec)==0 &&
                    bus.readMemory(0xafed)==0x50,
                    "missing hardware recognition response");
            if(error!=0xff) {
                bus.setKeyboardLatches(0,static_cast<BYTE>(0x50+error));
                bus.signalSubFirq(1);
            }
            // Allow graphics initialization to complete and the NMI
            // countdown to start. In the error case READY may be immediate.
            for(unsigned i=0;i<100 && !readyNow() &&
                m.displayMemory(0x9de2)==0;++i)
                m.advanceTimeNanoseconds(10000000);
            if(error==0xff) {
                require(!readyNow() && m.displayMemory(0x9de2)>0,
                        "missing keyboard did not enter timed wait");
                m.advanceTimeNanoseconds(1000000000);
                require(!readyNow(),"keyboard timeout occurred before one second");
                m.advanceTimeNanoseconds(1100000000);
            } else {
                for(unsigned i=0;i<100 && !readyNow();++i)
                    m.advanceTimeNanoseconds(10000000);
            }
            require(readyNow(),"keyboard failure prevented READY");
            for(unsigned offset:{3u,0x13u,0x23u})
                require((m.displaySharedByte(offset)&0x40)!=0 &&
                        m.displaySharedByte(offset+0x0d)==error,
                        "incorrect keyboard failure status");
            call(0x2d);
            require(m.displaySharedByte(3)==0x80 &&
                    m.displaySharedByte(4)==0,"recognition failure leaked a key");
        }
        // A later successful reset must remove stale failure flags/codes.
        m.reset();
        wait();
        for(unsigned offset:{3u,0x13u,0x23u})
            require((m.displaySharedByte(offset)&0x40)==0 &&
                    m.displaySharedByte(offset+0x0d)==0,
                    "stale keyboard failure status after successful reset");
        call(0x2d);
        require(m.displaySharedByte(3)==0x80 && m.displaySharedByte(4)==0,
                "recognition leaked after successful reset");
        std::cout<<"PASS: independent display firmware mailbox, text, scroll and keyboard (including realtime idle and startup recognition)\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 20;
    }
}
