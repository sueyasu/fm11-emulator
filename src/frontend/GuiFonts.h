#pragma once
#include "imgui.h"
#include "MachineConfig.h"
#include <string>
#include <vector>
namespace fm11 {
struct GuiFontFace {
    std::string label;
    std::string path;
    int index=0;
    bool builtin=false;
    std::string family="auto",style="auto";
};
struct GuiFontChoice {
    FrontendFonts fonts;
    bool save=false;
};
constexpr int minGuiFontPixels=12,maxGuiFontPixels=32;
std::vector<GuiFontFace> listGuiFonts(bool japanese=false);
int findGuiFont(const std::vector<GuiFontFace>& faces,const FrontendFont& font);
FrontendFont guiFontPreference(const GuiFontFace& face,int pixels);
// Empty path means automatic system sans-serif, unless builtin is set.
bool buildGuiFont(ImFontAtlas& atlas,const GuiFontFace& face,float pixels);
// Latin primary face plus Japanese-only glyphs merged at their own size.
// Missing saved faces fall back automatically at startup, not on Apply.
bool buildGuiFonts(ImFontAtlas& atlas,const FrontendFonts& fonts,bool startup=false);
void setupGuiFont(ImGuiIO& io,float pixels);
// Transfer a prebuilt atlas into a context-owned atlas. Only call outside
// a frame, after destroying the renderer's old font texture.
void replaceGuiFont(ImGuiIO& io,ImFontAtlas* atlas);
}
