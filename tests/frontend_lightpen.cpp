#include "LightPenInput.h"
#include "Machine.h"
#include <iostream>
#include <memory>
#include <stdexcept>

namespace {
void require(bool ok,const char* message) {
    if(!ok)throw std::runtime_error(message);
}
void expect(std::optional<LightPenCell> cell,unsigned x,unsigned y,const char* message) {
    require(cell && cell->column==x && cell->row==y,message);
}
void geometry() {
    constexpr int menu=28;
    // Native 640x400 guest, 1-pixel border and menu.
    const auto at=[&](int x,int y,unsigned cols=80,unsigned rows=25) {
        return lightPenCellAt(x,y,642,430,642,430,menu,cols,rows);
    };
    expect(at(1,29),0,0,"first cell");
    expect(at(8,44),0,0,"end of first cell");
    expect(at(9,45),1,1,"cell boundary");
    expect(at(640,428),79,24,"last cell");
    require(!at(0,29) && !at(641,29) && !at(1,28) && !at(1,429),
            "outline excluded");
    require(!at(100,10) && !at(-1,100) && !at(100,430),"menu or outside");
    expect(at(16,48,40,20),0,0,"40x20 first cell");
    expect(at(17,49,40,20),1,1,"40x20 cell boundary");
    expect(at(640,428,40,20),39,19,"40x20 last cell");
    require(!at(1,29,0,25) && !at(1,29,80,0) &&
            !at(1,29,162,25) && !at(1,29,80,101),"invalid CRTC geometry");
    require(!lightPenCellAt(0,0,0,0,0,0,0,80,25),"zero drawable");
    require(!lightPenCellAt(0,0,2,2,2,2,0,80,25),"no screen");
    require(!lightPenCellAt(0,0,642,430,642,430,430,80,25),"invalid menu");

    // Same logical and drawable sizes, arbitrary zoom and CRT aspect.
    // Test the centre and edges instead of assuming integral cell sizes.
    for(double scale:{0.5,1.0,1.25,2.0,3.0}) {
        for(double aspect:{0.0,4.0/3.0,16.0/9.0}) {
            const auto g=scaledDisplayGeometry(aspect,scale);
            const int w=g.w+2,h=g.h+2+menu;
            expect(lightPenCellAt(1,menu+1,w,h,w,h,menu,80,25),0,0,"scaled top-left");
            expect(lightPenCellAt(w-2,h-2,w,h,w,h,menu,80,25),79,24,"scaled bottom-right");
            expect(lightPenCellAt(1+g.w/2,menu+1+g.h/2,w,h,w,h,menu,80,25),
                   40,12,"scaled centre");
        }
    }
    // Logical 642x430, 2x drawable. Pixel-centre convention excludes
    // the menu, and counts the drawable's physical outline only once.
    expect(lightPenCellAt(1,29,642,430,1284,860,menu,80,25),0,0,"HiDPI first");
    expect(lightPenCellAt(320,229,642,430,1284,860,menu,80,25),39,12,"HiDPI middle");
    expect(lightPenCellAt(640,428,642,430,1284,860,menu,80,25),79,24,"HiDPI last");
    require(!lightPenCellAt(320,27,642,430,1284,860,menu,80,25),"HiDPI menu");
    // No menu in non-ImGui builds.
    expect(lightPenCellAt(1,1,642,402,642,402,0,80,25),0,0,"no menu");
    // 200-line output is still logically 400 raster lines.
    expect(lightPenCellAt(320,129,642,230,642,230,menu,80,25),39,12,"200-line raster");
    // Non-divisible CRTC sizes: the renderer leaves the remainder blank.
    require(!at(640,428,78,24),"unused text-grid remainder");
}
void gestures() {
    auto machine=std::make_unique<Machine>();
    auto& m=*machine;
    auto& d=m.systemBoard().displaySubsystem();
    d.reset();
    d.writeMemory(0xafee,1);d.writeMemory(0xafef,40);
    d.writeMemory(0xafee,6);d.writeMemory(0xafef,25);
    LightPenInput pen;
    unsigned deliveries=0;
    auto sink=[&](bool down,unsigned col,unsigned row) {
        ++deliveries;
        m.setDisplayPointerLightPen(down,col,row);
    };
    auto at=[](int x,int y) {return lightPenCellAt(x,y,642,430,642,430,28,80,25);};
    // Menu-originated or captured press must never start a gesture
    // by dragging onto the display. Cancellation is idempotent.
    pen.update(true,true,at(100,10),sink);
    pen.update(false,true,at(9,29),sink);
    require(!pen.active() && deliveries==0 && !d.subFirqPending(),"drag from menu");
    pen.update(true,true,at(9,29),sink);
    require(pen.active() && (d.readMemory(0xafe6)&3)==1 &&
            d.crtcRegister(16)==0 && d.crtcRegister(17)==5 &&
            d.readMemory(0xafe4)==0x80,"odd cell press reaches hardware");
    pen.update(false,true,at(17,45),sink);
    require((d.readMemory(0xafe6)&3)==3 && d.crtcRegister(17)==45 &&
            d.readMemory(0xafe4)==0x80,"drag reaches hardware");
    pen.update(false,true,at(17,45),sink);
    require(!d.subFirqPending(),"stationary cell");
    pen.update(false,true,at(642,45),sink);
    require(!pen.active() && !(d.readMemory(0xafe6)&1) &&
            d.crtcRegister(17)==45 && !d.subFirqPending(),"outside releases contact");
    pen.update(false,true,at(17,45),sink);
    require(!pen.active() && !d.subFirqPending(),"drag reentry needs fresh press");
    pen.update(true,true,at(17,45),sink);
    require(d.readMemory(0xafe4)==0x80,"new click");
    pen.cancel(sink); // GUI capture / focus loss / pause / reset / button-up
    pen.cancel(sink);
    require(!pen.active() && !(d.readMemory(0xafe6)&1),"cancel releases contact");
    pen.update(true,true,at(9,29),sink);
    pen.update(false,false,at(9,29),sink);
    require(!pen.active() && !(d.readMemory(0xafe6)&1),"missing button-up recovered");
}
}

int main() {
    try {
        geometry();
        gestures();
        std::cout<<"PASS: light pen viewport, DPI, gesture policy and device input\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
