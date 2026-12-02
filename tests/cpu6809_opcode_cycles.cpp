// Execute every Motorola MC6809 legal opcode once in MC6809 personality.
// Cross-check against the independent Appendix C CSV, not interpreter tables.
// Variable-cycle alternatives are checked separately by focused tests.
#include "Six09TestSupport.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {
struct RamCpu : Cpu6x09 {
    std::array<BYTE,65536> ram{};
    BYTE read(WORD a) override {return ram[a];}
    void write(WORD a,BYTE v) override {ram[a]=v;}
};
unsigned run(unsigned opcode) {
    RamCpu cpu;
    cpu.selectModel(false);
    setReg(cpu,"cc",0);
    cpu.ram[0xfffe]=0x10;cpu.ram[0xffff]=0x00;
    cpu.resetEngine();setReg(cpu,"cc",0);
    setReg(cpu,"x",0x2000);
    setReg(cpu,"y",0x2000);
    setReg(cpu,"u",0x2000);
    setReg(cpu,"s",0x4000);
    unsigned at=0x1000;
    if(opcode>255)cpu.ram[at++]=BYTE(opcode>>8);
    cpu.ram[at++]=BYTE(opcode);
    // Zero-filled operand: indexed codes use 5-bit displacement 0,X
    // (one additional clock), branches take zero displacement, stack
    // masks are zero, and RTI uses E=0.
    if(opcode==0x13 || opcode==0x3c) {
        // The reference counts the whole instruction, not just the
        // prefix before entering the external-event wait state.
        cpu.ram[0xfff8]=0x30;cpu.ram[0xfff9]=0x00;
        auto r=cpu.registers();
        if(opcode==0x13){r.cc=0x10;cpu.setRegisters(r);} // masked IRQ releases SYNC
        cpu.stepEngine();
        unsigned cycles=cpu.lastCycles();
        const auto expectedWait=opcode==0x13?Cpu6x09::WaitState::Sync:Cpu6x09::WaitState::Cwai;
        if(cpu.waitState()!=expectedWait || !cycles)return 0;
        cpu.stepEngine(); // no elapsed time is invented while parked
        if(cpu.lastCycles()!=0)return 0;
        cpu.setInterruptLines(true,false);
        // Board step folds SYNC release and following instruction into
        // one call. Put a two-cycle NOP next and subtract its own cost.
        if(opcode==0x13)cpu.ram[at]=0x12;
        const auto wake=cpu.stepEngine();
        if(cpu.waitState()!=Cpu6x09::WaitState::Running)return 0;
        if(opcode==0x13) {
            if(wake.interrupt || cpu.registers().pc!=0x1002 || wake.cycles<2)return 0;
            return cycles+wake.cycles-2;
        }
        if(wake.interrupt!=0xfff8 || cpu.registers().pc!=0x3000 ||
           cpu.registers().s!=0x4000-12)return 0;
        return cycles+wake.cycles;
    }
    cpu.stepEngine();
    return cpu.lastCycles();
}
bool indexed(unsigned op) {
    return (op>=0x30 && op<=0x33) ||
           (op>=0x60 && op<=0x6f) ||
           (op>=0xa0 && op<=0xaf) ||
           (op>=0xe0 && op<=0xef) ||
           ((op>=0x1000 && op<0x1200) &&
            (((op&0xf0)==0xa0) || ((op&0xf0)==0xe0)));
}
}
int main(int argc,char** argv) {
    if(argc!=2){std::cerr<<"usage: cpu6809_opcode_cycles reference.csv\n";return 2;}
    std::ifstream in(argv[1]);
    if(!in){std::cerr<<"cannot read reference CSV\n";return 2;}
    std::string line;
    unsigned count=0,failed=0,baseCount=0,p10Count=0,p11Count=0;
    while(std::getline(in,line)) {
        if(line.empty() || line[0]=='#' || line=="opcode,base_cycles")continue;
        const auto comma=line.find(',');
        if(comma==std::string::npos){std::cerr<<"malformed row\n";return 2;}
        try {
            const unsigned op=unsigned(std::stoul(line.substr(0,comma),nullptr,16));
            const unsigned base=unsigned(std::stoul(line.substr(comma+1)));
            unsigned expected=base;
            if(indexed(op))expected+=1;
            // With CC=0, the even condition codes are taken and incur
            // one additional clock. LBRN (21h) is always not taken.
            if(op>=0x1021 && op<=0x102f && !(op&1))expected+=1;
            const unsigned got=run(op);
            if(expected!=got) {
                if(failed<30)
                    std::cerr<<"FAIL opcode="<<std::hex<<op<<std::dec
                             <<" expected="<<expected<<" got="<<got<<"\n";
                ++failed;
            }
            ++count;
            if(op<0x100)++baseCount;
            else if(op<0x1100)++p10Count;
            else ++p11Count;
        } catch(const std::exception& e) {
            std::cerr<<"bad reference row: "<<line<<" "<<e.what()<<"\n";
            return 2;
        }
    }
    std::cout<<"MC6809 opcode execution: "<<count
             <<" legal, base="<<baseCount<<", page10="<<p10Count
             <<", page11="<<p11Count<<", failures="<<failed<<"\n";
    return count==268 && baseCount==221 && p10Count==38 &&
           p11Count==9 && failed==0 ? 0 : 1;
}
