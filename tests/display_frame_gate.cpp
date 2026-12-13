#include "DisplayFrameGate.h"
#include "DisplayGeometry.h"
#include <iostream>

int main() {
    // Shared viewport rules for OpenGL and SDL.
    const auto crt=displayGeometry(960,displayWindowHeight(10.0/7.0,40)-40,10.0/7.0);
    if(crt.x!=1 || crt.y<1 || crt.w!=958 || crt.h!=671)return 22;
    const auto tall=displayGeometry(800,800,10.0/7.0);
    if(tall.w!=798 || tall.h!=559 || tall.x!=1 || tall.y<1)return 23;
    const auto wide=displayGeometry(1600,448,10.0/7.0);
    if(wide.w!=637 || wide.h!=446 || wide.x<1 || wide.y!=1)return 24;
    const auto native=displayGeometry(1500,1000,0);
    if(native.w!=1280 || native.h!=800 || native.x!=110 || native.y!=100)return 25;
    const auto clipped=displayGeometry(320,200,0);
    if(clipped.w!=640 || clipped.h!=400 || clipped.x!=-160 || clipped.y!=-100)return 26;
    const auto custom=displayGeometry(640,480,4.0/3.0);
    // The one-pixel horizontal discrepancy is absorbed by tight fitting.
    if(custom.w!=638 || custom.h!=478 || custom.x!=1 || custom.y!=1)return 27;
    if(displayWindowHeight(10.0/7.0,40)!=728 || displayWindowHeight(0,40)!=656)return 28;
    for(int w:{320,640,960,1280})for(int h:{200,400,672,900}) {
        const auto g=displayGeometry(w,h,10.0/7.0);
        if(g.x<1 || g.y<1 || g.x+g.w>=w || g.y+g.h>=h)return 29;
    }
    // At the exact guest aspect plus a one-pixel outline, no extra
    // padding is required above or below the guest area.
    const auto tight=displayGeometry(642,450,10.0/7.0);
    if(tight.x!=1 || tight.y!=1 || tight.w!=640 || tight.h!=448)return 30;
    // A one/two-pixel mismatch at the requested aspect should not
    // create a visible blank strip on either side.
    for(int extra=0;extra<=2;++extra) {
        const auto g=displayGeometry(642+extra,450,10.0/7.0);
        if(g.x!=1 || g.y!=1 || g.w!=640+extra || g.h!=448)return 31;
        const auto v=displayGeometry(642,450+extra,10.0/7.0);
        if(v.x!=1 || v.y!=1 || v.w!=640 || v.h!=448+extra)return 32;
    }
    const auto letterbox=displayGeometry(650,450,10.0/7.0);
    if(letterbox.w!=640 || letterbox.x!=5)return 33;
    const auto nativeTight=displayGeometry(642,402,0);
    if(nativeTight.x!=1 || nativeTight.y!=1 ||
       nativeTight.w!=640 || nativeTight.h!=400)return 34;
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
