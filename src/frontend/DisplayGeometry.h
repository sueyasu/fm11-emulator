#pragma once
#include <algorithm>
#include <cmath>

// aspect == 0 preserves the original integer-scaled 640x400 viewport.
// Coordinates are relative to the guest area (excluding the menu).
struct DisplayGeometry {int x,y,w,h;};
constexpr int displayBorder=1;
constexpr int displayMargin=8;
// Client-area height includes the guest, menu reservation and margins.
inline int displayWindowHeight(double aspect,int menuHeight) {
    return (aspect>0?static_cast<int>(std::lround(960/aspect)):600)
        +menuHeight+2*displayMargin;
}
inline DisplayGeometry displayGeometry(int width,int height,double aspect) {
    width=std::max(0,width);height=std::max(0,height);
    int w,h;
    if(aspect>0) {
        // Reserve at least one pixel on all sides for the outline.
        const int innerW=std::max(0,width-2*displayBorder);
        const int innerH=std::max(0,height-2*displayBorder);
        w=std::max(1,std::min(innerW,static_cast<int>(std::lround(innerH*aspect))));
        h=std::max(1,std::min(innerH,static_cast<int>(std::lround(w/aspect))));
        // Absorb rounding and small resize discrepancies rather than
        // leave a one- or two-pixel strip beside the outline. Larger
        // aspect mismatches still use centered letterboxing.
        if(innerW-w<=2 && innerH-h<=2) {
            w=std::max(1,innerW);
            h=std::max(1,innerH);
        }
    } else {
        // Prefer a complete outline whenever an integer-scaled image fits.
        // Keep the original clipped 1:1 fallback for smaller windows.
        const int scale=std::max(1,std::min((width-2*displayBorder)/640,
                                           (height-2*displayBorder)/400));
        w=640*scale;h=400*scale;
    }
    return {(width-w)/2,(height-h)/2,w,h};
}
