#include "Machine.h"
#include "MachineConfig.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace {
void check(bool value,const char* msg){if(!value)throw std::runtime_error(msg);}
struct TempDir {
    std::string path;
    TempDir(){char name[]="/tmp/fm11-bubble-XXXXXX";auto* p=mkdtemp(name);if(!p)throw std::runtime_error("mkdtemp");path=p;}
    ~TempDir(){std::error_code ec;std::filesystem::remove_all(path,ec);}
};
void writeImage(const std::string& path,const std::vector<BYTE>& bytes) {
    std::ofstream out(path,std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    check(bool(out),"write fixture");
}
std::vector<BYTE> readImage(const std::string& path) {
    std::ifstream in(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
template<class Write> void request(Write wr,unsigned page,unsigned count,BYTE cmd) {
    wr(0xfdd4,BYTE(page>>8));wr(0xfdd5,BYTE(page));
    wr(0xfdd6,BYTE(count>>8));wr(0xfdd7,BYTE(count));
    wr(0xfdd1,cmd);
}
void verifyBus(const TempDir& dir) {
    const auto path=dir.path+"/data.bub",ro=dir.path+"/ro.bub";
    std::vector<BYTE> data(BubbleDevice::capacity);
    for(unsigned i=0;i<data.size();++i)data[i]=BYTE(i^(i>>6)^(i>>12));
    writeImage(path,data);writeImage(ro,data);
    check(chmod(ro.c_str(),0444)==0,"readonly fixture");
    auto m=std::make_unique<Machine>();
    auto cpu=std::make_unique<Main6809Board>();auto& b=*cpu;
    m->addBoard(std::move(cpu));
    auto x86=std::make_unique<Main8088Board>();auto& bus=x86->bus();
    m->addBoard(std::move(x86));m->reset();
    auto& ctl=m->systemBoard().bubbleDevice();
    check(b.readCpu(0xfdd2)==0xff && bus.readIo(0xfdd2)==0xff,"absent controller");
    ctl.mount(0,path);ctl.mount(3,ro);
    auto wr=[&](WORD a,BYTE v){b.writeCpu(a,v);};
    auto dma6809=[&](WORD addr,WORD count,BYTE mode) {
        wr(0xfd97,1);wr(0xfd4c,BYTE(addr>>8));wr(0xfd4d,BYTE(addr));
        wr(0xfd4e,BYTE(count>>8));wr(0xfd4f,BYTE(count));wr(0xfd53,mode);
    };
    dma6809(0x2000,128,4);
    request(wr,2046,2,0x41);
    check(b.readCpu(0xfdd2)==0x80 && (b.readCpu(0xfd53)&0x80),"6809 read/terminal count");
    for(unsigned i=0;i<128;++i)check(b.readPhysical(0x12000+i)==data[2046*64+i],"6809 data");
    for(unsigned i=0;i<64;++i)b.writePhysical(0x12100+i,BYTE(255-i));
    dma6809(0x2100,64,5);
    request(wr,2047,1,0x42);
    check(b.readCpu(0xfdd2)==0x80,"6809 write");
    auto result=readImage(path);
    for(unsigned i=0;i<64;++i)check(result[2047*64+i]==BYTE(255-i),"persistent 6809 write");
    check(std::equal(result.begin(),result.begin()+2047*64,data.begin()),"unrelated data changed");
    request(wr,2047,2,0x42);
    check((b.readCpu(0xfdd2)&0x82)==0x82 && readImage(path)==result,"range error modified image");
    dma6809(0x2100,64,5);
    request(wr,3*2048,1,0x42);
    check((b.readCpu(0xfdd2)&2) && !ctl.writable(3) && readImage(ro)==data,"readonly image");
    request(wr,2048,1,0x41);
    check(b.readCpu(0xfdd2)&2,"missing cassette");

    auto out=[&](WORD p,BYTE v){bus.writeIo(p,v);};
    auto dma86=[&](WORD addr,WORD count,BYTE mode) {
        out(0x18,0);out(0x1c,0);out(0x16,BYTE(addr));out(0x16,BYTE(addr>>8));
        out(0x17,BYTE(count-1));out(0x17,BYTE((count-1)>>8));
        out(0x23,2);out(0x1b,mode);out(0x1a,3);
    };
    dma86(0x3000,64,0x47);
    request(out,2047,1,0xc1);
    check(bus.readIo(0xfdd2)==0x80 && (bus.readIo(0x18)&8),"8088 read/TC");
    for(unsigned i=0;i<64;++i)check(bus.readRam(0x23000+i)==BYTE(255-i),"shared cassette data");
    for(unsigned i=0;i<128;++i)bus.writeMemory(0x23100+i,BYTE(i+17));
    dma86(0x3100,128,0x4b);
    request(out,7,2,0x42);
    check(bus.readIo(0xfdd2)==0x80,"8088 write");
    result=readImage(path);
    for(unsigned i=0;i<128;++i)check(result[7*64+i]==BYTE(i+17),"persistent 8088 write");
    dma86(0x3100,32,0x4b);
    request(out,7,1,0x42);
    check((bus.readIo(0xfdd2)&2) && readImage(path)==result,"short DMA modified image");
    out(0xfdd1,0x0f);
    check(bus.readIo(0xfdd2)==0 && ctl.mounted(0),"controller reset");
    m->reset();
    check(ctl.mounted(0) && ctl.mounted(3) && readImage(path)==result,"machine reset media");
    try {ctl.mount(0,dir.path+"/invalid");throw std::logic_error("invalid mount accepted");}
    catch(const std::system_error&){}
    check(ctl.mounted(0),"failed mount ejected media");
    writeImage(dir.path+"/short",{1,2,3});
    try {ctl.mount(0,dir.path+"/short");throw std::logic_error("short mount accepted");}
    catch(const std::invalid_argument&){}
    check(ctl.mounted(0),"short mount disturbed media");
    MachineConfig cfg;
    cfg.dipBootBubble=true;cfg.dipBootDrive=3;cfg.bubbleImages[3]=path;
    auto conf=dir.path+"/config";
    std::ofstream(conf)<<serializeMachineConfig(cfg);
    auto restored=parseMachineConfigFile(conf);
    check(restored.bubbleImages[3]==path && restored.dipBootBubble &&
          (restored.bootDip()&0x13)==0,"configuration round trip");
}
void boot(const TempDir& dir,const std::string& kind,const std::string& rom,const char* display=nullptr) {
    const bool x86=kind=="8088" || kind=="v20";
    check(x86 || kind=="6809" || kind=="6309","invalid CPU type");
    const auto path=dir.path+"/boot.bub";
    std::vector<BYTE> data(BubbleDevice::capacity);
    // IPL writes a marker and loops. The rest of the cassette is ordinary
    // zero-filled media; no proprietary ROM or OS bytes are in the fixture.
    const std::vector<BYTE> code=x86?
        std::vector<BYTE>{0xb8,0,0,0x8e,0xd8,0xb0,0xa5,0xa2,0,0x09,0xeb,0xfe}:
        std::vector<BYTE>{0x86,0xa5,0xb7,0x09,0,0x20,0xfe};
    std::copy(code.begin(),code.end(),data.begin());
    for(unsigned i=128;i<(x86?512u:1024u);++i)data[i]=BYTE(i^0x73);
    writeImage(path,data);
    auto m=std::make_unique<Machine>();
    Main6809Board* b=nullptr;Main8088Bus* bus=nullptr;
    if(x86) {
        auto card=std::make_unique<Main8088Board>(kind=="v20"?CpuType::NECV20:CpuType::I8088);bus=&card->bus();
        bus->loadBootRomFile(rom);m->set8088ClockHz(5000000);m->addBoard(std::move(card));
    } else {
        auto card=std::make_unique<Main6809Board>(kind=="6309"?CpuType::HD6309:CpuType::MC6809);b=card.get();
        b->loadBootRomFile(rom);b->setBootDip(0xec);b->setCpuClockHz(2000000);
        m->addBoard(std::move(card));
    }
    // Only bubble boot enabled; boot cassette 3 (page 6144).
    m->setRamKiB(128);
    m->systemBoard().setBootDip(0xec);
    m->systemBoard().bubbleDevice().mount(3,path);
    if(display) {m->loadDisplayRomFile(display);m->setDisplayCpuClockHz(2000000);}
    m->reset();
    if(!display)m->writeDisplayMemory(0xafe0,1);
    bool wasHalted=false;
    for(unsigned i=0;i<30000000;++i) {
        m->executeOne();
        const bool halted=m->displayHalted();
        if(!display && wasHalted && !halted)m->writeDisplayMemory(0xafe0,1);
        wasHalted=halted;
        m->displaySubsystem().processKeyCode();
        if((x86?bus->readRam(0x900):b->peekCpu(0x900))==0xa5) {
            for(unsigned j=128;j<(x86?512u:1024u);++j)
                check((x86?bus->readRam(0x7c00+j):b->peekCpu(0x400+j))==data[j],"IPL contents");
            return;
        }
    }
    if(b)std::cerr<<"PC="<<std::hex<<b->cpu().pc()<<std::dec<<" ";
    std::cerr<<"status="<<unsigned(m->systemBoard().bubbleDevice().read(2))<<" error="
             <<unsigned(m->systemBoard().bubbleDevice().read(3))<<"\n";
    throw std::runtime_error("bubble boot timeout");
}
}
int main(int argc,char** argv) try {
    TempDir dir;
    if(argc==1)verifyBus(dir);
    else if(argc==3 || argc==4)boot(dir,argv[1],argv[2],argc==4?argv[3]:nullptr);
    else throw std::runtime_error("usage: machine_bubble [6809|6309|8088|v20 boot-rom [display-rom]]");
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
