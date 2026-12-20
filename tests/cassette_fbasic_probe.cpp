// Optional diagnostic using an externally supplied, unmodified F-BASIC
// V4.0 D88 image. No proprietary code or tape contents are bundled.
#include "Machine.h"
#include "Main6809Board.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>
#include <unistd.h>

namespace {
struct TempDir {
    std::string path;
    TempDir() {
        char name[]="/tmp/fm11-fbasic-cmt-XXXXXX";
        auto* p=mkdtemp(name);
        if(!p)throw std::runtime_error("mkdtemp failed");
        path=p;
    }
    ~TempDir(){std::error_code ec;std::filesystem::remove_all(path,ec);}
};
std::vector<BYTE> readPayload(const std::string& path) {
    std::ifstream f(path,std::ios::binary|std::ios::ate);
    const auto size=f.tellg();
    if(size<0x2b0 || size>4*1024*1024)throw std::runtime_error("invalid D88 size");
    std::vector<BYTE> image(static_cast<std::size_t>(size));
    f.seekg(0);
    if(!f.read(reinterpret_cast<char*>(image.data()),size))throw std::runtime_error("D88 read failed");
    auto le16=[&](std::size_t p){return unsigned(image.at(p))|(unsigned(image.at(p+1))<<8);};
    auto le32=[&](std::size_t p){return std::size_t(le16(p))|(std::size_t(le16(p+2))<<16);};
    std::vector<BYTE> payload;
    for(unsigned t=0;t<164;++t) {
        std::size_t p=le32(0x20+4*t);
        if(!p)continue;
        if(p<0x2b0 || p>image.size()-16)throw std::runtime_error("bad D88 track offset");
        const auto count=le16(p+4);
        if(!count || count>256)throw std::runtime_error("bad D88 sector count");
        std::vector<std::pair<unsigned,std::vector<BYTE>>> sectors;
        for(unsigned i=0;i<count;++i) {
            if(p>image.size()-16)throw std::runtime_error("truncated D88 sector");
            const auto length=le16(p+14);
            if(!length || length>image.size()-p-16)throw std::runtime_error("bad D88 sector size");
            sectors.emplace_back(image[p+2],std::vector<BYTE>(image.begin()+p+16,image.begin()+p+16+length));
            p+=16+length;
        }
        std::sort(sectors.begin(),sectors.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        for(const auto& sector:sectors) {
            if(sector.second.size()>4*1024*1024-payload.size())
                throw std::runtime_error("D88 payload too large");
            payload.insert(payload.end(),sector.second.begin(),sector.second.end());
        }
        if(payload.size()>=0xfc00-0x4f00)break;
    }
    if(payload.size()<0xfc00-0x4f00)throw std::runtime_error("F-BASIC routine region missing");
    return payload;
}
void probe(const std::vector<BYTE>& payload,CpuType type,const std::string& path) {
    auto m=std::make_unique<Machine>();
    auto cpu=std::make_unique<Main6809Board>(type);
    auto& card=*cpu;
    cpu->setCpuClockHz(1940000);
    m->addBoard(std::move(cpu));
    m->reset();
    // Specific V4.0 L1 disk mapping established in CMT-1; not a general
    // BASIC binary loader. Only used by this bounded local diagnostic.
    for(unsigned address=0xe000;address<0xfc00;++address)
        card.writeCpu(WORD(address),payload.at(address-0x4f00));
    auto& core=dynamic_cast<Cpu6x09&>(card.cpu());
    auto& board=m->systemBoard();
    auto put16=[&](WORD address,WORD value){
        card.writeCpu(address,BYTE(value>>8));card.writeCpu(WORD(address+1),BYTE(value));
    };
    auto call=[&](WORD address,BYTE a=0,WORD y=0) {
        auto r=core.registers();
        r.pc=address;r.s=0x9000;r.dp=0xfd;r.cc=0x50;r.a=a;r.y=y;
        core.setRegisters(r);put16(0x9000,0x6000);
        for(unsigned i=0;i<600000;++i) {
            if(core.programCounter()==0x6000)return core.registers().a;
            m->executeOne();
        }
        throw std::runtime_error("F-BASIC CMT routine did not return");
    };
    put16(0xff3a,424);put16(0xff3c,0x3de0);
    card.writeCpu(0xffa4,0);card.writeCpu(0xff9a,0);
    board.mountCassette(path,CassetteDevice::Mode::Record);
    board.enableCassetteCycleTiming();
    // Realtime policy, with PTM3/cassette advancing by guest cycles.
    m->startRealtimePtm();
    card.writeCpu(0xfd00,2);call(0xf083);
    for(BYTE value:{0xff,0xff,0xff,0x01,0x3c,0xa5,0x00,0x5a,0xff,0xff})
        call(0xf097,value);
    card.writeCpu(0xfd00,0);
    auto receive=[&](const std::string& tape) {
        board.exchangeCassette(tape,CassetteDevice::Mode::Play);
        card.writeCpu(0xfd00,2);
        card.writeCpu(0xfd39,1);card.writeCpu(0xfd38,0);
        card.writeCpu(0xfd39,0);card.writeCpu(0xfd38,2);
        put16(0xfd3e,0x4000);card.writeCpu(0xffc8,0);
        // Initial edge synchronization can consume one leader byte.
        unsigned leader=0;
        BYTE sync=call(0xf169,0,0x4000);
        while(sync==0xff && leader<4) {
            ++leader;
            sync=call(0xf169,0,0x4000);
        }
        if(leader<2 || sync!=1)throw std::runtime_error("F-BASIC CMT leader mismatch");
        for(BYTE expected:{0x3c,0xa5,0x00,0x5a}) {
            const auto actual=call(0xf169,0,0x4000);
            if(actual!=expected)throw std::runtime_error("F-BASIC CMT receive mismatch");
        }
        card.writeCpu(0xfd00,0);
    };
    receive(path);
    // Independent nominal FM-family FSK fixture: not produced by the
    // BASIC output routine or derived from its measured durations.
    std::vector<WORD> pulses{0};
    auto bit=[&](bool one) {
        const WORD ticks=one?46:23;
        pulses.push_back(ticks);pulses.push_back(WORD(0x8000|ticks));
    };
    for(BYTE value:{0xff,0xff,0xff,0x01,0x3c,0xa5,0x00,0x5a,0xff,0xff}) {
        bit(false);
        for(unsigned n=0;n<8;++n)bit((value>>n)&1);
        bit(true);bit(true);
    }
    const auto nominal=path+".nominal.t77";
    {
        const auto encoded=CassetteDevice::encode(pulses);
        std::ofstream out(nominal,std::ios::binary);
        if(!out.write(reinterpret_cast<const char*>(encoded.data()),encoded.size()))
            throw std::runtime_error("cannot write nominal FSK fixture");
    }
    receive(nominal);
    m->stopRealtimePtm();
}
}
int main(int argc,char** argv) {
    try {
        if(argc!=2)throw std::runtime_error("usage: cassette_fbasic_probe <F-BASIC V4.0 L1 D88>");
        const auto payload=readPayload(argv[1]);
        TempDir dir;
        probe(payload,CpuType::MC6809,dir.path+"/6809.t77");
        std::cout<<"MC6809 F-BASIC byte-level round trip and nominal FSK read PASS\n";
        probe(payload,CpuType::HD6309,dir.path+"/6309.t77");
        std::cout<<"HD6309 F-BASIC byte-level round trip and nominal FSK read PASS\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<"\n";return 1;
    }
}
