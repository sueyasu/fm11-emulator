// SPDX-License-Identifier: MIT
// Fixed-workload throughput diagnostic; never used as a timing oracle.
#include "Six09Core.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

using namespace fm11;
using Clock = std::chrono::steady_clock;
struct Work {
    const char* name;
    std::vector<uint8_t> code;
    unsigned loop;
};
const Work workloads[] = {
    {"dispatch",{0x12,0x20,0xfd},2}, // NOP; BRA
    {"register",{0x4c,0x5a,0x8b,0x17,0xc8,0x55,0x20,0xf8},5},
    {"memory",{0xa6,0x84,0x8b,0x01,0xa7,0x84,0x6c,0x01,0x20,0xf6},5},
    {"stack",{0x34,0x16,0x35,0x16,0x20,0xfa},3},
};
struct Ram final : Six09Bus {
    std::array<uint8_t,65536> bytes{};
    uint8_t read(uint16_t a) override {return bytes[a];}
    void write(uint16_t a,uint8_t b) override {bytes[a]=b;}
};
struct Result {double sec; uint64_t cycles; uint32_t checksum,pcSum;};
Result run(const Work& w,int mode,uint64_t count,int snapshot) {
    Ram ram;
    std::copy(w.code.begin(),w.code.end(),ram.bytes.begin()+0x1000);
    ram.bytes[0xfffe]=0x10;
    Six09Core cpu(ram,mode?Six09Model::HD6309:Six09Model::MC6809);
    auto r=cpu.registers();
    r.x=0x2000;r.s=0x4000;r.md=mode==2?1:0;
    cpu.setRegisters(r);
    uint64_t cycles=0;
    uint32_t pcSum=0;
    const auto start=Clock::now();
    for(uint64_t i=0;i<count;++i) {
        const auto s=cpu.step();
        cycles+=s.cycles;
        if(!s.boundary)throw std::runtime_error("unexpected suspension");
        if(snapshot==1)pcSum+=cpu.registers().pc;
        else if(snapshot==2)pcSum+=cpu.programCounter();
    }
    const double sec=std::chrono::duration<double>(Clock::now()-start).count();
    r=cpu.registers();
    if(r.pc!=0x1000||r.s!=0x4000)
        throw std::runtime_error("unexpected final PC/SP");
    return {sec,cycles,uint32_t(r.d()+ram.bytes[0x2000]+ram.bytes[0x2001]),pcSum};
}

int main(int argc,char** argv) try {
    const uint64_t loops=argc>1?std::stoull(argv[1]):10000000;
    const std::string filter=argc>2?argv[2]:"all";
    const std::string modeFilter=argc>3?argv[3]:"all";
    const std::string snapFilter=argc>4?argv[4]:"both";
    const unsigned repeats=argc>5?unsigned(std::stoul(argv[5])):5;
    if(argc>6||!loops||loops>1000000000ULL||!repeats||repeats>100||
       (snapFilter!="both"&&snapFilter!="all"&&snapFilter!="0"&&snapFilter!="1"&&snapFilter!="2"))
        throw std::runtime_error("invalid arguments");
    bool found=false;
    std::puts("mode,workload,pc_snapshot,steps,guest_cycles,median_seconds,"
              "Msteps_per_sec,Mcycles_per_sec,checksum,pc_sum");
    for(int m=0;m<3;++m) {
        const char* mode=m==0?"6809":m==1?"6309E":"6309N";
        if(modeFilter!="all"&&modeFilter!=mode)continue;
        for(const auto& w:workloads) {
            if(filter!="all"&&filter!=w.name)continue;
            found=true;
            const uint64_t n=loops*w.loop;
            for(int snap:{0,1,2}) {
                if(snapFilter=="both" && snap==2)continue;
                if(snapFilter!="both" && snapFilter!="all" && snapFilter!=std::to_string(snap))continue;
                run(w,m,1000*w.loop,snap);
                std::vector<Result> results;
                for(unsigned i=0;i<repeats;++i) {
                    auto r=run(w,m,n,snap);
                    if(!results.empty()&&(r.cycles!=results.front().cycles||
                       r.checksum!=results.front().checksum||
                       r.pcSum!=results.front().pcSum))
                        throw std::runtime_error("non-reproducible guest state");
                    results.push_back(r);
                }
                std::sort(results.begin(),results.end(),[](const auto& a,const auto& b){
                    return a.sec<b.sec;
                });
                const auto r=results[results.size()/2];
                std::printf("%s,%s,%d,%llu,%llu,%.6f,%.3f,%.3f,%u,%u\n",
                    mode,w.name,int(snap),(unsigned long long)n,
                    (unsigned long long)r.cycles,r.sec,n/r.sec/1e6,
                    r.cycles/r.sec/1e6,r.checksum,r.pcSum);
            }
        }
    }
    if(!found)throw std::runtime_error("unknown mode/workload");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\nusage: cpu6x09_benchmark [loops] "
        "[all|dispatch|register|memory|stack] [all|6809|6309E|6309N] "
        "[all|both|0|1|2] [repeats]\n",e.what());
    return 2;
}
