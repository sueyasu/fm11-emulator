#pragma once
#include <algorithm>
#include <cmath>

// Logical client size is derived from the chosen scale, not vice versa.
struct DisplayGeometry {int x,y,w,h;};
constexpr int displayBorder=1;
inline DisplayGeometry scaledDisplayGeometry(double aspect,double scale) {
    const int w=static_cast<int>(std::lround(640*scale));
    const int h=static_cast<int>(std::lround((aspect>0?640/aspect:400)*scale));
    return {displayBorder,displayBorder,w,h};
}
// The actual drawable can have a different DPI from the logical window.
// Reserve the outline and menu; no letterbox or aspect snapping is needed.
inline DisplayGeometry displayGeometry(int width,int height) {
    return {displayBorder,displayBorder,std::max(1,width-2*displayBorder),
            std::max(1,height-2*displayBorder)};
}
inline bool displayScaleFits(double aspect,double scale,int menuHeight,int maxW,int maxH) {
    const auto g=scaledDisplayGeometry(aspect,scale);
    return g.w+2*displayBorder<=maxW && g.h+2*displayBorder+menuHeight<=maxH;
}
