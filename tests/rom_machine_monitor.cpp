#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "RomFiles.h"
#include <algorithm>
#include <fstream>
#include <filesystem>
#include <stdexcept>
#include <unistd.h>
#include <iostream>
#include <iomanip>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {
// Model the native display mailbox acknowledgment like compatible_rom_boot.
// Keyboard input still travels through the actual main-board IRQ/data latches.
struct Console {
    Machine& machine;
    bool realDisplay=false;
    bool wasHalted=false;
    std::string output;
    bool traceMotor=false, previousMotor=false;
    unsigned motorStarts=0, motorStops=0;
    void step() {
        machine.executeOne();
        if(traceMotor) {
            const bool motor=machine.systemBoard().cassetteMotor();
            if(motor!=previousMotor) {
                if(motor)++motorStarts;
                else ++motorStops;
                previousMotor=motor;
            }
        }
        bool halted=machine.displayHalted();
        if(wasHalted && !halted) {
            const auto cmd=machine.displaySharedByte(2);
            if(cmd==0x12)
                output+=char(machine.displaySharedByte(3));
            else if(cmd==0x03) {
                const unsigned count=machine.displaySharedByte(3);
                for(unsigned i=0;i<count && i<124;++i)
                    output+=char(machine.displaySharedByte(4+i));
            }
            if(!realDisplay)machine.writeDisplayMemory(0xafe0,1);
        }
        wasHalted=halted;
        if(!realDisplay)machine.displaySubsystem().processKeyCode();
    }
    bool until(const std::string& expected,unsigned budget=8000000) {
        for(unsigned i=0;i<budget;++i) {
            step();
            if(output.size()>=expected.size() &&
               output.compare(output.size()-expected.size(),expected.size(),expected)==0)
                return true;
        }
        std::cerr<<"Timeout waiting for "<<expected<<"\nOutput: "<<output<<"\n";
        return false;
    }
    void type(const std::string& line) {
        for(unsigned char c:line)machine.enqueueDisplayKeyCode(c);
        machine.enqueueDisplayKeyCode(13);
    }
    static std::string pos(unsigned row,unsigned col) {
        return {char(0x12),char(col),char(row)};
    }
    bool cursorReady(unsigned row,unsigned col) {
        // Observe completion, not an arbitrary number of main CPU steps.
        for(unsigned i=0;i<200000;++i) {
            if(!(machine.mainFd05Status()&0x80) &&
               (!realDisplay || machine.displaySharedByte(2)==0)) {
                if(realDisplay) {
                    const auto& display=machine.displaySubsystem();
                    const auto expected=(display.textStartAddress()+2*(80*row+col))&0xfff;
                    const auto actual=display.textCursor().offset;
                    if(actual!=expected) {
                        std::cerr<<"Cursor mismatch at "<<row<<":"<<col
                                 <<" expected offset "<<expected<<" got "<<actual<<"\n";
                        dumpOutput();
                        return false;
                    }
                }
                return true;
            }
            step();
        }
        std::cerr<<"Display did not complete cursor command\n";
        dumpOutput();
        return false;
    }
    void dumpOutput() const {
        std::cerr<<"Mailbox output (hex): ";
        const auto first=output.size()>160?output.size()-160:0;
        for(std::size_t i=first;i<output.size();++i)
            std::cerr<<std::hex<<std::setw(2)<<std::setfill('0')
                     <<unsigned(static_cast<unsigned char>(output[i]))<<" ";
        std::cerr<<std::dec<<std::setfill(' ')<<"\n";
    }
    bool key(unsigned code,unsigned row,unsigned col,const std::string& redraw="") {
        output.clear();
        machine.enqueueDisplayKeyCode(code);
        if(!until(pos(row,col)) || !cursorReady(row,col))return false;
        if(!redraw.empty() && output!=redraw+pos(row,col)) {
            std::cerr<<"Unexpected redraw for key "<<code<<"\n";
            dumpOutput();
            return false;
        }
        return true;
    }
    bool screenText(unsigned row,unsigned col,const std::string& expected) {
        if(!realDisplay)return true;
        const auto start=machine.displaySubsystem().textStartAddress();
        for(unsigned i=0;i<expected.size();++i) {
            const auto actual=machine.displayMemory(0x8000+((start+2*(80*row+col+i))&0xfff));
            if(actual!=static_cast<unsigned char>(expected[i])) {
                std::cerr<<"Screen mismatch at "<<row<<":"<<col+i<<" expected "<<expected
                         <<" got byte 0x"<<std::hex<<unsigned(actual)<<std::dec<<"\n";
                std::cerr<<"Actual row: ";
                for(unsigned c=0;c<80;++c) {
                    const auto byte=machine.displayMemory(0x8000+((start+2*(80*row+c))&0xfff));
                    std::cerr<<char(byte>=32 && byte<=126?byte:'.');
                }
                std::cerr<<"\n";
                dumpOutput();
                return false;
            }
        }
        return true;
    }
    bool command(const std::string& line,const std::string& result="") {
        std::cerr<<"Monitor command: "<<line<<"\n";
        output.clear();
        type(line);
        if(!until("> "))return false;
        if(!result.empty() && output.find(result)==std::string::npos) {
            std::cerr<<"Unexpected response to "<<line<<": "<<output<<"\n";
            return false;
        }
        return true;
    }
};

// Independent FM-family FSK stimulus, not generated by the guest.
// Monitor format: magic, BE start/length + sum, 128-byte blocks + sum.
std::vector<WORD> fixture(const std::vector<BYTE>& data,bool corrupt=false,const std::string& label="") {
    std::vector<WORD> out{0};
    auto bit=[&](bool one) {
        const WORD ticks=one?46:23;
        out.push_back(ticks);
        out.push_back(WORD(0x8000|ticks));
    };
    auto byte=[&](BYTE b) {
        bit(false);
        for(unsigned i=0;i<8;++i)bit((b>>i)&1);
        bit(true);bit(true);
    };
    for(unsigned i=0;i<512;++i)bit(true);
    for(BYTE b:{BYTE(1),BYTE(0x3c),BYTE('M'),BYTE(label.empty()?'3':'4')})byte(b);
    BYTE sum=0;
    for(BYTE b:{BYTE(0x22),BYTE(0),BYTE(data.size()>>8),BYTE(data.size())}) {
        byte(b);sum=BYTE(sum+b);
    }
    if(!label.empty())for(unsigned i=0;i<8;++i) {
        const BYTE b=i<label.size()?BYTE(label[i]):BYTE(' ');
        byte(b);sum=BYTE(sum+b);
    }
    byte(sum);
    for(std::size_t pos=0;pos<data.size();) {
        for(unsigned i=0;i<32;++i)bit(true);
        sum=0;
        const auto end=std::min(pos+128,data.size());
        while(pos<end) {byte(data[pos]);sum=BYTE(sum+data[pos++]);}
        byte(BYTE(sum+(corrupt && pos==data.size()?1:0)));
    }
    for(unsigned i=0;i<16;++i)bit(true);
    return out;
}
struct TapeDir {
    std::filesystem::path path;
    TapeDir() {
        char name[]="/tmp/fm11-monitor-cmt-XXXXXX";
        auto* dir=mkdtemp(name);
        if(!dir)throw std::runtime_error("cannot create CMT test directory");
        path=dir;
    }
    ~TapeDir(){std::error_code ec;std::filesystem::remove_all(path,ec);}
};
enum class TapeSuite { All, Basic, Append, Labels, Fixtures };
template<class Read,class Write>
bool exerciseTape(Console& c,bool x86,unsigned base,Read read,Write write,TapeSuite suite) {
    TapeDir dir;
    auto& board=c.machine.systemBoard();
    const auto source=base+0x200, dest=base+0x600;
    std::vector<BYTE> data(130);
    for(unsigned i=0;i<data.size();++i)data[i]=BYTE(i*37+0xa5);
    auto verify=[&](unsigned address,const std::vector<BYTE>& expected) {
        for(unsigned i=0;i<expected.size();++i)
            if(read(address+i)!=expected[i]) {
                std::cerr<<"CMT memory mismatch at "<<std::hex<<address+i<<std::dec<<"\n";
                return false;
            }
        return true;
    };
    auto clear=[&](unsigned address) {
        for(unsigned i=0;i<data.size();++i)write(address+i,0);
    };
    auto command=[&](const std::string& line,const std::string& result) {
        if(!c.command(line,result) || board.cassetteMotor())return false;
        return true;
    };
    if(suite==TapeSuite::All || suite==TapeSuite::Basic) {
        if(!command("SAVE 2281 2200","\r\n?\r\n") ||
           !command("LOAD","CMT ERROR"))return false; // no media
        for(const auto* name:{"monitor.t77","monitor.wav"}) {
            const auto path=(dir.path/name).string();
            for(unsigned i=0;i<data.size();++i)write(source+i,data[i]);
            board.exchangeCassette(path,CassetteDevice::Mode::Auto);
            if(!command("SAVE 2200 2281","CMT OK") ||
               !std::filesystem::exists(path) || std::filesystem::file_size(path)<=44)return false;
            board.seekCassette({});
            clear(source);
            if(!command("LOAD","CMT OK") || !verify(source,data))return false;
            board.seekCassette({});
            clear(dest);
            if(!command("LOAD 2600","CMT OK") || !verify(dest,data))return false;
        }
    }
    if(suite==TapeSuite::All || suite==TapeSuite::Append) {
        // Two sequential recordings: rewind once, then LOAD twice.
        const auto appended=(dir.path/"append.t77").string();
        board.exchangeCassette(appended,CassetteDevice::Mode::Auto);
        for(unsigned i=0;i<data.size();++i)write(source+i,data[i]);
        if(!command("SAVE 2200 2281","CMT OK"))return false;
        auto second=data;
        for(unsigned i=0;i<second.size();++i) {
            second[i]^=0xff;write(source+i,second[i]);
        }
        if(!command("SAVE 2200 2281","CMT OK"))return false;
        board.seekCassette({});
        clear(dest);
        if(!command("LOAD 2600","CMT OK") || !verify(dest,data))return false;
        if(!command("LOAD 2600","CMT OK") || !verify(dest,second))return false;
        board.seekCassette({});
        board.seekCassetteRecord(true);
        if(!command("LOAD 2600","CMT OK") || !verify(dest,second))return false;
        board.seekCassette({});
        for(unsigned i=0;i<data.size();++i)write(source+i,data[i]);
        if(!command("SAVE 2200 220F","CMT OK"))return false;
        board.seekCassette({});
        clear(dest);
        if(!command("LOAD 2600","CMT OK"))return false;
        for(unsigned i=0;i<16;++i)if(read(dest+i)!=data[i])return false;
        board.seekCassetteRecord(true);
        if(!command("LOAD 2600","CMT OK") || !verify(dest,second))return false;
    }
    if(suite==TapeSuite::All || suite==TapeSuite::Labels) {
        auto second=data;
        for(auto& byte:second)byte^=0xff;
        for(const auto* name:{"labels.t77","labels.wav"}) {
            const auto path=(dir.path/name).string();
            board.exchangeCassette(path,CassetteDevice::Mode::Auto);
            if(!command("SAVE 2200 2281 @","\r\n?\r\n") ||
               !command("SAVE 2200 2281 @TOO-LONG9","\r\n?\r\n"))return false;
            for(unsigned i=0;i<data.size();++i)write(source+i,data[i]);
            if(!command("SAVE 2200 2281","CMT OK") ||
               !command("SAVE 2200 2281 @FIRST","CMT OK"))return false;
            for(unsigned i=0;i<data.size();++i)write(source+i,second[i]);
            if(!command("SAVE 2200 2281 @SECOND","CMT OK"))return false;
            board.seekCassette({});
            clear(source);clear(dest);
            if(!command("LOAD 2600 @second","Found FIRST\r\nFound SECOND\r\nCMT OK") ||
               !verify(dest,second) || !verify(source,std::vector<BYTE>(data.size(),0)))return false;
            board.seekCassette({});
            if(!command("LOAD @first","Found FIRST\r\nCMT OK") || !verify(source,data))return false;
            clear(source);
            if(!command("LOAD","Found SECOND\r\nCMT OK") || !verify(source,second))return false;
            board.seekCassette({});
            clear(dest);
            if(!command("LOAD 2600 @MISSING","Found FIRST\r\nFound SECOND\r\nCMT ERROR") ||
               !verify(dest,std::vector<BYTE>(data.size(),0)))return false;
        }
    }
    if(suite==TapeSuite::All || suite==TapeSuite::Fixtures) {
        {
            const auto path=(dir.path/"nominal-m4.t77").string();
            const auto bytes=CassetteDevice::encode(fixture(data,false,"REFERENC"));
            // Exactly eight label bytes: independent named fixture.
            std::ofstream f(path,std::ios::binary);
            f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
            f.close();
            board.exchangeCassette(path,CassetteDevice::Mode::Auto);
            clear(dest);
            if(!command("LOAD 2600 @REFERENC","Found REFERENC\r\nCMT OK") || !verify(dest,data))return false;
        }
        for(bool corrupt:{false,true}) {
            const auto path=(dir.path/(corrupt?"bad.t77":"nominal.t77")).string();
            const auto bytes=CassetteDevice::encode(fixture(data,corrupt,corrupt?"DAMAGED":""));
            std::ofstream f(path,std::ios::binary);
            f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
            f.close();
            if(!f)return false;
            board.exchangeCassette(path,CassetteDevice::Mode::Play);
            clear(dest);
            if(!command("LOAD 2600",corrupt?"Found DAMAGED\r\nCMT ERROR":"CMT OK"))return false;
            if(!corrupt && c.output.find("Found ")!=std::string::npos)return false;
            auto expected=data;
            if(corrupt)expected[128]=expected[129]=0;
            if(!verify(dest,expected))return false;
            if(!corrupt) {
                for(const auto* bad:{x86?"LOAD 0000":"LOAD 1400","LOAD FFFF"}) {
                    board.exchangeCassette(path,CassetteDevice::Mode::Play);
                    if(!command(bad,"CMT ERROR"))return false;
                }
                if(x86) {
                    // 128 KiB RAM mirror must not overwrite the monitor.
                    if(!c.command("S 2100"))return false;
                    board.exchangeCassette(path,CassetteDevice::Mode::Play);
                    if(!command("LOAD 0000","CMT ERROR") || !c.command("S 0100"))return false;
                }
            }
        }
    }
    board.exchangeCassette("",CassetteDevice::Mode::Play);
    return true;
}
// The real display ROM tests primarily verify keyboard delivery, mailbox
// handshakes, cursor state and VRAM. Keep a native CMT round trip on both
// containers to catch integration/timing regressions, but do not repeat the
// long pulse-level matrix from exerciseTape (including timeout/error paths)
// while executing every sub-CPU instruction. The mailbox tests still run the
// complete matrix on all four main CPU personalities.
template<class Read,class Write>
bool exerciseDisplayTape(Console& c,unsigned base,Read read,Write write) {
    TapeDir dir;
    auto& board=c.machine.systemBoard();
    const auto source=base+0x200, dest=base+0x600;
    const std::vector<BYTE> data={0xa5,0x00,0x5a,0xff,0x01,0x80,0x42,0x7e};
    auto command=[&](const std::string& line,const std::string& result="CMT OK") {
        return c.command(line,result) && !board.cassetteMotor();
    };
    for(const auto* name:{"display.t77","display.wav"}) {
        const auto path=(dir.path/name).string();
        board.exchangeCassette(path,CassetteDevice::Mode::Auto);
        // Exercise a skipped named record as well as the matched record
        // with the real display CPU running, including the motor trace.
        for(unsigned i=0;i<data.size();++i)write(source+i,BYTE(data[i]^0xff));
        if(!command("SAVE 2200 2207 @SKIP"))return false;
        for(unsigned i=0;i<data.size();++i)write(source+i,data[i]);
        if(!command("SAVE 2200 2207 @SCREEN") ||
           !std::filesystem::exists(path) ||
           std::filesystem::file_size(path)<=44)return false;
        board.seekCassette({});
        for(unsigned i=0;i<data.size();++i) {
            write(source+i,0);
            write(dest+i,0);
        }
        c.motorStarts=c.motorStops=0;
        c.previousMotor=board.cassetteMotor();
        c.traceMotor=true;
        const bool loaded=command("LOAD 2600 @screen","Found SKIP\r\nFound SCREEN\r\nCMT OK");
        c.traceMotor=false;
        if(!loaded)return false;
        if(c.motorStarts!=1 || c.motorStops!=1) {
            std::cerr<<"Unexpected motor transitions during label search for "<<name
                     <<": "<<c.motorStarts<<" starts, "<<c.motorStops<<" stops\n";
            return false;
        }
        for(unsigned i=0;i<data.size();++i) {
            if(read(dest+i)!=data[i] || read(source+i)!=0) {
                std::cerr<<"Display CMT round trip mismatch for "<<name
                         <<" at byte "<<i<<"\n";
                return false;
            }
        }
    }
    board.exchangeCassette("",CassetteDevice::Mode::Play);
    return true;
}
template<class Read,class Write,class Pc>
bool exercise(Machine& machine,bool x86,bool realDisplay,Read read,Write write,Pc pc,TapeSuite suite) {
    Console console{machine,realDisplay};
    machine.reset();
    if(!realDisplay)machine.writeDisplayMemory(0xafe0,1);
    if(!console.until("FM-11 Machine Monitor"))return false;
    if(!console.until("> "))return false;
    if(!console.command("h","Screen dump/edit"))return false;
    if(x86 && !console.command("s 0100"))return false;
    const unsigned base=x86?0x3000:0x2000;
    if(!console.command("e 2000 a5") || read(base)!=0xa5)return false;
    if(!console.command("E 2001 5a") || read(base+1)!=0x5a)return false;
    if(!console.command("E 2002 41"))return false;
    if(!console.command("E 2003 00"))return false;
    const unsigned hexcol=x86?11:6, asciicol=x86?60:55;
    const std::string prefix=x86?"0100:2000: ":"2000: ";
    console.output.clear();
    console.type("D 2000");
    if(!console.until(Console::pos(2,hexcol)) ||
       console.output.find(prefix+"A5 5A 41 00 ")==std::string::npos ||
       console.output.find("|.ZA.")==std::string::npos ||
       console.output.find(x86?"0100:20F0: ":"20F0: ")==std::string::npos)
        return false;
    if(!console.cursorReady(2,hexcol))return false;
    if(!console.screenText(2,0,prefix+"A5 5A 41 00 ") ||
       !console.screenText(2,asciicol,".ZA.") ||
       !console.screenText(17,0,x86?"0100:20F0: ":"20F0: "))return false;

    // An incomplete hex byte is visible but not written; moving cancels it.
    if(!console.key('F',2,hexcol+1) || read(base)!=0xa5 ||
       !console.screenText(2,hexcol,"F5"))return false;
    if(!console.key(0x0119,2,hexcol+3) || read(base)!=0xa5 ||
       !console.screenText(2,hexcol,"A5"))return false;
    if(!console.key('4',2,hexcol+4) || read(base+1)!=0x5a ||
       !console.key('2',2,hexcol+6,Console::pos(2,hexcol+3)+"42"+Console::pos(2,asciicol+1)+"B") || read(base+1)!=0x42 ||
       !console.screenText(2,hexcol+3,"42") ||
       !console.screenText(2,asciicol+1,"B"))return false;
    if(!console.key(9,2,asciicol+2) ||
       !console.key('x',2,asciicol+3,Console::pos(2,hexcol+6)+"78"+Console::pos(2,asciicol+2)+"x") || read(base+2)!='x' ||
       !console.screenText(2,hexcol+6,"78") ||
       !console.screenText(2,asciicol,".Bx."))return false;
    // Home and arrows; page keys preserve the current byte index.
    if(!console.key(0x0115,2,asciicol) ||
       !console.key(0x0117,3,asciicol) ||
       !console.key(0x0119,3,asciicol+1) ||
       !console.key(0x0137,3,asciicol+1) ||
       !console.screenText(2,0,x86?"0100:2100: ":"2100: ") ||
       !console.key('Z',3,asciicol+2) || read(base+0x111)!='Z' ||
       !console.key(0x0136,3,asciicol+2) ||
       !console.key(0x0116,2,asciicol+2) ||
       !console.key(0x0118,2,asciicol+1))return false;
    console.output.clear();
    machine.enqueueDisplayKeyCode(27);
    if(!console.until("> "))return false;
    // D without an argument resumes both page and cursor.
    console.output.clear();
    console.type("D");
    if(!console.until(Console::pos(2,asciicol+1)) || !console.cursorReady(2,asciicol+1))return false;
    if(!console.key(9,2,hexcol+3) ||
       !console.key('A',2,hexcol+4))return false;
    console.output.clear();
    machine.enqueueDisplayKeyCode(27);
    if(!console.until("> ") || read(base+1)!=0x42)return false;
    // Unaligned start and 16-bit wrap: FFFF, 0000, ..., 00FE.
    // Do not write to the vector or workspace addresses.
    console.output.clear();
    console.type("D FFFF");
    if(!console.until(Console::pos(2,hexcol)) ||
       console.output.find(x86?"0100:000F: ":"000F: ")==std::string::npos ||
       !console.cursorReady(2,hexcol))return false;
    if(!console.key(0x0118,17,hexcol+45) ||
       !console.screenText(2,0,x86?"0100:FEFF: ":"FEFF: ") ||
       !console.key(0x0119,2,hexcol) ||
       !console.screenText(2,0,x86?"0100:FFFF: ":"FFFF: "))return false;
    console.output.clear();
    machine.enqueueDisplayKeyCode(27);
    if(!console.until("> "))return false;
    if(!console.command("E 2000 100","\r\n?\r\n") || read(base)!=0xa5)return false;
    if(!console.command("E 2000 12 xyz","\r\n?\r\n") || read(base)!=0xa5)return false;
    if(!console.command("E 2000 12"+std::string(60,' ')+"xyz","\r\n?\r\n") || read(base)!=0xa5)return false;
    if(!console.command("D 10000","\r\n?\r\n"))return false;
    if(!console.command("E 2000 z\b3c") || read(base)!=0x3c)return false;
    if(x86 && !console.command("S 10000","\r\n?\r\n"))return false;
    if(realDisplay) {
        if(!exerciseDisplayTape(console,base,read,write))return false;
    } else if(!exerciseTape(console,x86,base,read,write,suite))return false;
    if(!console.command(x86?"E 2000 EB":"E 2000 20"))return false;
    if(!console.command("E 2001 FE"))return false;
    console.type("G 2000");
    for(unsigned i=0;i<100000;++i) {
        console.step();
        if(pc()==base) {
            for(unsigned j=0;j<8;++j)console.step();
            if(pc()!=base)return false;
            machine.reset();
            if(!realDisplay)machine.writeDisplayMemory(0xafe0,1);
            Console retry{machine,realDisplay};
            return retry.until("FM-11 Machine Monitor") && retry.until("> ");
        }
    }
    std::cerr<<"GO did not reach "<<std::hex<<base<<"\n";
    return false;
}
}

int main(int argc,char** argv) {
    if(argc<4 || argc>6)return 1;
    // Legacy invocations (architecture plus optional display ROM) still
    // run the complete matrix. CTest selects one CPU and one tape suite.
    bool realDisplay=false;
    TapeSuite suite=TapeSuite::All;
    if(argc==5)realDisplay=true;
    if(argc==6) {
        if(std::string(argv[4])!="--tape")return 1;
        const std::string name=argv[5];
        if(name=="basic")suite=TapeSuite::Basic;
        else if(name=="append")suite=TapeSuite::Append;
        else if(name=="labels")suite=TapeSuite::Labels;
        else if(name=="fixtures")suite=TapeSuite::Fixtures;
        else return 1;
    }
    std::ifstream stream(argv[3],std::ios::binary);
    const std::vector<BYTE> image{std::istreambuf_iterator<char>(stream),{}};
    if(image.size()!=4096)return 2;
    const std::string kind=argv[1];
    if(kind=="6809" || kind=="6309") {
        const auto boot=RomFiles::load<Main6809Board::kBootRomSize>(argv[2]);
        for(auto cpu:{CpuType::MC6809,CpuType::HD6309}) {
            if(suite!=TapeSuite::All && ((kind=="6309")!=(cpu==CpuType::HD6309)))continue;
            if(kind=="6309" && cpu!=CpuType::HD6309)continue;
            std::cerr<<"CPU: "<<(cpu==CpuType::MC6809?"6809":"6309")<<"\n";
            auto machine=std::make_unique<Machine>();
            auto board=std::make_unique<Main6809Board>(cpu);
            auto* card=board.get();
            card->loadBootRom(boot);
            card->setBootDip(0xf7);
            machine->addBoard(std::move(board));
            machine->systemBoard().setBootDip(0xf7);
            machine->systemBoard().romBootCard().install(image);
            machine->setRamKiB(128);
            card->setCpuClockHz(1940000);
            if(realDisplay) {
                card->setCpuClockHz(2000000);
                machine->setDisplayCpuClockHz(2000000);
                machine->loadDisplayRomFile(argv[4]);
            }
            if(!exercise(*machine,false,realDisplay,[&](unsigned a){return card->peekCpu(a);},
                         [&](unsigned a,BYTE v){card->writeCpu(a,v);},
                         [&]{return unsigned(card->cpu().pc());},suite))return 3;
        }
    } else if(kind=="8088" || kind=="v20") {
        const auto boot=RomFiles::load<Main8088Bus::kRomSize>(argv[2]);
        for(auto cpu:{CpuType::I8088,CpuType::NECV20}) {
            if(suite!=TapeSuite::All && ((kind=="v20")!=(cpu==CpuType::NECV20)))continue;
            if(kind=="v20" && cpu!=CpuType::NECV20)continue;
            std::cerr<<"CPU: "<<(cpu==CpuType::I8088?"8088":"V20")<<"\n";
            auto machine=std::make_unique<Machine>();
            auto board=std::make_unique<Main8088Board>(cpu);
            auto* card=board.get();
            card->bus().loadBootRom(boot);
            card->bus().installOptionRom(image);
            machine->addBoard(std::move(board));
            machine->setRamKiB(128);
            machine->systemBoard().setBootDip(0xf7);
            auto& core=static_cast<X86Core&>(card->cpu());
            machine->set8088ClockHz(5000000);
            if(realDisplay) {
                machine->setDisplayCpuClockHz(2000000);
                machine->loadDisplayRomFile(argv[4]);
            }
            if(!exercise(*machine,true,realDisplay,[&](unsigned a){return card->bus().readRam(a);},
                         [&](unsigned a,BYTE v){card->bus().writeMemory(a,v);},
                         [&]{return unsigned(core.pc());},suite) || core.faultReason())return 4;
        }
    } else return 5;
    return 0;
}
