#pragma once
#include "DisplayGeometry.h"
#include <optional>

struct LightPenCell {
    unsigned column,row;
};

// SDL pointer coordinates are in logical window units, whereas the
// one-pixel screen outline and menu inset are in drawable pixels. Use
// the same viewport as the renderer; no clamping into the guest area.
// The text grid is defined in the common 640x400 logical raster even
// when the graphics layer is rendered at 200 lines.
inline std::optional<LightPenCell> lightPenCellAt(
    int x,int y,int windowW,int windowH,int outputW,int outputH,
    int menuHeight,unsigned columns,unsigned rows) {
    if(windowW<=0 || windowH<=0 || outputW<=0 || outputH<=0 ||
       x<0 || y<0 || x>=windowW || y>=windowH ||
       menuHeight<0 || menuHeight>=windowH ||
       !columns || columns>160 || !rows || rows>100)return {};
    const int menu=displayMenuPixels(menuHeight,windowH,outputH);
    if(outputW<=2*displayBorder || outputH-menu<=2*displayBorder)return {};
    const auto screen=displayGeometry(outputW,outputH-menu);
    // Sample the centre of a logical window pixel, accounting for DPI.
    const double px=(double(x)+0.5)*outputW/windowW-screen.x;
    const double py=(double(y)+0.5)*outputH/windowH-menu-screen.y;
    if(px<0 || py<0 || px>=screen.w || py>=screen.h)return {};
    const unsigned rasterX=static_cast<unsigned>(px*640/screen.w);
    const unsigned rasterY=static_cast<unsigned>(py*400/screen.h);
    const unsigned col=rasterX/(640/columns),row=rasterY/(400/rows);
    if(col>=columns || row>=rows)return {};
    return LightPenCell{col,row};
}

// Only an accepted left-button press can start a pen gesture. Dragging
// into the guest from a menu or another window must not activate it.
// Losing focus, leaving the viewport, GUI capture, pause/reset, or a
// release cancels the gesture until a new press. No SDL dependency so
// the mapping and gesture policy can be tested by a headless CTest.
class LightPenInput {
public:
    bool active() const {return active_;}

    template<class Sink>
    void cancel(Sink&& sink) {
        if(!active_)return;
        active_=false;
        sink(false,0u,0u);
    }

    template<class Sink>
    void update(bool press,bool leftDown,std::optional<LightPenCell> cell,Sink&& sink) {
        if(!leftDown || !cell) {
            cancel(sink);
            return;
        }
        if(!press && !active_)return;
        active_=true;
        sink(true,cell->column,cell->row);
    }
private:
    bool active_=false;
};
