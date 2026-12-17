#pragma once
#ifdef FM11_SETTINGS_GUI
#include "MachineConfig.h"
#include "MainBoard.h"
#include "PendingMachineSettings.h"
#include <SDL.h>
#include "imgui.h"
#include "GuiFonts.h"
#include "I18n.h"
#include "AuxiliaryWindow.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"
#include "FilePickerGui.h"
#include "InstalledResources.h"
#include <filesystem>
#include <iostream>
#include <array>
#include <algorithm>
#include <cstring>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

// Stage 4-A: a separate editor window. Editing or saving does not mutate
// the running Machine. Stage 4-B mounts FDDs live; Stage 4-C applies reset
// dependent changes. The editor is owned and polled by the SDL/UI thread.
class SettingsGui {
public:
    explicit SettingsGui(const MachineConfig& effective,SDL_Window* parent)
        :parent_(parent),original_(effective),edited_(effective),pending_(effective) {
        window_=SDL_CreateWindow(fm11::i18n::translate("FM-11 Emulator - Settings"),
            SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,780,650,
            SDL_WINDOW_HIDDEN|SDL_WINDOW_RESIZABLE|SDL_WINDOW_SKIP_TASKBAR);
        if(!window_)throw std::runtime_error(std::string("settings window: ")+SDL_GetError());
        renderer_=SDL_CreateRenderer(window_,-1,SDL_RENDERER_ACCELERATED);
        if(!renderer_)renderer_=SDL_CreateRenderer(window_,-1,SDL_RENDERER_SOFTWARE);
        if(!renderer_)throw std::runtime_error(std::string("settings renderer: ")+SDL_GetError());
        IMGUI_CHECKVERSION();
        context_=ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        ImGui::StyleColorsLight();
        auto& io=ImGui::GetIO();
        io.IniFilename=nullptr;
        fm11::setupGuiFont(io,19.0f);
        ImGui::GetStyle().ScaleAllSizes(1.2f);
        if(!ImGui_ImplSDL2_InitForSDLRenderer(window_,renderer_))
            throw std::runtime_error("ImGui SDL2 init failed");
        if(!ImGui_ImplSDLRenderer2_Init(renderer_))
            throw std::runtime_error("ImGui SDLRenderer2 init failed");
    }
    ~SettingsGui() {
        if(context_) {
            ImGui::SetCurrentContext(context_);
            ImGui_ImplSDLRenderer2_Shutdown();
            ImGui_ImplSDL2_Shutdown();
            ImGui::DestroyContext(context_);
        }
        if(renderer_)SDL_DestroyRenderer(renderer_);
        if(window_)SDL_DestroyWindow(window_);
    }
    SettingsGui(const SettingsGui&)=delete;
    SettingsGui& operator=(const SettingsGui&)=delete;

    void replaceFont(ImFontAtlas* atlas) {
        ImGui::SetCurrentContext(context_);
        ImGui_ImplSDLRenderer2_DestroyFontsTexture();
        fm11::replaceGuiFont(ImGui::GetIO(),atlas);
    }
    void setFilePicker(FilePickerGui* picker) {filePicker_=picker;}
    struct FddRequest {
        unsigned channel=0,drive=0;
        std::string path;
    };
    void stageFddPath(unsigned channel,unsigned drive,const std::string& path) {
        if(channel>1 || drive>3)return;
        pendingFdd_[channel*4+drive]=FddRequest{channel,drive,path};
    }
    std::optional<std::string> takeFddError() {
        auto error=std::move(fddError_);
        fddError_.reset();
        return error;
    }
    std::array<std::optional<FddRequest>,8> takeFddRequests() {
        auto requests=std::move(pendingFdd_);
        pendingFdd_={};
        return requests;
    }
    void finishFddRequest(const FddRequest& request,const std::string& error) {
        if(!error.empty()) {
            status_=std::string(fm11::i18n::translate("FDD exchange failed: "))+error;
            fddError_=status_;
            std::cerr<<status_<<"\n";
            return;
        }
        auto& slot=(request.channel?edited_.floppy2hd:edited_.floppy2d)[request.drive];
        slot=request.path;
        (request.channel?original_.floppy2hd:original_.floppy2d)[request.drive]=request.path;
        pending_.setMountedFdd(request.channel,request.drive,request.path,edited_);
        status_=std::string(request.path.empty()?fm11::i18n::translate("Ejected"):fm11::i18n::translate("Mounted"))+
            " FDD"+std::to_string(request.drive)+": "+
            (request.path.empty()?fm11::i18n::translate("(empty)"):request.path);
    }
    struct CmtRequest {
        enum class Action { Mount, Eject, Rewind, End, Previous, Next };
        Action action=Action::Mount;
        std::string path;
        bool record=false;
    };
    void stageCmt(CmtRequest request) {pendingCmt_=std::move(request);}
    std::optional<CmtRequest> takeCmtRequest() {
        auto request=std::move(pendingCmt_);
        pendingCmt_.reset();
        return request;
    }
    void finishCmtRequest(const CmtRequest& request,const std::string& error) {
        if(!error.empty()) {
            status_=std::string(fm11::i18n::translate("Cassette operation failed: "))+error;
            cmtError_=status_;
            std::cerr<<status_<<"\n";
            return;
        }
        if(request.action==CmtRequest::Action::Mount ||
           request.action==CmtRequest::Action::Eject) {
            const auto path=request.action==CmtRequest::Action::Eject?std::string{}:request.path;
            const bool record=!path.empty() && request.record;
            original_.cmtImage=path;
            original_.cmtRecord=record;
            original_.cmtReadOnly=false;
            pending_.setMountedCassette(path,record,edited_);
        }
    }
    std::optional<std::string> takeCmtError() {
        auto error=std::move(cmtError_);
        cmtError_.reset();
        return error;
    }
    struct PrinterRequest {
        std::string path; // empty = disconnect
        PrinterDevice::OpenMode mode=PrinterDevice::OpenMode::Append;
    };
    void stagePrinter(PrinterRequest request) {pendingPrinter_=std::move(request);}
    std::optional<PrinterRequest> takePrinterRequest() {
        auto request=std::move(pendingPrinter_);
        pendingPrinter_.reset();
        return request;
    }
    void finishPrinterRequest(const PrinterRequest& request,const std::string& error) {
        if(!error.empty()) {
            status_=std::string(fm11::i18n::translate("Printer operation failed: "))+error;
            printerError_=status_;
            std::cerr<<status_<<"\n";
            return;
        }
        original_.printerOutput=request.path;
        pending_.setPrinterOutput(request.path,edited_);
    }
    std::optional<std::string> takePrinterError() {
        auto error=std::move(printerError_);
        printerError_.reset();
        return error;
    }
    void setPrinterStatus(PrinterDevice::CaptureStatus status,const std::string& path) {
        printerStatus_=status;
        printerPath_=path;
    }
    PrinterDevice::CaptureStatus printerStatus() const {return printerStatus_;}
    const std::string& printerPath() const {return printerPath_;}
    void setCmtStatus(MainBoard::CassetteStatus status) {cmtStatus_=status;}
    MainBoard::CassetteStatus cmtStatus() const {return cmtStatus_;}
    void setDisplayScale(double scale) {
        original_.displayScale=scale;
        pending_.setDisplayScale(scale,edited_);
    }
    void stageHddPath(unsigned drive,const std::string& path) {
        try {
            pending_.stageHdd(path,edited_,drive);
            status_="HDD "+std::to_string(drive)+": "+(path.empty()?
                std::string(fm11::i18n::translate("HDD will be ejected on Reset.")):
                std::string(fm11::i18n::translate("HDD image selected (applies on Reset): "))+path);
        } catch(const std::exception& e) {
            status_=std::string(fm11::i18n::translate("Apply failed: "))+e.what();
            resetError_=status_;
        }
    }
    void stageBubblePath(unsigned slot,const std::string& path) {
        try {
            pending_.stageBubble(path,edited_,slot);
            status_=fm11::i18n::translate("Bubble memory changes take effect on Reset.");
        } catch(const std::exception& e) {
            status_=std::string(fm11::i18n::translate("Apply failed: "))+e.what();
            resetError_=status_;
        }
    }
    void ejectFdd(unsigned channel,unsigned drive) {
        stageFddPath(channel,drive,{});
    }
    // Three independent states: edited (form), applied (next Reset),
    // and the actually running Machine. Apply never touches guest workers.
    void applySettings() {
        try {
            pending_.apply(edited_);
            status_=fm11::i18n::translate("Applied to next Reset; running machine is unchanged.");
            hideEditor(false);
        } catch(const std::exception& e) {
            status_=std::string(fm11::i18n::translate("Apply failed: "))+e.what();
            resetError_=status_;
        }
    }
    const MachineConfig& applied() const {return pending_.applied();}
    bool hasPendingApply() const {return pending_.hasPendingReset();}
    void requestReset() {resetRequested_=true;}
    bool takeResetRequest() {
        const bool requested=resetRequested_;
        resetRequested_=false;
        return requested;
    }
    std::optional<std::string> takeResetError() {
        auto result=std::move(resetError_);
        resetError_.reset();
        return result;
    }
    void resetResult(const std::string& error,bool applied) {
        if(!error.empty()) {
            status_=std::string(fm11::i18n::translate("Reset failed: "))+error;
            resetError_=status_;
            std::cerr<<status_<<"\\n";
            return;
        }
        pending_.resetSucceeded(applied);
        status_=applied?fm11::i18n::translate("Reset completed with the applied settings"):
                        fm11::i18n::translate("Reset completed with the current hardware settings");
    }
    bool visible() const {return visible_;}
    void toggle() {
        if(visible_) {
            hideEditor(true);
        } else {
            // Reopen from the last successfully applied configuration.
            // Edits from a previous cancelled session must not reappear.
            pending_.discardEdits(edited_);
            visible_=true;
            SDL_SetWindowTitle(window_,fm11::i18n::translate("FM-11 Emulator - Settings"));
            showAuxiliaryWindow(window_,parent_);
        }
    }
    // True means the event belongs to this window and must not be forwarded
    // to the emulated keyboard or guest input queue.
    bool processEvent(const SDL_Event& event) {
        Uint32 id=0;
        switch(event.type) {
        case SDL_WINDOWEVENT:id=event.window.windowID;break;
        case SDL_KEYDOWN:case SDL_KEYUP:id=event.key.windowID;break;
        case SDL_TEXTINPUT:id=event.text.windowID;break;
        case SDL_TEXTEDITING:id=event.edit.windowID;break;
        case SDL_MOUSEBUTTONDOWN:case SDL_MOUSEBUTTONUP:id=event.button.windowID;break;
        case SDL_MOUSEMOTION:id=event.motion.windowID;break;
        case SDL_MOUSEWHEEL:id=event.wheel.windowID;break;
        default:break;
        }
        if(id!=SDL_GetWindowID(window_))return false;
        if(event.type==SDL_WINDOWEVENT &&
           event.window.event==SDL_WINDOWEVENT_CLOSE) {
            hideEditor(true);
            return true;
        }
        ImGui::SetCurrentContext(context_);
        ImGui_ImplSDL2_ProcessEvent(&event);
        return true;
    }
    void render() {
        if(!visible_)return;
        ImGui::SetCurrentContext(context_);
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0,0),ImGuiCond_Always);
        int w=0,h=0;
        SDL_GetWindowSize(window_,&w,&h);
        ImGui::SetNextWindowSize(ImVec2(float(w),float(h)),ImGuiCond_Always);
        ImGui::Begin("Settings",nullptr,ImGuiWindowFlags_NoResize|
            ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoCollapse|
            ImGuiWindowFlags_NoTitleBar);
        ImGui::TextUnformatted(fm11::i18n::translate("FM-11 Emulator settings"));
        ImGui::TextWrapped("%s",fm11::i18n::translate("Apply stages edited settings for the next Reset; the running machine stays unchanged. Save writes the edited settings to the user configuration file independently."));
        ImGui::Separator();
        if(ImGui::BeginTabBar("configuration")) {
            if(ImGui::BeginTabItem(fm11::i18n::translate("CPU / RAM"))) {cpus();ImGui::EndTabItem();}
            if(ImGui::BeginTabItem(fm11::i18n::translate("ROM / Display"))) {roms();ImGui::EndTabItem();}
            if(ImGui::BeginTabItem("HDD")) {hdds();ImGui::EndTabItem();}
            if(ImGui::BeginTabItem(fm11::i18n::translate("Bubble memory"))) {bubbles();ImGui::EndTabItem();}
            if(ImGui::BeginTabItem(fm11::i18n::translate("Serial"))) {serial();ImGui::EndTabItem();}
            if(ImGui::BeginTabItem(fm11::i18n::translate("Hardware"))) {hardware();ImGui::EndTabItem();}
            if(ImGui::BeginTabItem(fm11::i18n::translate("DIP switches"))) {dips();ImGui::EndTabItem();}
            if(ImGui::BeginTabItem(fm11::i18n::translate("Timing"))) {timing();ImGui::EndTabItem();}
            ImGui::EndTabBar();
        }
        ImGui::Separator();
        ImGui::TextWrapped(fm11::i18n::translate("Save destination: %s"),userMachineConfigPath().c_str());
        ImGui::TextDisabled("%s",fm11::i18n::translate("Loaded with --config: it still overrides the saved user file on next start."));
        if(ImGui::Button(fm11::i18n::translate("Apply")))applySettings();
        ImGui::SameLine();
        ImGui::TextDisabled("%s",pending_.hasPendingReset()?
            fm11::i18n::translate("Applied configuration pending Reset"):fm11::i18n::translate("No configuration awaiting Reset"));
        ImGui::Separator();
        if(ImGui::Button(fm11::i18n::translate("Save user configuration"))) {
            try {
                saveUserMachineConfig(edited_);
                original_=edited_;
                status_=std::string(fm11::i18n::translate("Saved to "))+userMachineConfigPath();
            } catch(const std::exception& e) {
                status_=std::string(fm11::i18n::translate("Save failed: "))+e.what();
            }
        }
        ImGui::SameLine();
        if(ImGui::Button(fm11::i18n::translate("Discard edits"))) {
            pending_.discardEdits(edited_);
            status_=fm11::i18n::translate("Discarded unapplied changes");
        }
        ImGui::SameLine();
        if(ImGui::Button(fm11::i18n::translate("Close")))hideEditor(true);
        ImGui::TextWrapped("%s",status_.c_str());
        ImGui::TextDisabled("%s",fm11::i18n::translate("Apply closes the editor. Close discards unapplied edits; Reset is in the main menu."));
        ImGui::End();
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer_,25,27,32,255);
        SDL_RenderClear(renderer_);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(),renderer_);
        SDL_RenderPresent(renderer_);
    }
    const MachineConfig& edited() const {return edited_;}
private:
    void hideEditor(bool discard) {
        if(discard)pending_.discardEdits(edited_);
        visible_=false;
        // Do not leave a file chooser transient to a hidden parent.
        if(filePicker_)filePicker_->closeForParent(window_);
        SDL_HideWindow(window_);
    }
    void chooseFile(std::string* target,const char* title,const char* filters) {
        if(!filePicker_ || !target)return;
        // builtin is a logical ROM selector, not a host filename. Start
        // in the user working directory and retain the token on cancel.
        const std::string selected=*target==fm11::bundledRom?std::string{}:*target;
        filePicker_->open(window_,title,selected,
            [this,target](const std::string& path) {
                *target=path;
                status_=std::string(fm11::i18n::translate("Selected "))+path+fm11::i18n::translate(" (save to persist)");
            },filters);
    }
    void fileEntry(const char* label,std::string& value,const char* filter,const char* action="Browse") {
        editText(label,value);
        ImGui::SameLine();
        ImGui::PushID(label);
        if(ImGui::Button(fm11::i18n::translate(action)))chooseFile(&value,label,filter);
        ImGui::PopID();
    }
    static bool editText(const char* label,std::string& value) {
        std::array<char,4096> input{};
        const auto size=std::min(value.size(),input.size()-1);
        std::memcpy(input.data(),value.data(),size);
        if(!ImGui::InputText(label,input.data(),input.size()))return false;
        value=input.data();
        return true;
    }
    static void editClock(const char* label,std::uint64_t& clock) {
        ImGui::InputScalar(label,ImGuiDataType_U64,&clock);
    }
    static void range(const char* label,unsigned& v,unsigned low,unsigned high) {
        int temp=static_cast<int>(v);
        if(ImGui::SliderInt(label,&temp,int(low),int(high)))v=unsigned(temp);
    }
    static void editSpeed(const char* label,int& speed,bool allowAuto) {
        const auto caption=[](int n){return n<0?std::string("auto"):n==0?std::string(fm11::i18n::translate("0 (unlimited)")):std::to_string(n)+"x";};
        const auto current=caption(speed);
        if(ImGui::BeginCombo(label,current.c_str())) {
            for(int n=allowAuto?-1:0;n<=int(MachineConfig::maxCpuSpeed);++n) {
                const auto name=caption(n);
                if(ImGui::Selectable(name.c_str(),speed==n))speed=n;
                if(speed==n)ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
    }
    void cpus() {
        int mainSpeed=int(edited_.mainSpeed);
        editSpeed(fm11::i18n::translate("Main CPU speed"),mainSpeed,false);
        edited_.mainSpeed=unsigned(mainSpeed);
        ImGui::Separator();
        ImGui::Checkbox(fm11::i18n::translate("6809 card installed"),&edited_.main6809Installed);
        ImGui::TextUnformatted(fm11::i18n::translate("6809 card CPU:"));
        if(ImGui::RadioButton(fm11::i18n::translate("MC6809"),edited_.main6809Cpu==CpuType::MC6809))
            edited_.main6809Cpu=CpuType::MC6809;
        ImGui::SameLine();
        if(ImGui::RadioButton(fm11::i18n::translate("HD6309"),edited_.main6809Cpu==CpuType::HD6309))
            edited_.main6809Cpu=CpuType::HD6309;
        editClock(fm11::i18n::translate("6809 clock (Hz)"),edited_.main6809ClockHz);
        ImGui::Separator();
        ImGui::Checkbox(fm11::i18n::translate("8088 card installed"),&edited_.main8088Installed);
        ImGui::TextUnformatted(fm11::i18n::translate("8088 card CPU:"));
        if(ImGui::RadioButton(fm11::i18n::translate("8088"),edited_.main8088Cpu==CpuType::I8088))
            edited_.main8088Cpu=CpuType::I8088;
        ImGui::SameLine();
        if(ImGui::RadioButton(fm11::i18n::translate("NEC V20"),edited_.main8088Cpu==CpuType::NECV20))
            edited_.main8088Cpu=CpuType::NECV20;
        editClock(fm11::i18n::translate("8088 clock (Hz)"),edited_.main8088ClockHz);
        ImGui::Separator();
        ImGui::Checkbox(fm11::i18n::translate("Z80 installed"),&edited_.z80Installed);
        editClock(fm11::i18n::translate("Z80 clock (Hz)"),edited_.z80ClockHz);
        ImGui::TextUnformatted(fm11::i18n::translate("RAM capacity (128 KiB steps):"));
        int step=int(edited_.ramKiB/128)-1;
        if(ImGui::Combo(fm11::i18n::translate("RAM (KiB)"),&step,
                        "128 KiB\0" "256 KiB\0" "384 KiB\0" "512 KiB\0"
                        "640 KiB\0" "768 KiB\0" "896 KiB\0" "1024 KiB\0"))
            edited_.ramKiB=std::size_t(step+1)*128;
    }
    void hdds() {
        for(unsigned drive=0;drive<edited_.hddImages.size();++drive) {
            ImGui::PushID(int(drive));
            const auto label="HDD "+std::to_string(drive);
            const bool selectable=hddCanSelect(edited_,drive);
            const bool removable=hddCanRemove(edited_,drive);
            ImGui::BeginDisabled(!selectable);
            ImGui::TextUnformatted(label.c_str());
            ImGui::SetNextItemWidth(-1);
            // Emptying the text field must not bypass ordered removal.
            auto path=edited_.hddImages[drive];
            if(editText("##image",path) && !path.empty())
                edited_.hddImages[drive]=path;
            if(ImGui::Button(fm11::i18n::translate("Change")) && filePicker_)
                filePicker_->open(window_,label,edited_.hddImages[drive],
                    [this,drive](const std::string& chosen) {
                        if(!chosen.empty() && hddCanSelect(edited_,drive))
                            edited_.hddImages[drive]=chosen;
                    },FilePickerGui::hddImageFilters);
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!removable);
            if(ImGui::Button(fm11::i18n::translate("Remove HDD image")))edited_.hddImages[drive].clear();
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::TextDisabled("%s",fm11::i18n::translate("Connect HDDs in ascending order; remove in reverse order."));
        ImGui::TextDisabled("%s",fm11::i18n::translate("HDD changes take effect on Reset."));
    }
    void bubbles() {
        for(unsigned slot=0;slot<edited_.bubbleImages.size();++slot) {
            const auto label=std::string(fm11::i18n::translate("Bubble memory"))+" "+std::to_string(slot);
            fileEntry(label.c_str(),edited_.bubbleImages[slot],"Bubble images{.bub,.bin,.img,.raw},All files{.*}");
        }
        ImGui::TextDisabled("%s",fm11::i18n::translate("Bubble memory changes take effect on Reset."));
    }
    void roms() {
        fileEntry(fm11::i18n::translate("6809 boot ROM"),edited_.main6809Rom,"ROM files{.bin,.rom},.*","Change");
        fileEntry(fm11::i18n::translate("8088 boot ROM"),edited_.main8088Rom,"ROM files{.bin,.rom},.*","Change");
        fileEntry(fm11::i18n::translate("Display CPU ROM"),edited_.displayRom,"ROM files{.bin,.rom},.*","Change");
        fileEntry(fm11::i18n::translate("ANK ROM"),edited_.ankRom,"ROM files{.bin,.rom},.*","Change");
        fileEntry(fm11::i18n::translate("Kanji ROM"),edited_.kanjiRom,"ROM files{.bin,.rom},.*","Change");
        fileEntry(fm11::i18n::translate("Kanji level 2 ROM"),edited_.kanji2Rom,"ROM files{.bin,.rom},.*","Change");
        fileEntry(fm11::i18n::translate("6809 code ROM"),edited_.romCardImage,"ROM files{.bin,.rom},.*","Change");
        fileEntry(fm11::i18n::translate("8088 code ROM"),edited_.main8088OptionRom,"ROM files{.bin,.rom},.*","Change");
        ImGui::TextUnformatted(fm11::i18n::translate("Display CPU:"));
        if(ImGui::RadioButton("MC6809##display",edited_.displayCpu==CpuType::MC6809))
            edited_.displayCpu=CpuType::MC6809;
        ImGui::SameLine();
        if(ImGui::RadioButton("HD6309##display",edited_.displayCpu==CpuType::HD6309))
            edited_.displayCpu=CpuType::HD6309;
        editClock(fm11::i18n::translate("Display CPU clock (Hz)"),edited_.displayClockHz);
        editSpeed(fm11::i18n::translate("Display CPU speed"),edited_.displaySpeed,true);
        editSpeed(fm11::i18n::translate("Display CPU speed limit"),edited_.displaySpeedLimit,true);
        int idle=int(edited_.displayIdle);
        if(ImGui::Combo(fm11::i18n::translate("Display CPU idle"),&idle,"off\0auto\0"))
            edited_.displayIdle=static_cast<DisplayIdleDetector::Mode>(idle);
        ImGui::TextDisabled("%s",fm11::i18n::translate("Auto speed follows main; auto limit is unlimited."));
        int height=int(edited_.displayHeight);
        if(ImGui::RadioButton(fm11::i18n::translate("200-line initial view"),height==200))edited_.displayHeight=200;
        ImGui::SameLine();
        if(ImGui::RadioButton(fm11::i18n::translate("400-line initial view"),height==400))edited_.displayHeight=400;
        ImGui::TextUnformatted(fm11::i18n::translate("Display aspect ratio:"));
        if(ImGui::RadioButton(fm11::i18n::translate("CRT (10:7)"),edited_.displayAspect==MachineConfig::DisplayAspect::Crt))
            edited_.displayAspect=MachineConfig::DisplayAspect::Crt;
        ImGui::SameLine();
        if(ImGui::RadioButton(fm11::i18n::translate("Native (8:5)"),edited_.displayAspect==MachineConfig::DisplayAspect::Native))
            edited_.displayAspect=MachineConfig::DisplayAspect::Native;
    }
    void hardware() {
        ImGui::Checkbox(fm11::i18n::translate("Cassette (CMT)"),&edited_.cmtEnabled);
        ImGui::Checkbox(fm11::i18n::translate("Printer"),&edited_.printerEnabled);
        ImGui::Checkbox(fm11::i18n::translate("Light pen"),&edited_.lightPenEnabled);
        ImGui::Separator();
        ImGui::BeginDisabled(!edited_.printerEnabled);
        fileEntry(fm11::i18n::translate("RAW output path"),edited_.printerOutput,"RAW files{.raw,.RAW},All files{.*}");
        ImGui::TextWrapped("%s",fm11::i18n::translate("Empty: disconnected. Existing files are appended."));
        ImGui::EndDisabled();
    }
    void serial() {
        editText(fm11::i18n::translate("Serial0: pty, none or /dev/..."),edited_.serial0);
        ImGui::Checkbox(fm11::i18n::translate("RTS/CTS flow control"),&edited_.serialRtsCts);
        ImGui::Checkbox(fm11::i18n::translate("Clocked serial"),&edited_.serialClocked);
    }
    void dips() {
        bool selected6809=edited_.mainSelected==MachineConfig::MainSelection::Cpu6809;
        if(ImGui::RadioButton(fm11::i18n::translate("6809 boot"),selected6809))
            edited_.mainSelected=MachineConfig::MainSelection::Cpu6809;
        ImGui::SameLine();
        if(ImGui::RadioButton(fm11::i18n::translate("8088 boot"),!selected6809))
            edited_.mainSelected=MachineConfig::MainSelection::Cpu8088;
        ImGui::Checkbox(fm11::i18n::translate("Boot from 2D FDD"),&edited_.boot2dFdd);
        ImGui::Checkbox(fm11::i18n::translate("Boot from 2HD FDD"),&edited_.boot2hdFdd);
        ImGui::Checkbox(fm11::i18n::translate("Boot from HDD"),&edited_.bootHdd);
        range(fm11::i18n::translate("Boot drive"),edited_.dipBootDrive,0,3);
        ImGui::Checkbox(fm11::i18n::translate("Bubble boot"),&edited_.dipBootBubble);
        ImGui::Checkbox(fm11::i18n::translate("ROM boot"),&edited_.dipBootRom);
        bool cd=edited_.dipSerialCd==MachineConfig::SerialCd::CdAndDsr;
        if(ImGui::Checkbox(fm11::i18n::translate("Require CD/DSR"),&cd))
            edited_.dipSerialCd=cd?MachineConfig::SerialCd::CdAndDsr:MachineConfig::SerialCd::Ignore;
        bool sync=edited_.dipSerialMode==MachineConfig::SerialMode::Sync;
        if(ImGui::Checkbox(fm11::i18n::translate("Synchronous serial DIP"),&sync))
            edited_.dipSerialMode=sync?MachineConfig::SerialMode::Sync:MachineConfig::SerialMode::Async;
        range(fm11::i18n::translate("Serial DIP baud bits (0..31)"),edited_.dipSerialBaudSwitches,0,31);
        if(ImGui::RadioButton(fm11::i18n::translate("DIP 200 display lines"),edited_.dipSystemDisplayLines==200))
            edited_.dipSystemDisplayLines=200;
        ImGui::SameLine();
        if(ImGui::RadioButton(fm11::i18n::translate("DIP 400 display lines"),edited_.dipSystemDisplayLines==400))
            edited_.dipSystemDisplayLines=400;
    }
    void timing() {
        ImGui::Checkbox(fm11::i18n::translate("Timed FDD operations"),&edited_.floppyTimed);
        ImGui::Checkbox(fm11::i18n::translate("Timed HDD operations"),&edited_.hddTimed);
        ImGui::Checkbox(fm11::i18n::translate("Clocked serial transfers"),&edited_.serialClocked);
    }
    SDL_Window* parent_=nullptr;
    SDL_Window* window_=nullptr;
    SDL_Renderer* renderer_=nullptr;
    ImGuiContext* context_=nullptr;
    bool visible_=false;
    MachineConfig original_;
    MachineConfig edited_;
    PendingMachineSettings pending_;
    std::string status_;
    FilePickerGui* filePicker_=nullptr;
    // Keep the latest request independently for each physical drive.
    std::array<std::optional<FddRequest>,8> pendingFdd_{};
    std::optional<std::string> fddError_;
    std::optional<CmtRequest> pendingCmt_;
    std::optional<std::string> cmtError_;
    MainBoard::CassetteStatus cmtStatus_;
    std::optional<PrinterRequest> pendingPrinter_;
    std::optional<std::string> printerError_;
    PrinterDevice::CaptureStatus printerStatus_;
    std::string printerPath_;
    bool resetRequested_=false;
    std::optional<std::string> resetError_;
};
#endif
