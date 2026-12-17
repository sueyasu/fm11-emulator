#include "Six09Core.h"
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
// Use the assembled ROM (including the 6309 variant), not a second
// hand-assembled copy of the routines. The lwasm map locates entry points
// even when other firmware changes shift their addresses.
std::uint16_t symbol(const char* mapPath,const std::string& name) {
    std::ifstream map(mapPath);
    std::string line;
    const auto prefix="Symbol: "+name+" ";
    while(std::getline(map,line)) {
        if(line.rfind(prefix,0)!=0)continue;
        const auto eq=line.find_last_of('=');
        if(eq==std::string::npos)break;
        return static_cast<std::uint16_t>(std::stoul(line.substr(eq+1),nullptr,16));
    }
    throw std::runtime_error("missing ROM map symbol: "+name);
}
struct Bus:fm11::Six09Bus {
    std::array<std::uint8_t,65536> data{};
    std::uint8_t read(std::uint16_t a) override {return data[a];}
    void write(std::uint16_t,std::uint8_t) override {
        // Neither routine writes RAM or modifies the return stack.
        throw std::runtime_error("unexpected write by conversion routine");
    }
};
struct Decoded {
    std::uint16_t d;
    bool jis;
};
// Expected output from the conversion rules, including the ROM's
// byte-width arithmetic for values outside the valid character ranges.
Decoded decode(unsigned lead,unsigned trail) {
    if(lead==0xf9 && trail>=0xc0 && trail<=0xfc) {
        const auto ank=trail<0xe0?trail-0x40:trail;
        return {static_cast<std::uint16_t>(ank*257),false};
    }
    if(lead==0x80 || lead>=0xf0)return {0x2121,true};
    const unsigned group=lead<0xe0?lead-0x81:lead-0xc1;
    unsigned row=(0x21+2*group+(trail>=0x9f))&255;
    const unsigned column=(trail>=0x9f?trail-0x7e:
                          trail-(trail>=0x7f?0x20:0x1f))&255;
    if(row==0x22 && column>=0x42 && column<=0x7f)row=0x75;
    return {static_cast<std::uint16_t>((row<<8)|column),true};
}
std::uint16_t encode(unsigned row,unsigned column) {
    if(row==0x21 && column==0x21)return 0x2020;
    if(row==0x75 && column>=0x42 && column<=0x7f)row=0x22;
    const unsigned index=((row>>1)-(row%2==0))&255;
    unsigned trail=(column+(row%2?0x1f:0x7d))&255;
    if(trail>=0x7f)trail=(trail+1)&255;
    const unsigned lead=(index+(index<0x2f?0x71:0xb1))&255;
    return static_cast<std::uint16_t>((lead<<8)|trail);
}
fm11::Six09Registers run(fm11::Six09Core& core,std::uint16_t entry,
                         unsigned d,unsigned carry,bool native) {
    fm11::Six09Registers r{};
    r.pc=entry;r.s=0x2000;r.u=0x3456;r.x=0x789a;r.y=0xbcde;
    r.dp=0x66;r.cc=static_cast<std::uint8_t>(0x50|carry);
    r.a=static_cast<std::uint8_t>(d>>8);r.b=static_cast<std::uint8_t>(d);
    r.md=native?1:0;r.e=0x5a;r.f=0xa5;r.v=0x1234;
    core.setRegisters(r);
    for(unsigned step=0;step<64;++step) {
        const auto result=core.step();
        if(result.wait!=fm11::Six09Wait::Running || result.interrupt)
            throw std::runtime_error("conversion routine did not run normally");
        if(core.programCounter()!=0x1000)continue;
        const auto out=core.registers();
        if(out.s!=0x2002 || out.x!=r.x || out.y!=r.y || out.u!=r.u ||
           out.dp!=r.dp || (out.cc&0xd0)!=(r.cc&0xd0) ||
           (native && (out.e!=r.e || out.f!=r.f || out.v!=r.v || out.md!=r.md)))
            throw std::runtime_error("conversion clobbered caller state");
        return out;
    }
    throw std::runtime_error("conversion did not return");
}
}

int main(int argc,char** argv) try {
    if(argc!=3 && argc!=4)return 2;
    const bool native=argc==4 && std::string(argv[3])=="6309";
    if(argc==4 && !native)return 2;
    Bus bus;
    std::ifstream rom(argv[1],std::ios::binary);
    rom.read(reinterpret_cast<char*>(bus.data.data()+0xb000),0x5000);
    if(rom.gcount()!=0x5000 || rom.peek()!=std::char_traits<char>::eof())
        throw std::runtime_error("invalid display ROM size");
    const auto decoder=symbol(argv[2],"sj_decode_pair");
    const auto encoder=symbol(argv[2],"sj_encode_jis");
    bus.data[0x2000]=0x10;bus.data[0x2001]=0;
    fm11::Six09Core core(bus,native?fm11::Six09Model::HD6309:fm11::Six09Model::MC6809);
    for(unsigned d=0;d<65536;++d) {
        const auto expected=decode(d>>8,d&255);
        const auto encoded=encode(d>>8,d&255);
        // Initial carry must not affect either output.
        for(unsigned carry:{0u,1u}) {
            const auto actual=run(core,decoder,d,carry,native);
            if(actual.d()!=expected.d || bool(actual.cc&1)!=expected.jis) {
                std::cerr<<"decode mismatch: "<<std::hex<<d<<": "<<actual.d()
                         <<" expected "<<expected.d<<" C="<<expected.jis<<"\n";
                return 3;
            }
            const auto result=run(core,encoder,d,carry,native);
            // Encoder returns D; arithmetic condition codes are unspecified.
            if(result.d()!=encoded) {
                std::cerr<<"encode mismatch: "<<std::hex<<d<<": "<<result.d()
                         <<" expected "<<encoded<<"\n";
                return 4;
            }
        }
    }
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<"\n";
    return 1;
}
