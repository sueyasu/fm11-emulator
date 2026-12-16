#include "CassetteDevice.h"
#include "MachineConfig.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <unistd.h>

namespace {
struct TempDir {
    std::string path;
    TempDir() {char name[]="/tmp/fm11-cmt-XXXXXX";auto* p=mkdtemp(name);if(!p)throw std::runtime_error("mkdtemp");path=p;}
    ~TempDir(){std::error_code ec;std::filesystem::remove_all(path,ec);}
};
void put(const std::string& path,const std::vector<BYTE>& bytes) {
    std::ofstream out(path,std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    if(!out)throw std::runtime_error("write fixture");
}
std::vector<BYTE> get(const std::string& path) {
    std::ifstream in(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),{}};
}
template<class F> bool rejects(F f) {
    try {f();} catch(const std::exception&) {return true;}
    return false;
}
}
int main() {
    using Mode=CassetteDevice::Mode;
    TempDir dir;
    const std::vector<BYTE> fixture={'X','M','7',' ','T','A','P','E',' ','I','M','A','G','E',' ','0',
        0,0,0x80,2,0,1,0x80,0,0x80,3,0,0};
    const std::vector<WORD> words={0,0x8002,1,0x8000,0x8003,0};
    if(CassetteDevice::decode(fixture)!=words || CassetteDevice::encode(words)!=fixture)return 1;
    auto bad=fixture;bad[0]='Y';
    if(!rejects([&]{CassetteDevice::decode(bad);}) ||
       !rejects([&]{CassetteDevice::decode({});}))return 2;
    bad=fixture;bad.pop_back();
    if(!rejects([&]{CassetteDevice::decode(bad);}))return 3;
    const auto source=dir.path+"/source.t77";
    put(source,fixture);
    auto play=CassetteDevice::open(source,Mode::Play);
    if(play.input() || play.motor())return 4;
    play.writeControl(2);
    if(!play.input())return 5;
    play.advanceElapsed(17,1000000);
    if(!play.input() || play.position().remainingNs!=1000)return 6;
    play.stopMotor();
    play.advanceElapsed(100,1000000);
    if(play.input() || play.position().remainingNs!=1000)return 7;
    play.writeControl(3); // output latch does not change playback
    play.advanceElapsed(1,1000000);
    if(play.input())return 8;
    play.advanceElapsed(9,1000000);
    if(!play.input())return 9;
    play.advanceElapsed(UINT64_MAX,1);
    if(play.input() || !play.eof())return 10;
    play.stopMotor();play.flush();play.rewind();
    if(get(source)!=fixture || play.position().index!=1)return 11;
    play.seek({1,4000});play.writeControl(2);
    play.advanceElapsed(3999,1000000000);
    if(!play.input())return 12;
    play.advanceElapsed(1,1000000000);
    if(play.input())return 13;
    play.stopMotor();

    const auto target=dir.path+"/record.t77";
    auto record=CassetteDevice::open(target,Mode::Record);
    record.writeControl(3);
    record.advanceElapsed(20,1000000); // nearest cumulative tick = 2
    record.writeControl(2);
    record.advanceElapsed(25,1000000); // cumulative 45 us = 5 ticks
    record.writeControl(3);
    record.advanceElapsed(33000,100000); // 330 ms, split long run
    record.stopMotor();record.flush();
    const auto saved=CassetteDevice::decode(get(target));
    if(saved!=std::vector<WORD>{0,0x8002,3,0xffff,WORD(0x8000|3900)}) {
        // 330000 us / 9 = 36666.666 -> 36667; 36667-32767=3900
        return 14;
    }
    auto append=CassetteDevice::open(target,Mode::Record);
    append.writeControl(2);append.advanceElapsed(9,1000000);
    append.stopMotor();append.flush();
    auto expected=saved;expected.push_back(0);expected.push_back(1);
    if(CassetteDevice::decode(get(target))!=expected)return 15;
    // Read-only existing image must not be replaced even via rename.
    std::filesystem::permissions(target,std::filesystem::perms::owner_read,
                                 std::filesystem::perm_options::replace);
    if(!rejects([&]{CassetteDevice::open(target,Mode::Record);}))return 16;
    // Failure leaves existing data (and dirty in-memory recording) intact.
    auto failure=CassetteDevice::open(dir.path+"/missing/file.t77",Mode::Record);
    failure.writeControl(2);failure.advanceElapsed(9,1000000);failure.stopMotor();
    if(!rejects([&]{failure.flush();}) || !failure.dirty())return 17;
    std::filesystem::create_directory(dir.path+"/missing");
    failure.flush();
    if(failure.dirty())return 18;
    // Many fractional guest-cycle advances, including a clock-domain change.
    auto fractional=CassetteDevice::open(dir.path+"/fractional.t77",Mode::Record);
    fractional.writeControl(3);
    for(unsigned i=0;i<9;++i)fractional.advanceElapsed(1,3000000);
    for(unsigned i=0;i<36;++i)fractional.advanceElapsed(1,6000000);
    fractional.stopMotor();fractional.flush();
    if(CassetteDevice::decode(get(dir.path+"/fractional.t77"))!=std::vector<WORD>{0,0x8001})return 19;
    if(!rejects([&]{CassetteDevice::open("",Mode::Record);}))return 20;
    MachineConfig cfg;
    cfg.cmtImage=target;cfg.cmtRecord=true;
    const auto config=dir.path+"/fm11.conf";
    {std::ofstream f(config);f<<serializeMachineConfig(cfg);}
    const auto parsed=parseMachineConfigFile(config);
    if(parsed.cmtImage!=target || !parsed.cmtRecord)return 21;
    {std::ofstream f(config);f<<"[cmt]\nmode = record\n";}
    if(!rejects([&]{parseMachineConfigFile(config);}))return 22;
    {std::ofstream f(config);f<<"[cmt]\nmode = unknown\n";}
    if(!rejects([&]{parseMachineConfigFile(config);}))return 23;
    return 0;
}
