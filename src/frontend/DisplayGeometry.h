#pragma once
#include <algorithm>
#include <cmath>

// aspect == 0 preserves the original integer-scaled 640x400 viewport.
// Coordinates are relative to the guest area (excluding the menu).
struct DisplayGeometry {int x,y,w,h;};
inline DisplayGeometry displayGeometry(int width,int height,double aspect) {
    width=std::max(0,width);height=std::max(0,height);
    int w,h;
    if(aspect>0) {
        w=std::max(1,std::min(width,static_cast<int>(std::lround(height*aspect))));
        h=std::max(1,std::min(height,static_cast<int>(std::lround(w/aspect))));
    } else {
        const int scale=std::max(1,std::min(width/640,height/400));
        w=640*scale;h=400*scale;
    }
    return {(width-w)/2,(height-h)/2,w,h};
}
