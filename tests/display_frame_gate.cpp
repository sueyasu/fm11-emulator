#include "DisplayFrameGate.h"
#include "DisplayGeometry.h"
#include <iostream>

int main() {
    // Window size follows the selected scale; the client has only an outline.
    for(double scale:{0.5,1.0,1.5,2.0,3.0}) {
        for(double aspect:{0.0,10.0/7.0,4.0/3.0}) {
            const auto g=scaledDisplayGeometry(aspect,scale);
            if(g.w!=std::lround(640*scale) ||
               g.h!=std::lround((aspect>0?640/aspect:400)*scale))return 22;
            const auto actual=displayGeometry(g.w+2,g.h+2);
            if(actual.x!=1 || actual.y!=1 || actual.w!=g.w || actual.h!=g.h)return 23;
        }
    }
    const auto crt=scaledDisplayGeometry(10.0/7.0,1);
    if(crt.w!=640 || crt.h!=448)return 24;
    const auto native=scaledDisplayGeometry(0,2);
    if(native.w!=1280 || native.h!=800)return 25;
    if(!displayScaleFits(10.0/7.0,1,30,642,480) ||
        displayScaleFits(10.0/7.0,1,30,641,480) ||
        displayScaleFits(10.0/7.0,1,30,642,479))return 26;
    Machine machine;
    auto& display=machine.systemBoard().displaySubsystem();
    DisplayFrameGate gate;
    auto state=[&](unsigned tick=0,bool high=true,bool paused=false) {
        return DisplayFrameState::capture(machine,high,true,false,false,paused,tick);
    };
    auto changed=[&]() {
        const auto next=state();
        if(!gate.needsFrame(next))return false;
        gate.presented(next);
        return true;
    };
    if(!changed() || gate.needsFrame(state()) || !gate.needsFrame(state(),true))return 1;
    display.writeMemory(0,1);
    if(!changed())return 2;
    display.writeMemory(0,1);
    if(gate.needsFrame(state()))return 3;
    display.writeMemory(0x8000,65);
    if(!changed())return 4;
    display.writeMemory(0x8001,7);
    if(!changed())return 5;
    display.writeMemory(0x8001,7);
    display.writeMemory(0x9000,1);
    display.writeMemory(0x9f80,1);
    if(gate.needsFrame(state()))return 6;
    auto crtc=[&](BYTE reg,BYTE value) {
        display.writeMemory(0xafee,reg);
        display.writeMemory(0xafef,value);
    };
    crtc(1,40);crtc(6,25);crtc(10,0x4e);crtc(11,15);
    if(!changed() || gate.needsFrame(state(15)))return 7;
    if(!gate.needsFrame(state(16)))return 8;
    gate.presented(state(16));
    if(gate.needsFrame(state(31)) || !gate.needsFrame(state(32)))return 9;
    gate.presented(state());
    display.writeMemory(0xafe0,0x20);
    if(!changed())return 10;
    display.writeMemory(0xafe0,0x21);
    if(gate.needsFrame(state()))return 11;
    display.writeMemory(0xafe2,0x4f);
    if(!changed())return 12;
    display.writeMemory(0xafea,1);
    display.writeMemory(0xafeb,0);
    if(!changed())return 13;
    machine.systemBoard().writeIo(0xfd9a,15);
    if(!changed())return 14;
    machine.systemBoard().writeIo(0xfd9a,0xff);
    if(gate.needsFrame(state()))return 15;
    machine.systemBoard().writeIo(0xfda0,0x0d);
    if(!changed())return 16;
    if(!gate.needsFrame(state(0,false)) || !gate.needsFrame(state(0,true,true)))return 17;
    display.reset();
    if(!changed())return 18;
    DisplaySubsystem::AnkRomImage ank{};
    ank[0]=1;display.loadAnkRom(ank);
    if(!changed())return 19;
    // Hidden cursor does not trigger frames on blink boundaries.
    crtc(10,0x20);gate.presented(state());
    if(gate.needsFrame(state(64)))return 20;
    // A later write after key capture remains visible to the next check.
    auto old=state();display.writeMemory(1,2);gate.presented(old);
    if(!gate.needsFrame(state()))return 21;
    std::cout<<"PASS: static frame gate, video writes, palette, cursor and invalidation\n";
    return 0;
}
