// SingleStepTests Z80 v1: exercise the production instruction adapter on flat RAM.
#include "Z80Core.h"
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using U8=std::uint8_t;
using U16=std::uint16_t;
using U32=std::uint32_t;
U8 u8(std::istream& s) {
    const int b=s.get();
    if(b==std::char_traits<char>::eof()) throw std::runtime_error("truncated stream");
    return U8(b);
}
U16 u16(std::istream& s) { const U16 lo=u8(s); return U16(lo|(U16(u8(s))<<8)); }
U32 u32(std::istream& s) { const U32 lo=u16(s); return lo|(U32(u16(s))<<16); }
struct Access {
    U16 address;
    U8 data;
    U8 kind; // 0 memory read, 1 memory write, 2 port read, 3 port write
};
using State=std::array<U16,19>;
const char* names[]={"PC","SP","AF","BC","DE","HL","IX","IY","I","R",
                     "AF'","BC'","DE'","HL'","WZ","IM","IFF1","IFF2","Q"};
State readState(std::istream& s) {
    State v{};
    for(auto& x:v) x=u16(s);
    return v;
}
struct RamByte { U16 address; U8 data; };
std::vector<RamByte> readRam(std::istream& s) {
    const auto n=u32(s);
    if(n>65536) throw std::runtime_error("invalid RAM count");
    std::vector<RamByte> out;
    for(U32 i=0;i<n;++i) { const auto a=u16(s); out.push_back({a,u8(s)}); }
    return out;
}
std::vector<Access> readAccess(std::istream& s) {
    const auto n=u32(s);
    if(n>262144) throw std::runtime_error("invalid bus count");
    std::vector<Access> out;
    for(U32 i=0;i<n;++i) {
        const auto a=u16(s); const auto d=u8(s); const auto k=u8(s);
        if(k>3) throw std::runtime_error("invalid access kind");
        out.push_back({a,d,k});
    }
    return out;
}
class FlatCpu : public Z80Core {
public:
    std::array<U8,65536> ram{};
    std::vector<Access> actual, ports;
    std::size_t portIndex=0;
    BYTE readMemory(WORD a) override {
        const auto v=ram[a]; actual.push_back({a,v,0}); return v;
    }
    void writeMemory(WORD a,BYTE v) override {
        ram[a]=v; actual.push_back({a,v,1});
    }
    BYTE readPort(WORD a) override {
        const auto v=portIndex<ports.size() && ports[portIndex].kind==2
            ?ports[portIndex].data:U8(0xff);
        ++portIndex; actual.push_back({a,v,2}); return v;
    }
    void writePort(WORD a,BYTE v) override {
        ++portIndex; actual.push_back({a,v,3});
    }
    void load(const State& s) {
        resetCpu();
        auto& r=state();
        r.sp=s[1];r.af=s[2];r.bc=s[3];r.de=s[4];r.hl=s[5];
        r.ix=s[6];r.iy=s[7];r.i=U8(s[8]);r.r=U8(s[9]);
        r.af2=s[10];r.bc2=s[11];r.de2=s[12];r.hl2=s[13];
        r.wz=s[14];r.im=U8(s[15]);r.iff1=s[16]!=0;r.iff2=s[17]!=0;
        setPC(s[0]);
        r.q=U8(s[18]);
    }
    State snapshot() const {
        const auto& r=state();
        // The FM-11 monitor displays the HALT opcode address; the reference
        // reports the following PC. Normalize only this interface convention.
        const U16 pc=U16(instructionPC()+(halted()?1:0));
        return {pc,r.sp,r.af,r.bc,r.de,r.hl,r.ix,r.iy,r.i,r.r,
                r.af2,r.bc2,r.de2,r.hl2,r.wz,r.im,U16(r.iff1),U16(r.iff2),r.q};
    }
};
bool same(const Access& a,const Access& b) {
    return a.address==b.address && a.data==b.data && a.kind==b.kind;
}
struct Counts { unsigned pass=0,fail=0,reg=0,flags=0,ram=0,io=0,time=0,bus=0,q=0; };
void check(std::istream& s,FlatCpu& cpu,unsigned index,Counts& c) {
    const auto initial=readState(s),expected=readState(s);
    const auto ticks=u32(s);
    const auto initialRam=readRam(s),finalRam=readRam(s);
    cpu.ports=readAccess(s);
    const auto expectedBus=readAccess(s);
    cpu.ram.fill(0);
    cpu.actual.clear(); cpu.portIndex=0;
    for(const auto& b:initialRam) cpu.ram[b.address]=b.data;
    cpu.load(initial);
    cpu.executeInstruction();
    const auto got=cpu.snapshot();
    bool reg=false,flags=false,ram=false,io=false,time=false,bus=false,q=false;
    const bool verbose=c.fail<8;
    const auto detail=[&](const char* label,unsigned actual,unsigned wanted) {
        if(verbose) std::cout<<"CASE "<<index<<" "<<label<<" actual=0x"
            <<std::hex<<actual<<" expected=0x"<<wanted<<std::dec<<"\n";
    };
    for(unsigned j=0;j<got.size();++j) {
        if(j==2) {
            if((got[j]^expected[j])&0xff) {
                flags=true; detail("F",got[j]&255,expected[j]&255);
            }
            if((got[j]^expected[j])&0xff00) {
                reg=true; detail("A",got[j]>>8,expected[j]>>8);
            }
        } else if(j==18) {
            if(got[j]!=expected[j]) { q=true; detail("Q",got[j],expected[j]); }
        } else if(got[j]!=expected[j]) {
            reg=true; detail(names[j],got[j],expected[j]);
        }
    }
    // Check all listed final bytes and any unexpected changed write address.
    auto target=initialRam;
    for(const auto& b:finalRam) target.push_back(b);
    std::array<U8,65536> expectedMemory{};
    for(const auto& b:target) expectedMemory[b.address]=b.data;
    for(const auto& b:finalRam) if(cpu.ram[b.address]!=b.data) {
        ram=true; detail("RAM",cpu.ram[b.address],b.data);
    }
    for(const auto& a:cpu.actual) if(a.kind==1 && cpu.ram[a.address]!=expectedMemory[a.address]) {
        ram=true; detail("RAM write",cpu.ram[a.address],expectedMemory[a.address]);
    }
    std::vector<Access> actualPorts;
    for(const auto& a:cpu.actual) if(a.kind>=2) actualPorts.push_back(a);
    if(actualPorts.size()!=cpu.ports.size()) {
        io=true; detail("port count",unsigned(actualPorts.size()),unsigned(cpu.ports.size()));
    } else for(std::size_t j=0;j<actualPorts.size();++j) if(!same(actualPorts[j],cpu.ports[j])) {
        io=true;
        detail("port address",actualPorts[j].address,cpu.ports[j].address);
        detail("port data",actualPorts[j].data,cpu.ports[j].data);
        detail("port direction",actualPorts[j].kind,cpu.ports[j].kind);
    }
    if(cpu.lastCycles()!=ticks) { time=true; detail("T-states",unsigned(cpu.lastCycles()),ticks); }
    if(cpu.actual.size()!=expectedBus.size()) {
        bus=true; detail("bus count",unsigned(cpu.actual.size()),unsigned(expectedBus.size()));
    } else for(std::size_t j=0;j<expectedBus.size();++j) if(!same(cpu.actual[j],expectedBus[j])) {
        bus=true;
        detail("bus address",cpu.actual[j].address,expectedBus[j].address);
        detail("bus data",cpu.actual[j].data,expectedBus[j].data);
        detail("bus kind",cpu.actual[j].kind,expectedBus[j].kind);
        break;
    }
    c.reg+=reg;c.flags+=flags;c.ram+=ram;c.io+=io;c.time+=time;c.bus+=bus;c.q+=q;
    if(reg||flags||ram||io||time||bus||q) ++c.fail; else ++c.pass;
}
}
int main(int argc,char** argv) {
    try {
        if(argc!=2) throw std::runtime_error("usage: fm11-z80-singlestep INPUT.bin");
        std::ifstream s(argv[1],std::ios::binary);
        if(!s) throw std::runtime_error("cannot open stream");
        for(char b:std::string("SSTZ80A2")) if(u8(s)!=U8(b))
            throw std::runtime_error("invalid stream magic");
        const auto n=u32(s);
        if(!n || n>1000000) throw std::runtime_error("invalid case count");
        FlatCpu cpu; Counts c;
        for(U32 i=0;i<n;++i) check(s,cpu,i,c);
        if(s.peek()!=std::char_traits<char>::eof()) throw std::runtime_error("trailing input");
        std::cout<<"TOTAL="<<n<<" PASS="<<c.pass<<" FAIL="<<c.fail
            <<" REG="<<c.reg<<" FLAGS="<<c.flags<<" RAM="<<c.ram
            <<" IO="<<c.io<<" TSTATE="<<c.time<<" BUS="<<c.bus<<" Q="<<c.q<<"\n";
        return c.fail?1:0;
    } catch(const std::exception& e) {
        std::cerr<<"Z80 runner: "<<e.what()<<"\n"; return 2;
    }
}
