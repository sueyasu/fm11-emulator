#include "GuiFonts.h"
#include "I18n.h"
#include "GuiMessages.h"
#include "imgui_internal.h"
#include <utility>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <memory>
#include <tuple>
#ifdef FM11_HAVE_FONTCONFIG
#include <fontconfig/fontconfig.h>
#endif
namespace {
bool supportedFile(const std::string& path,int index) {
    if(path.empty() || index<0 || index>65535)return false;
    std::ifstream input(path,std::ios::binary);
    unsigned char signature[4]{};
    if(!input.read(reinterpret_cast<char*>(signature),4))return false;
    const std::string tag(reinterpret_cast<const char*>(signature),4);
    return (signature[0]==0 && signature[1]==1 && signature[2]==0 && signature[3]==0)
        || tag=="OTTO" || tag=="ttcf" || tag=="true";
}
#ifdef FM11_HAVE_FONTCONFIG
struct PatternDelete {void operator()(FcPattern* p)const {if(p)FcPatternDestroy(p);}};
using Pattern=std::unique_ptr<FcPattern,PatternDelete>;
struct FontSetDelete {void operator()(FcFontSet* p)const {if(p)FcFontSetDestroy(p);}};
struct ObjectSetDelete {void operator()(FcObjectSet* p)const {if(p)FcObjectSetDestroy(p);}};
std::string property(FcPattern* p,const char* name) {
    FcChar8* value=nullptr;
    if(FcPatternGetString(p,name,0,&value)!=FcResultMatch || !value)return {};
    return reinterpret_cast<const char*>(value);
}
bool latinCoverage(FcPattern* p) {
    FcCharSet* cs=nullptr;
    if(FcPatternGetCharSet(p,FC_CHARSET,0,&cs)!=FcResultMatch || !cs)return false;
    for(unsigned c=32;c<127;++c)if(!FcCharSetHasChar(cs,c))return false;
    return true;
}
fm11::GuiFontFace readFace(FcPattern* p) {
    fm11::GuiFontFace face;
    face.path=property(p,FC_FILE);
    FcPatternGetInteger(p,FC_INDEX,0,&face.index);
    face.family=property(p,FC_FAMILY);
    face.style=property(p,FC_STYLE);
    face.label=face.family;
    if(!face.style.empty())face.label+=" - "+face.style;
    else face.style="auto";
    return face;
}
fm11::GuiFontFace automaticFace(bool japanese=false) {
    if(!FcInit())return {};
    Pattern pattern(FcPatternCreate());
    if(!pattern)return {};
    FcPatternAddString(pattern.get(),FC_FAMILY,reinterpret_cast<const FcChar8*>("sans-serif"));
    FcPatternAddString(pattern.get(),FC_LANG,reinterpret_cast<const FcChar8*>(japanese?"ja":"en"));
    FcPatternAddBool(pattern.get(),FC_SCALABLE,FcTrue);
    FcPatternAddBool(pattern.get(),FC_OUTLINE,FcTrue);
    FcConfigSubstitute(nullptr,pattern.get(),FcMatchPattern);
    FcDefaultSubstitute(pattern.get());
    FcResult result=FcResultNoMatch;
    Pattern match(FcFontMatch(nullptr,pattern.get(),&result));
    if(!match)return {};
    if(japanese) {
        FcCharSet* cs=nullptr;
        if(FcPatternGetCharSet(match.get(),FC_CHARSET,0,&cs)!=FcResultMatch ||
           !cs || !FcCharSetHasChar(cs,0x3042) || !FcCharSetHasChar(cs,0x65e5))
            return {};
    }
    return readFace(match.get());
}
#endif
bool addFile(ImFontAtlas& atlas,const fm11::GuiFontFace& face,float pixels) {
    if(!supportedFile(face.path,face.index))return false;
    ImFontConfig config{};
    config.FontNo=face.index;
    auto* font=atlas.AddFontFromFileTTF(face.path.c_str(),pixels,&config,
                                      atlas.GetGlyphRangesDefault());
    if(!font || !atlas.Build())return false;
    for(unsigned c=32;c<127;++c)
        if(!font->FindGlyphNoFallback(static_cast<ImWchar>(c)))return false;
    return true;
}
}
namespace fm11 {
std::vector<GuiFontFace> listGuiFonts(bool japanese) {
    std::vector<GuiFontFace> result{{fm11::i18n::translate("System default (sans-serif)"),{},0,false,"auto","auto"}};
    if(!japanese)result.push_back({fm11::i18n::translate("Built-in (Dear ImGui)"),{},0,true,"builtin","auto"});
    const auto first=result.size();
#ifdef FM11_HAVE_FONTCONFIG
    if(!FcInit())return result;
    Pattern pattern(FcPatternCreate());
    if(!pattern)return result;
    FcPatternAddBool(pattern.get(),FC_SCALABLE,FcTrue);
    FcPatternAddBool(pattern.get(),FC_OUTLINE,FcTrue);
    std::unique_ptr<FcObjectSet,ObjectSetDelete> objects(FcObjectSetBuild(
        FC_FAMILY,FC_STYLE,FC_FILE,FC_INDEX,FC_CHARSET,FC_LANG,nullptr));
    if(!objects)return result;
    std::unique_ptr<FcFontSet,FontSetDelete> fonts(FcFontList(nullptr,pattern.get(),objects.get()));
    if(!fonts)return result;
    for(int i=0;i<fonts->nfont;++i) {
        auto* p=fonts->fonts[i];
        if(japanese) {
            FcCharSet* cs=nullptr;
            FcLangSet* langs=nullptr;
            if(FcPatternGetCharSet(p,FC_CHARSET,0,&cs)!=FcResultMatch || !cs ||
               !FcCharSetHasChar(cs,0x3042) || !FcCharSetHasChar(cs,0x65e5) ||
               FcPatternGetLangSet(p,FC_LANG,0,&langs)!=FcResultMatch || !langs ||
               FcLangSetHasLang(langs,reinterpret_cast<const FcChar8*>("ja"))==FcLangDifferentLang)
                continue;
        } else if(!latinCoverage(p))continue;
        auto face=readFace(p);
        if(!face.label.empty() && supportedFile(face.path,face.index))
            result.push_back(std::move(face));
    }
    std::sort(result.begin()+first,result.end(),[](const auto& a,const auto& b) {
        return std::tie(a.label,a.path,a.index)<std::tie(b.label,b.path,b.index);
    });
    result.erase(std::unique(result.begin()+first,result.end(),[](const auto& a,const auto& b) {
        return a.label==b.label;
    }),result.end());
#endif
    return result;
}
int findGuiFont(const std::vector<GuiFontFace>& faces,const FrontendFont& font) {
    for(std::size_t i=0;i<faces.size();++i)
        if(faces[i].family==font.family && (font.style=="auto" || faces[i].style==font.style))
            return static_cast<int>(i);
    return 0;
}
FrontendFont guiFontPreference(const GuiFontFace& face,int pixels) {
    return {face.family,face.style,pixels};
}
bool buildGuiFont(ImFontAtlas& atlas,const GuiFontFace& face,float pixels) {
    if(pixels<minGuiFontPixels || pixels>maxGuiFontPixels)return false;
    if(!face.builtin) {
        auto selected=face;
#ifdef FM11_HAVE_FONTCONFIG
        if(selected.path.empty())selected=automaticFace();
#endif
        if(addFile(atlas,selected,pixels))return true;
        atlas.Clear();
        // An explicit choice must not silently turn into another face.
        if(!face.path.empty())return false;
    }
    ImFontConfig config{};
    config.SizePixels=pixels;
    return atlas.AddFontDefault(&config) && atlas.Build();
}
bool buildGuiFonts(ImFontAtlas& atlas,const FrontendFonts& fonts,bool startup) {
    const auto en=listGuiFonts(false);
    const auto ja=listGuiFonts(true);
    const auto enIndex=findGuiFont(en,fonts.english);
    const auto jaIndex=findGuiFont(ja,fonts.japanese);
    if(!startup && ((enIndex==0 && fonts.english.family!="auto") ||
                    (jaIndex==0 && fonts.japanese.family!="auto")))return false;
    if(!buildGuiFont(atlas,en[enIndex],float(fonts.english.size))) {
        atlas.Clear();
        if(!startup || !buildGuiFont(atlas,en.front(),float(fonts.english.size)))return false;
    }
#ifdef FM11_HAVE_FONTCONFIG
    auto selected=ja[jaIndex];
    if(selected.path.empty())selected=automaticFace(true);
    if(!supportedFile(selected.path,selected.index))return startup || jaIndex==0;
    // Exclude Latin glyphs so the English face always owns ASCII.
    // The range buffer must survive Build and future atlas rebuilds.
    static ImVector<ImWchar> japaneseRanges;
    if(japaneseRanges.empty()) {
        const ImWchar* ranges=atlas.GetGlyphRangesJapanese();
        for(;ranges[0];ranges+=2) {
            if(ranges[1]<0x3000)continue;
            japaneseRanges.push_back(static_cast<ImWchar>(std::max(0x3000,int(ranges[0]))));
            japaneseRanges.push_back(ranges[1]);
        }
        // Add all catalog characters, including rare kanji not in ImGui's
        // standard Japanese range. Rebuild below with a persistent range list.
        japaneseRanges.push_back(0);
    }
    static ImVector<ImWchar> catalogRanges;
    if(catalogRanges.empty()) {
        ImFontGlyphRangesBuilder builder;
        builder.AddRanges(japaneseRanges.Data);
        for(const char* msg:fm11::i18n::guiMessages) {
            const char* p=fm11::i18n::catalogMessage(msg);
            while(*p) {
                unsigned int cp=0;
                const int n=ImTextCharFromUtf8(&cp,p,nullptr);
                if(n<=0)break;
                if(cp>=0x3000 && cp<=IM_UNICODE_CODEPOINT_MAX)
                    builder.AddChar(static_cast<ImWchar>(cp));
                p+=n;
            }
        }
        builder.BuildRanges(&catalogRanges);
    }
    ImFontConfig cfg{};
    cfg.MergeMode=true;
    cfg.FontNo=selected.index;
    cfg.DstFont=atlas.Fonts[0];
    cfg.GlyphOffset.y=0;
    auto* merged=atlas.AddFontFromFileTTF(selected.path.c_str(),
        float(fonts.japanese.size),&cfg,catalogRanges.Data);
    if(merged && atlas.Build() && merged->FindGlyphNoFallback(0x3042) &&
       merged->FindGlyphNoFallback(0x65e5)) {
        // Reserve enough vertical space for mixed-size glyphs in ImGui's
        // single merged font. Use the larger line height.
        const float line=float(std::max(fonts.english.size,fonts.japanese.size));
        merged->FontSize=line;
        return true;
    }
    atlas.Clear();
    if(startup || jaIndex==0)return buildGuiFont(atlas,en[enIndex],float(fonts.english.size)) ||
        (atlas.Clear(),buildGuiFont(atlas,en.front(),float(fonts.english.size)));
    return false;
#else
    return true;
#endif
}
void setupGuiFont(ImGuiIO& io,float pixels) {
    GuiFontFace automatic;
    if(!buildGuiFont(*io.Fonts,automatic,pixels)) {
        io.Fonts->Clear();
        ImFontConfig config{};
        config.SizePixels=pixels;
        io.Fonts->AddFontDefault(&config);
    }
    io.FontDefault=io.Fonts->Fonts[0];
}
void replaceGuiFont(ImGuiIO& io,ImFontAtlas* atlas) {
    auto* old=io.Fonts;
    io.Fonts=atlas;
    io.FontDefault=atlas->Fonts[0];
    // Update the context font and shared draw-list data before freeing
    // the previous atlas. No submitted draw data is reused after this.
    ImGui::SetCurrentFont(io.FontDefault);
    IM_DELETE(old);
}
}
