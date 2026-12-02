#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>
#include <chrono>
#include <thread>

int main() {
    Machine m;
    auto board=std::make_unique<Main6809Board>(CpuType::MC6809);
    auto* cpu=board.get();
    m.addBoard(std::move(board));
    auto board2=std::make_unique<Main8088Board>(CpuType::I8088);
    auto* x86=board2.get();
    m.addBoard(std::move(board2));
    auto sound=m.systemBoard().beeperDevice();
    auto& sub=m.systemBoard().displaySubsystem();
    m.reset();
    cpu->writeCpu(0xfd3a,4);
    cpu->writeCpu(0xfd3b,0);
    cpu->writeCpu(0xfd03,0x80);
    if(!sound->active(0) || sound->active(1))return 1;
    const int note=static_cast<int>(-17.31*std::log(1024.0)+202.28);
    const double expected=440.0*std::pow(2.0,(note-69)/12.0);
    if(std::abs(sound->frequency(0)-expected)>0.01)return 2;
    std::vector<std::int16_t> samples(48000);
    sound->renderMono(samples.data(),samples.size(),48000);
    if(samples.front()!=0 ||
       std::none_of(samples.begin(),samples.end(),[](auto v){return v<0;}) ||
       std::none_of(samples.begin(),samples.end(),[](auto v){return v>0;}))
        return 3;
    // Soft attack and nonrectangular steady-state waveform. Measure
    // harmonic amplitudes by correlation over a long steady segment.
    if(std::abs(samples[1])>100)return 18;
    double harmonic[3]={};
    for(unsigned h=0;h<3;++h) {
        double re=0,im=0;
        for(unsigned i=4800;i<48000;++i) {
            const double angle=6.283185307179586*expected*(2*h+1)*i/48000;
            re+=samples[i]*std::cos(angle);
            im+=samples[i]*std::sin(angle);
        }
        harmonic[h]=std::hypot(re,im);
    }
    if(harmonic[0]<1 ||
       harmonic[1]/harmonic[0]<0.20 || harmonic[1]/harmonic[0]>0.26 ||
       harmonic[2]/harmonic[0]<0.05 || harmonic[2]/harmonic[0]>0.10)
        return 19;
    m.advanceTimeNanoseconds(1000000000);
    if(!sound->active())return 4; // no automatic cutoff
    cpu->writeCpu(0xfd03,0x41);
    if(sound->active())return 5; // bit 6/0 do not gate FM-11
    x86->bus().writeIo(0xfd03,0x80);
    if(!sound->active(0))return 6;
    cpu->writeCpu(0xfd3a,2);
    cpu->writeCpu(0xfd3b,0);
    (void)sub.peekMemory(0xaff8);
    if(sound->active(1))return 7;
    if(sub.readMemory(0xaff8)!=0 || !sound->active(1))return 8;
    if(sound->frequency(1)<=sound->frequency(0) ||
       sound->frequency(0)!=expected)return 9;
    (void)cpu->readCpu(0xfd03);
    if(!sound->active(0))return 10;
    cpu->writeCpu(0xfd03,0);
    if(sound->active(0) || !sound->active(1))return 11;
    sub.writeMemory(0xaff9,0xff);
    if(sound->active())return 12;
    (void)sub.readMemory(0xaff9);
    if(!sound->active(1))return 13;
    sub.writeMemory(0xaff8,0);
    if(sound->active())return 14;
    cpu->writeCpu(0xfd03,0x80);
    (void)sub.readMemory(0xaff9);
    sub.reset();
    if(!sound->active(0) || sound->active(1))return 15;
    m.reset();
    if(sound->active())return 16;
    sound->renderMono(samples.data(),samples.size(),48000);
    if(std::any_of(samples.begin(),samples.end(),[](auto v){return v!=0;}))
        return 17;
    // Lazy frontend: preserve a pulse that ends before its first audio
    // callback, without keeping the guest-visible gate asserted.
    unsigned notifications=0;
    sound->setAudioObserver([&]{++notifications;});
    sound->setPtmCount(1024);
    sound->gate(0,true);
    if(!sound->audioPending() || notifications!=1)return 20;
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    sound->gate(0,false);
    if(sound->active() || !sound->audioPending() || notifications!=1)return 21;
    sound->renderMono(samples.data(),samples.size(),48000);
    if(std::none_of(samples.begin(),samples.end(),[](auto v){return v!=0;}) ||
       sound->audioPending() || notifications!=2)return 22;
    // A live, already rendered tone is not replayed on gate-off.
    sound->gate(0,true);
    sound->renderMono(samples.data(),512,48000);
    sound->gate(0,false);
    if(sound->audioPending() || notifications!=4)return 23;
    sound->gate(0,true);
    sound->gate(1,true);
    sound->renderMono(samples.data(),512,48000);
    sound->gate(0,false);
    if(!sound->audioPending() || notifications!=5)return 24;
    sound->gate(1,false);
    if(sound->audioPending() || notifications!=6)return 25;
    sound->gate(0,true);
    sound->reset();
    if(sound->audioPending() || sound->active() || notifications!=8)return 26;
    sound->setAudioObserver({});
    return 0;
}
