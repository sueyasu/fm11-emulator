#include "Six09Core.h"
#include <array>
#include <cstdio>
#include <vector>
using namespace fm11;
struct Ram final:Six09Bus {
    std::array<std::uint8_t,65536> bytes{};
    std::vector<std::uint32_t> trace;
    std::uint8_t read(std::uint16_t a) override{
        trace.push_back((std::uint32_t(a)<<8)|bytes[a]);return bytes[a];
    }
    void write(std::uint16_t a,std::uint8_t v) override{
        trace.push_back(0x1000000u|(std::uint32_t(a)<<8)|v);bytes[a]=v;
    }
    void dummy(std::uint16_t a,bool opcode) override {
        trace.push_back(0x2000000u|(std::uint32_t(a)<<8)|unsigned(opcode));
    }
};
// Compare bus access order, dummy cycles, state and total cycles across
// budget yields. These sequences exercise nested addressing helpers.
static bool continuationTrace(Six09Model model,unsigned md) {
    Ram full,sliced;
    const std::uint8_t code[]={0x86,0x42,0xb7,0x20,0x00,0xa6,0x88,0x01,
        0x6c,0x84,0x34,0x16,0x35,0x16,0x12};
    for(auto* ram:{&full,&sliced}) {
        ram->bytes[0xfffe]=0x10;
        for(unsigned i=0;i<sizeof(code);++i)ram->bytes[0x1000+i]=code[i];
        ram->bytes[0x2001]=0x55;
    }
    Six09Core a(full,model),b(sliced,model);
    auto r=a.registers();r.x=0x2000;r.s=0x4000;r.md=md;
    a.setRegisters(r);b.setRegisters(r);
    for(unsigned i=0;i<7;++i) {
        full.trace.clear();sliced.trace.clear();
        auto x=a.step();unsigned cycles=0;Six09Step y;
        for(unsigned n=0;n<64;++n) {
            y=b.step(1);cycles+=y.cycles;
            if(y.boundary)break;
        }
        const auto p=a.registers(),q=b.registers();
        if(!x.boundary||!y.boundary||x.cycles!=cycles||
           full.trace!=sliced.trace||full.bytes!=sliced.bytes||
           p.pc!=q.pc||p.s!=q.s||p.x!=q.x||p.y!=q.y||
           p.d()!=q.d()||p.cc!=q.cc||p.md!=q.md)return false;
    }
    return true;
}
int main(){
    if(!continuationTrace(Six09Model::MC6809,0) ||
       !continuationTrace(Six09Model::HD6309,0) ||
       !continuationTrace(Six09Model::HD6309,1))return 14;
    for(auto model:{Six09Model::MC6809,Six09Model::HD6309}){
        Ram ram;ram.bytes[0xfffe]=0x10;
        Six09Core cpu(ram,model);
        const std::uint8_t code[]={0x86,0x12,0x8b,0x34,0xb7,0x20,0x00,0x12,0x13,0x12};
        for(unsigned i=0;i<sizeof(code);++i)ram.bytes[0x1000+i]=code[i];
        auto r=cpu.registers();r.s=0x4000;cpu.setRegisters(r);
        auto accessorsMatch=[&] {const auto state=cpu.registers();return cpu.programCounter()==state.pc && cpu.conditionCode()==state.cc;};
        if(!accessorsMatch())return 12;
        auto a=cpu.step();if(!a.boundary||cpu.registers().a!=0x12||a.cycles!=2)return 1;
        a=cpu.step();if(!a.boundary||cpu.registers().a!=0x46||a.cycles!=2)return 2;
        a=cpu.step();
        if(!a.boundary||ram.bytes[0x2000]!=0x46||a.cycles!=5) {
            std::fprintf(stderr,"STA extended: model=%s boundary=%d cycles=%u PC=%04x RAM[2000]=%02x expected=46/5T\n",
                model==Six09Model::MC6809?"6809":"6309",int(a.boundary),a.cycles,
                unsigned(cpu.registers().pc),unsigned(ram.bytes[0x2000]));
            return 3;
        }
        a=cpu.step();if(!a.boundary||a.cycles!=2)return 4;
        a=cpu.step();if(a.wait!=Six09Wait::Sync||!accessorsMatch())return 5;
        if(cpu.step().cycles!=0)return 6;
        cpu.setIrq(true);a=cpu.step();cpu.setIrq(false);
        if(!a.boundary||cpu.registers().pc!=0x1009)return 7;
        a=cpu.step();if(!a.boundary||cpu.registers().pc!=0x100a)return 8;
        // The same store must complete with a small cycle budget too.
        r=cpu.registers();r.pc=0x1200;cpu.setRegisters(r);
        ram.bytes[0x1200]=0xb7;ram.bytes[0x1201]=0x20;ram.bytes[0x1202]=0x01;
        unsigned cycles=0;
        for(unsigned i=0;i<16;++i) {
            a=cpu.step(1);cycles+=a.cycles;
            if(!accessorsMatch())return 13;
            if(a.boundary)break;
        }
        if(!a.boundary||cycles!=5||ram.bytes[0x2001]!=0x46||cpu.registers().pc!=0x1203) {
            std::fprintf(stderr,"sliced STA: boundary=%d cycles=%u PC=%04x RAM=%02x\n",
                int(a.boundary),cycles,unsigned(cpu.registers().pc),unsigned(ram.bytes[0x2001]));
            return 11;
        }
        if(model==Six09Model::HD6309){
            r=cpu.registers();r.pc=0x1100;cpu.setRegisters(r);
            const std::uint8_t ext[]={0x11,0x3d,0x01,0xcd,0x12,0x34,0x56,0x78};
            for(unsigned i=0;i<sizeof(ext);++i)ram.bytes[0x1100+i]=ext[i];
            a=cpu.step();if(!a.boundary||cpu.registers().md!=1)return 9;
            a=cpu.step();if(!a.boundary||cpu.registers().q()!=0x12345678||!accessorsMatch())return 10;
        }
    }
    std::puts("standalone MC6809/HD6309 smoke: PASS");
}
