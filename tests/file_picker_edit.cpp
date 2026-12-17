// Match the production include order: imgui.h may be included before
// ImGuiFileDialog requests the math operators, then imgui_internal.h follows.
#include "imgui.h"
#include "EditableFileDialog.h"
#include "imgui_internal.h"
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition,const char* message) {
    if(!condition)throw std::runtime_error(message);
}

class TestDialog : public EditableFileDialog {
public:
    ImVec2 filename{},ok{},cancel{},existing{};
    bool editing=false;
protected:
    bool m_Selectable(int row,const char* label,bool selected,ImGuiSelectableFlags flags,
                      const ImVec2& size) override {
        const bool result=EditableFileDialog::m_Selectable(row,label,selected,flags,size);
        if(std::strstr(label,"existing.raw")) {
            const auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();
            existing=ImVec2(lo.x+30,(lo.y+hi.y)/2);
        }
        return result;
    }
    bool m_DrawFooter() override {
        const auto origin=ImGui::GetCursorScreenPos();
        const auto step=ImGui::GetFrameHeightWithSpacing();
        const auto height=ImGui::GetFrameHeight();
        filename=ImVec2(origin.x+200,origin.y+height/2);
        ok=ImVec2(origin.x+10,origin.y+step+height/2);
        const bool result=EditableFileDialog::m_DrawFooter();
        const auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();
        cancel=ImVec2((lo.x+hi.x)/2,(lo.y+hi.y)/2);
        editing=m_FileDialogInternal.fileInputIsActive;
        return result;
    }
};

void run() {
    auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;
    ImFontConfig font;
    font.SizePixels=20.0f;
    io.Fonts->AddFontDefault(&font);
    ImGui::GetStyle().ScaleAllSizes(1.2f);
    unsigned char* pixels=nullptr;
    int width=0,height=0;
    io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
    io.DisplaySize=ImVec2(1024,740);
    struct TempDir {
        std::filesystem::path path=std::filesystem::temp_directory_path()/
            ("fm11-picker-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        TempDir() {std::filesystem::create_directory(path);}
        ~TempDir() {std::error_code ec;std::filesystem::remove_all(path,ec);}
    } temp;
    std::ofstream(temp.path/"existing.raw").put('x');
    TestDialog dialog;
    constexpr auto key="FM11IndependentFilePicker";
    constexpr auto filters="RAW files{.raw,.RAW},All files{.*}";
    auto frame=[&] {
        io.DeltaTime=1.0f/60;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0,0),ImGuiCond_Always);
        ImGui::SetNextWindowSize(io.DisplaySize,ImGuiCond_Always);
        const bool result=dialog.Display(key,ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoCollapse,io.DisplaySize,io.DisplaySize);
        ImGui::Render();
        return result;
    };
    auto idle=[&] {require(!frame(),"dialog closed unexpectedly");};
    auto click=[&](ImVec2 p) {
        io.AddMousePosEvent(p.x,p.y);
        io.AddMouseButtonEvent(0,true);
        idle();
        io.AddMouseButtonEvent(0,false);
        return frame();
    };
    auto keyPress=[&](ImGuiKey k) {
        io.AddKeyEvent(k,true);
        idle();
        io.AddKeyEvent(k,false);
        idle();
    };
    auto open=[&](const std::string& name) {
        IGFD::FileDialogConfig config;
        config.path=temp.path.string();
        config.fileName=name;
        config.countSelectionMax=1;
        dialog.OpenDialog(key,"Printer output",filters,config);
        idle();
        const auto first=dialog.filename;
        idle();
        require(std::abs(first.y-dialog.filename.y)<1,"first-frame footer moved");
        require(dialog.cancel.y<io.DisplaySize.y,"footer clipped");
    };
    auto name=[&] {return dialog.GetCurrentFileName(IGFD_ResultMode_KeepInputFile);};

    open("");
    const auto cancelBefore=dialog.cancel;
    require(!click(dialog.filename) && dialog.editing,"empty name field not editable");
    io.AddInputCharactersUTF8("printer.raw");
    idle();
    require(name()=="printer.raw","new filename not entered");
    require(std::abs(cancelBefore.x-dialog.cancel.x)<1,"Cancel moved when name became valid");
    keyPress(ImGuiKey_End);
    keyPress(ImGuiKey_Backspace);
    io.AddInputCharactersUTF8("w");
    idle();
    require(name()=="printer.raw","filename could not be edited");
    keyPress(ImGuiKey_Enter);
    require(name()=="printer.raw","Enter altered filename");
    require(click(dialog.ok) && dialog.IsOk(),"explicit OK did not confirm");
    require(std::filesystem::path(dialog.GetFilePathName()).filename()=="printer.raw","wrong accepted path");
    dialog.Close();
    idle();

    open("");
    require(dialog.existing.y>0,"existing file not listed");
    require(!click(dialog.existing),"single click closed dialog");
    require(name()=="existing.raw","existing file was not selected");
    io.DisplaySize=ImVec2(850,620);
    idle();
    require(dialog.cancel.y<io.DisplaySize.y,"footer clipped after resize");
    require(!click(dialog.filename) && dialog.editing,"existing name field not editable");
    keyPress(ImGuiKey_Home);
    keyPress(ImGuiKey_Delete);
    io.AddInputCharactersUTF8("E");
    idle();
    require(name()=="Existing.raw","existing filename edit failed");
    require(click(dialog.cancel) && !dialog.IsOk(),"Cancel did not cancel");
    dialog.Close();
    idle();
    open("existing.raw");
    require(name()=="existing.raw","prefilled name lost after reopening");
    require(!click(dialog.filename) && dialog.editing,"prefilled name not editable");
    keyPress(ImGuiKey_End);
    keyPress(ImGuiKey_Backspace);
    require(name()=="existing.ra","prefilled name edit failed");
    require(click(dialog.cancel) && !dialog.IsOk(),"reopened dialog did not cancel");
    dialog.Close();
}
}

int main() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    int result=0;
    try {run();}
    catch(const std::exception& e) {std::cerr<<e.what()<<'\n';result=1;}
    ImGui::DestroyContext();
    return result;
}
