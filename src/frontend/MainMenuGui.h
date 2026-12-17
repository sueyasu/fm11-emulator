#pragma once
#ifdef FM11_SETTINGS_GUI
#include "SettingsGui.h"
#include "DisplayGeometry.h"
#include "imgui.h"
#include "GuiFonts.h"
#include "I18n.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"
#include "imgui_impl_opengl3.h"
#include <SDL.h>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include <stdexcept>
#include <string>

// Dear ImGui menu drawn over the CRT window, not a second system window.
// Its ImGui context is independent from the settings window's context.
class MainMenuGui {
public:
    int menuHeight() const {return menuHeight_;}
    std::optional<double> takeScaleRequest() {
        auto request=scaleRequest_;scaleRequest_.reset();return request;
    }
    void scaleResult(const std::string& error) {scaleError_=error;}
    void replaceFont(ImFontAtlas* atlas) {
        ImGui::SetCurrentContext(context_);
        if(gl_) {
            if(SDL_GL_MakeCurrent(window_,gl_)!=0)throw std::runtime_error(SDL_GetError());
            ImGui_ImplOpenGL3_DestroyFontsTexture();
        } else ImGui_ImplSDLRenderer2_DestroyFontsTexture();
        fm11::replaceGuiFont(ImGui::GetIO(),atlas);
        // Reserve only the actual menu bar, not a font-size-dependent
        // minimum that leaves a permanent blank strip above the CRT.
        menuHeight_=static_cast<int>(std::ceil(ImGui::GetFrameHeight()));
    }
    std::optional<fm11::GuiFontChoice> takeFontRequest() {
        auto request=std::move(fontRequest_);
        fontRequest_.reset();
        return request;
    }
    void fontResult(const fm11::GuiFontChoice& choice,bool ok,const std::string& error={}) {
        if(ok)appliedFonts_=choice.fonts;
        fontStatus_=!error.empty()?error:!ok?fm11::i18n::translate("Unable to load the selected font."):
            choice.save?fm11::i18n::translate("Font settings saved."):fm11::i18n::translate("Font applied.");
    }
    MainMenuGui(SDL_Window* window,SDL_Renderer* renderer,SDL_GLContext gl)
        :window_(window),renderer_(renderer),gl_(gl) {
        IMGUI_CHECKVERSION();
        context_=ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        auto& io=ImGui::GetIO();
        io.IniFilename=nullptr;
        fm11::setupGuiFont(io,19.0f);
        ImGui::GetStyle().ScaleAllSizes(1.2f);
        ImGui::StyleColorsLight();
        ImGui::GetStyle().WindowRounding=3.0f;
        menuHeight_=static_cast<int>(std::ceil(io.FontDefault->FontSize+
                                              2*ImGui::GetStyle().FramePadding.y));
        if(gl_) {
            if(SDL_GL_MakeCurrent(window_,gl_)!=0)
                throw std::runtime_error(SDL_GetError());
            if(!ImGui_ImplSDL2_InitForOpenGL(window_,gl_))
                throw std::runtime_error("ImGui SDL2 OpenGL menu init failed");
            if(!ImGui_ImplOpenGL3_Init("#version 330"))
                throw std::runtime_error("ImGui OpenGL menu init failed");
        } else {
            if(!ImGui_ImplSDL2_InitForSDLRenderer(window_,renderer_))
                throw std::runtime_error("ImGui SDL2 menu init failed");
            if(!ImGui_ImplSDLRenderer2_Init(renderer_))
                throw std::runtime_error("ImGui SDL renderer menu init failed");
        }
    }
    ~MainMenuGui() {
        if(context_) {
            ImGui::SetCurrentContext(context_);
            if(gl_) {
                SDL_GL_MakeCurrent(window_,gl_);
                ImGui_ImplOpenGL3_Shutdown();
            } else ImGui_ImplSDLRenderer2_Shutdown();
            ImGui_ImplSDL2_Shutdown();
            ImGui::DestroyContext(context_);
        }
    }
    void setFilePicker(FilePickerGui* picker) {filePicker_=picker;}
    MainMenuGui(const MainMenuGui&)=delete;
    MainMenuGui& operator=(const MainMenuGui&)=delete;

    // Called by the SDL/UI thread before dispatching input to the guest.
    bool processEvent(const SDL_Event& event) {
        if((event.type==SDL_KEYDOWN || event.type==SDL_KEYUP) &&
           event.key.windowID!=SDL_GetWindowID(window_))return false;
        if(event.type==SDL_TEXTINPUT && event.text.windowID!=SDL_GetWindowID(window_))
            return false;
        if((event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP) &&
           event.button.windowID!=SDL_GetWindowID(window_))return false;
        if(event.type==SDL_MOUSEMOTION &&
           event.motion.windowID!=SDL_GetWindowID(window_))return false;
        if(event.type==SDL_MOUSEWHEEL &&
           event.wheel.windowID!=SDL_GetWindowID(window_))return false;
        if(event.type==SDL_WINDOWEVENT &&
           event.window.windowID!=SDL_GetWindowID(window_))return false;
        ImGui::SetCurrentContext(context_);
        const bool capturing=ImGui::GetIO().WantCaptureKeyboard ||
                             ImGui::GetIO().WantTextInput;
        const bool mouseCapture=ImGui::GetIO().WantCaptureMouse;
        ImGui_ImplSDL2_ProcessEvent(&event);
        if(event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP)
            return event.button.y<menuHeight_ || mouseCapture;
        if(event.type==SDL_MOUSEWHEEL || event.type==SDL_MOUSEMOTION)
            return mouseCapture;
        if(event.type==SDL_KEYDOWN || event.type==SDL_KEYUP ||
           event.type==SDL_TEXTINPUT)return capturing;
        return false;
    }

    // While menus/popups are active, keep the original frame cadence so
    // ImGui hover delays, keyboard navigation and modal input keep working.
    bool wantsContinuousFrames() const {return continuousFrames_;}

    void render(SettingsGui& settings,const MachineConfig& effective,bool& paused,bool& running,double aspect,double scale,double maxScale) {
        ImGui::SetCurrentContext(context_);
        if(gl_) {
            if(SDL_GL_MakeCurrent(window_,gl_)!=0)
                throw std::runtime_error(SDL_GetError());
            ImGui_ImplOpenGL3_NewFrame();
        } else ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        if(ImGui::BeginMainMenuBar()) {
            // Use the real bar height, including any ImGui layout adjustment.
            menuHeight_=static_cast<int>(std::ceil(ImGui::GetWindowHeight()));
            if(ImGui::BeginMenu(fm11::i18n::translate("File"))) {
                if(ImGui::BeginMenu(fm11::i18n::translate("Printer"),effective.printerEnabled)) {
                    const auto status=settings.printerStatus();
                    const auto& path=settings.printerPath();
                    ImGui::TextWrapped("%s",status.connected?path.c_str():
                        fm11::i18n::translate("(printer disconnected)"));
                    if(status.connected) {
                        ImGui::TextUnformatted(fm11::i18n::translate(status.failed?
                            "Printer write failed":"Printer connected"));
                        ImGui::Text(fm11::i18n::translate("Output file bytes: %llu"),
                            static_cast<unsigned long long>(status.bytes));
                    }
                    ImGui::Separator();
                    if(ImGui::MenuItem(fm11::i18n::translate("Create new RAW file...")))
                        pendingPrinterChoose_=PrinterDevice::OpenMode::CreateNew;
                    if(ImGui::MenuItem(fm11::i18n::translate("Open RAW file for append...")))
                        pendingPrinterChoose_=PrinterDevice::OpenMode::Append;
                    if(ImGui::MenuItem(fm11::i18n::translate("Disconnect printer"),nullptr,false,status.connected))
                        settings.stagePrinter({});
                    ImGui::EndMenu();
                }
                ImGui::Separator();
                for(unsigned channel=0;channel<2;++channel) {
                    if(ImGui::BeginMenu(channel?fm11::i18n::translate("2HD floppy"):fm11::i18n::translate("2D floppy"))) {
                        for(unsigned drive=0;drive<4;++drive) {
                            ImGui::PushID(int(channel*4+drive));
                            const auto& selected=(channel?settings.edited().floppy2hd:
                                settings.edited().floppy2d)[drive];
                            const std::string basename=selected.empty()?fm11::i18n::translate("(empty)"):
                                std::filesystem::path(selected).filename().string();
                            const std::string title=std::string(fm11::i18n::translate("Drive "))+std::to_string(drive)+
                                ": "+basename;
                            if(ImGui::BeginMenu(title.c_str())) {
                                ImGui::TextDisabled("%s",fm11::i18n::translate("Selected:"));
                                ImGui::TextWrapped("%s",selected.empty()?fm11::i18n::translate("(no disk)"):selected.c_str());
                                ImGui::Separator();
                                if(ImGui::MenuItem(fm11::i18n::translate("Choose image...")))
                                    pendingChoose_=int(channel*4+drive);
                                if(ImGui::MenuItem(fm11::i18n::translate("Eject now")))
                                    pendingEject_=int(channel*4+drive);
                                ImGui::EndMenu();
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndMenu();
                    }
                }
                if(ImGui::BeginMenu("HDD")) {
                    for(unsigned drive=0;drive<settings.applied().hddImages.size();++drive) {
                        ImGui::PushID(int(drive));
                        const auto& hdd=settings.applied().hddImages[drive];
                        const auto label="HDD "+std::to_string(drive)+": "+
                            (hdd.empty()?fm11::i18n::translate("(empty)"):std::filesystem::path(hdd).filename().string());
                        const bool selectable=hddCanSelect(settings.applied(),drive);
                        const bool removable=hddCanRemove(settings.applied(),drive);
                        if(ImGui::BeginMenu(label.c_str(),selectable || removable)) {
                            ImGui::TextDisabled("%s",fm11::i18n::translate("Selected:"));
                            ImGui::TextWrapped("%s",hdd.empty()?fm11::i18n::translate("(no disk)"):hdd.c_str());
                            ImGui::TextDisabled("%s",fm11::i18n::translate("HDD changes take effect on Reset."));
                            ImGui::Separator();
                            if(ImGui::MenuItem(fm11::i18n::translate("Choose image..."),nullptr,false,selectable))
                                pendingHdd_=int(drive);
                            if(ImGui::MenuItem(fm11::i18n::translate("Eject on Reset"),nullptr,false,removable))
                                pendingHddEject_=int(drive);
                            ImGui::EndMenu();
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndMenu();
                }
                if(ImGui::BeginMenu(fm11::i18n::translate("Bubble memory"))) {
                    for(unsigned slot=0;slot<settings.applied().bubbleImages.size();++slot) {
                        ImGui::PushID(int(slot));
                        const auto& image=settings.applied().bubbleImages[slot];
                        const auto label=std::to_string(slot)+": "+
                            (image.empty()?fm11::i18n::translate("(empty)"):std::filesystem::path(image).filename().string());
                        if(ImGui::BeginMenu(label.c_str())) {
                            ImGui::TextWrapped("%s",image.c_str());
                            ImGui::TextDisabled("%s",fm11::i18n::translate("Bubble memory changes take effect on Reset."));
                            if(ImGui::MenuItem(fm11::i18n::translate("Choose image...")))pendingBubble_=int(slot);
                            if(ImGui::MenuItem(fm11::i18n::translate("Eject on Reset"),nullptr,false,!image.empty()))
                                pendingBubbleEject_=int(slot);
                            ImGui::EndMenu();
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndMenu();
                }
                if(ImGui::BeginMenu(fm11::i18n::translate("Cassette (CMT)"),effective.cmtEnabled)) {
                    using Action=SettingsGui::CmtRequest::Action;
                    const auto status=settings.cmtStatus();
                    const auto& path=settings.applied().cmtImage;
                    ImGui::TextWrapped("%s",path.empty()?fm11::i18n::translate("(no tape)"):path.c_str());
                    if(status.mounted) {
                        ImGui::TextUnformatted(fm11::i18n::translate(status.motor?
                            (status.record?"Recording":"Playback"):"Motor off"));
                        if(!status.writable)ImGui::TextUnformatted(fm11::i18n::translate("Read-only"));
                        ImGui::Text(fm11::i18n::translate("Pulse position: %zu / %zu"),status.index,status.words);
                        if(status.eof)ImGui::TextUnformatted(fm11::i18n::translate("End of tape"));
                    }
                    ImGui::Separator();
                    if(ImGui::MenuItem(fm11::i18n::translate("Open or create tape..."),nullptr,false,!status.motor))
                        pendingCmtChoose_=0;
                    const bool available=status.mounted && !status.motor;
                    if(ImGui::MenuItem(fm11::i18n::translate("Rewind"),nullptr,false,available))
                        settings.stageCmt({Action::Rewind,{},false});
                    if(ImGui::MenuItem(fm11::i18n::translate("Previous recording"),nullptr,false,available && status.previous))
                        settings.stageCmt({Action::Previous,{},false});
                    if(ImGui::MenuItem(fm11::i18n::translate("Next recording"),nullptr,false,available && status.next))
                        settings.stageCmt({Action::Next,{},false});
                    if(ImGui::MenuItem(fm11::i18n::translate("Wind to end"),nullptr,false,available))
                        settings.stageCmt({Action::End,{},false});
                    if(ImGui::MenuItem(fm11::i18n::translate("Eject now"),nullptr,false,available))
                        settings.stageCmt({Action::Eject,{},false});
                    ImGui::EndMenu();
                }
                ImGui::Separator();
                if(ImGui::MenuItem(fm11::i18n::translate("Exit"),"Ctrl+Shift+F12"))running=false;
                ImGui::EndMenu();
            }
            if(ImGui::BeginMenu(fm11::i18n::translate("View"))) {
                for(int n=1;n<=3;++n) {
                    const std::string label="x"+std::to_string(n);
                    if(ImGui::MenuItem(label.c_str(),nullptr,std::abs(scale-n)<1e-9,n<=maxScale))
                        scaleRequest_=double(n);
                }
                ImGui::Separator();
                if(ImGui::MenuItem(fm11::i18n::translate("Custom scale..."))) {
                    customScale_=scale;openScale_=true;scaleError_.clear();
                }
                ImGui::EndMenu();
            }
            if(ImGui::BeginMenu(fm11::i18n::translate("Settings"))) {
                if(ImGui::MenuItem(fm11::i18n::translate("Configuration..."),"Ctrl+Shift+F10"))
                    pendingSettingsToggle_=true;
                if(ImGui::MenuItem(fm11::i18n::translate("Font"))) {
                    fontFaces_=fm11::listGuiFonts(false);
                    japaneseFaces_=fm11::listGuiFonts(true);
                    fontSelection_=fm11::findGuiFont(fontFaces_,appliedFonts_.english);
                    japaneseSelection_=fm11::findGuiFont(japaneseFaces_,appliedFonts_.japanese);
                    fontPixels_=appliedFonts_.english.size;
                    japanesePixels_=appliedFonts_.japanese.size;
                    fontStatus_.clear();
                    openFont_=true;
                }
                if(ImGui::MenuItem(paused?fm11::i18n::translate("Resume"):fm11::i18n::translate("Pause"),"Ctrl+Shift+F2"))
                    paused=!paused;
                ImGui::Separator();
                if(ImGui::MenuItem(fm11::i18n::translate("Reset machine")))
                    settings.requestReset();
                ImGui::EndMenu();
            }
            if(ImGui::BeginMenu(fm11::i18n::translate("Help"))) {
                if(ImGui::MenuItem(fm11::i18n::translate("Keyboard shortcuts")))showKeys_=true;
                if(ImGui::MenuItem(fm11::i18n::translate("About")))showAbout_=true;
                ImGui::EndMenu();
            }
            ImGui::EndMainMenuBar();
        }
        const char* scalePopup=fm11::i18n::translate("Custom scale...");
        if(openScale_) {ImGui::OpenPopup(scalePopup);openScale_=false;}
        if(ImGui::BeginPopupModal(scalePopup,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::InputDouble(fm11::i18n::translate("Scale"),&customScale_,0.1,0.5,"%.3f");
            const bool valid=std::isfinite(customScale_) &&
                customScale_>=MachineConfig::minDisplayScale && customScale_<=maxScale;
            if(valid) {
                const auto g=scaledDisplayGeometry(aspect,customScale_);
                ImGui::Text("%d x %d",g.w,g.h);
            } else ImGui::TextUnformatted(fm11::i18n::translate("Scale does not fit the screen."));
            if(aspect==0 && valid && std::floor(customScale_)!=customScale_)
                ImGui::TextWrapped("%s",fm11::i18n::translate("Fractional scale is not pixel-perfect."));
            ImGui::BeginDisabled(!valid);
            if(ImGui::Button(fm11::i18n::translate("Apply"))) {
                scaleRequest_=customScale_;ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if(ImGui::Button(fm11::i18n::translate("Close")))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if(!scaleError_.empty())ImGui::OpenPopup(fm11::i18n::translate("Display scale error"));
        if(ImGui::BeginPopupModal(fm11::i18n::translate("Display scale error"),nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("%s",scaleError_.c_str());
            if(ImGui::Button(fm11::i18n::translate("OK"))) {
                scaleError_.clear();ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        const std::string fontPopup=std::string(fm11::i18n::translate("Font"))+"###fm11-font";
        if(openFont_) {
            ImGui::OpenPopup(fontPopup.c_str());
            openFont_=false;
        }
        // The full-width combo boxes depend on the current window width.
        // Auto-fitting that same width from the previous frame's contents
        // causes a visible feedback loop (the popup shrinks every frame).
        // Set its width on EVERY frame; only the height is auto-fitted.
        const float fontDialogWidth=std::min(540.0f,
            std::max(1.0f,ImGui::GetMainViewport()->WorkSize.x-16.0f));
        ImGui::SetNextWindowSize(ImVec2(fontDialogWidth,0),ImGuiCond_Always);
        if(ImGui::BeginPopupModal(fontPopup.c_str(),nullptr,
                                  ImGuiWindowFlags_AlwaysAutoResize|
                                  ImGuiWindowFlags_NoResize)) {
            fontControls(fm11::i18n::translate("English font"),fontFaces_,fontSelection_,fontPixels_);
            ImGui::Separator();
            fontControls(fm11::i18n::translate("Japanese font"),japaneseFaces_,japaneseSelection_,japanesePixels_);
            ImGui::Separator();
            auto request=[&](bool save) {
                if(fontFaces_.empty() || japaneseFaces_.empty())return;
                FrontendFonts fonts;
                fonts.english=fm11::guiFontPreference(fontFaces_[fontSelection_],fontPixels_);
                fonts.japanese=fm11::guiFontPreference(japaneseFaces_[japaneseSelection_],japanesePixels_);
                fontRequest_=fm11::GuiFontChoice{fonts,save};
            };
            if(ImGui::Button(fm11::i18n::translate("Apply")))request(false);
            ImGui::SameLine();
            if(ImGui::Button(fm11::i18n::translate("Save")))request(true);
            ImGui::SameLine();
            if(ImGui::Button(fm11::i18n::translate("Close")))ImGui::CloseCurrentPopup();
            ImGui::TextWrapped("%s",fontStatus_.c_str());
            ImGui::EndPopup();
        }
        if(const auto error=settings.takeResetError()) {
            resetError_=*error;
            openResetError_=true;
        }
        if(openResetError_) {
            ImGui::OpenPopup(fm11::i18n::translate("Machine reset failed"));
            openResetError_=false;
        }
        if(ImGui::BeginPopupModal(fm11::i18n::translate("Machine reset failed"),nullptr,
                                  ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("%s",resetError_.c_str());
            if(ImGui::Button(fm11::i18n::translate("OK")))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if(const auto error=settings.takeFddError()) {
            diskError_=*error;
            openDiskError_=true;
        }
        if(openDiskError_) {
            ImGui::OpenPopup(fm11::i18n::translate("Floppy image exchange failed"));
            openDiskError_=false;
        }
        if(ImGui::BeginPopupModal(fm11::i18n::translate("Floppy image exchange failed"),nullptr,
                                  ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("%s",diskError_.c_str());
            if(ImGui::Button(fm11::i18n::translate("OK")))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if(const auto error=settings.takeCmtError()) {
            cmtError_=*error;
            ImGui::OpenPopup(fm11::i18n::translate("Cassette operation failed"));
        }
        if(ImGui::BeginPopupModal(fm11::i18n::translate("Cassette operation failed"),nullptr,
                                  ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("%s",cmtError_.c_str());
            if(ImGui::Button(fm11::i18n::translate("OK")))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if(const auto error=settings.takePrinterError()) {
            printerError_=*error;
            ImGui::OpenPopup(fm11::i18n::translate("Printer operation failed"));
        }
        if(ImGui::BeginPopupModal(fm11::i18n::translate("Printer operation failed"),nullptr,
                                  ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("%s",printerError_.c_str());
            if(ImGui::Button(fm11::i18n::translate("OK")))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if(showKeys_)ImGui::OpenPopup(fm11::i18n::translate("Keyboard shortcuts"));
        if(ImGui::BeginPopupModal(fm11::i18n::translate("Keyboard shortcuts"),&showKeys_,
                                  ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(fm11::i18n::translate("Ctrl+Shift+F10: settings   Ctrl+Shift+F2: pause/resume"));
            ImGui::TextUnformatted(fm11::i18n::translate("Ctrl+Shift+F1: 200/400-line view   Ctrl+Shift+F12: exit"));
            if(ImGui::Button(fm11::i18n::translate("Close")))showKeys_=false;
            ImGui::EndPopup();
        }
        if(showAbout_)ImGui::OpenPopup(fm11::i18n::translate("About FM-11 Emulator"));
        if(ImGui::BeginPopupModal(fm11::i18n::translate("About FM-11 Emulator"),&showAbout_,
                                  ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(fm11::i18n::translate("FM-11 Emulator"));
            ImGui::TextUnformatted(fm11::i18n::translate("Version 0.4"));
            if(ImGui::Button(fm11::i18n::translate("Close")))showAbout_=false;
            ImGui::EndPopup();
        }
        continuousFrames_=ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId |
                                              ImGuiPopupFlags_AnyPopupLevel);
        ImGui::Render();
        if(gl_) {
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        } else {
            ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(),renderer_);
        }
        if(pendingSettingsToggle_) {
            pendingSettingsToggle_=false;
            settings.toggle();
        }
        if(pendingChoose_>=0) {
            const unsigned index=static_cast<unsigned>(pendingChoose_);
            pendingChoose_=-1;
            const unsigned channel=index/4,drive=index%4;
            const auto& current=(channel?settings.edited().floppy2hd:
                settings.edited().floppy2d)[drive];
            if(filePicker_)filePicker_->open(window_,
                channel?fm11::i18n::translate("Choose 2HD floppy image"):fm11::i18n::translate("Choose 2D floppy image"),
                current,[&settings,channel,drive](const std::string& path) {
                    settings.stageFddPath(channel,drive,path);
                },"Floppy images (D88 / D77 / RAW){.d88,.D88,.d77,.D77,.raw,.RAW,.img,.IMG,.dsk,.DSK,.2d,.2D,.2hd,.2HD,.bin,.BIN},All files{.*}");
        }
        if(pendingPrinterChoose_) {
            const auto mode=*pendingPrinterChoose_;
            pendingPrinterChoose_.reset();
            if(filePicker_)filePicker_->open(window_,
                fm11::i18n::translate(mode==PrinterDevice::OpenMode::CreateNew?
                    "Create new RAW file...":"Open RAW file for append..."),
                settings.printerPath(),[&settings,mode](const std::string& path) {
                    if(!path.empty())settings.stagePrinter({path,mode});
                },"RAW files{.raw,.RAW},All files{.*}");
        }
        if(pendingCmtChoose_>=0) {
            pendingCmtChoose_=-1;
            if(filePicker_)filePicker_->open(window_,
                fm11::i18n::translate("Open or create tape..."),
                settings.applied().cmtImage,[&settings](const std::string& path) {
                    settings.stageCmt({SettingsGui::CmtRequest::Action::Mount,path,false});
                },"Tape images (T77 / WAV){.t77,.T77,.wav,.WAV},All files{.*}");
        }
        if(pendingBubble_>=0) {
            const unsigned slot=static_cast<unsigned>(pendingBubble_);
            pendingBubble_=-1;
            if(filePicker_)filePicker_->open(window_,
                std::string(fm11::i18n::translate("Bubble memory"))+" "+std::to_string(slot),
                settings.applied().bubbleImages[slot],
                [&settings,slot](const std::string& path){settings.stageBubblePath(slot,path);},
                "Bubble images{.bub,.bin,.img,.raw},All files{.*}");
        }
        if(pendingBubbleEject_>=0) {
            settings.stageBubblePath(static_cast<unsigned>(pendingBubbleEject_),{});
            pendingBubbleEject_=-1;
        }
        if(pendingHdd_>=0) {
            const unsigned drive=static_cast<unsigned>(pendingHdd_);
            pendingHdd_=-1;
            if(filePicker_)filePicker_->open(window_,
                std::string(fm11::i18n::translate("Choose HDD image"))+" ("+std::to_string(drive)+")",
                settings.applied().hddImages[drive],
                [&settings,drive](const std::string& path) {settings.stageHddPath(drive,path);},
                FilePickerGui::hddImageFilters);
        }
        if(pendingHddEject_>=0) {
            const unsigned drive=static_cast<unsigned>(pendingHddEject_);
            pendingHddEject_=-1;
            settings.stageHddPath(drive,{});
        }
        // Eject is queued and performed under a guest-worker pause.
        if(pendingEject_>=0) {
            const unsigned index=static_cast<unsigned>(pendingEject_);
            pendingEject_=-1;
            settings.ejectFdd(index/4,index%4);
        }
    }
private:
    static void fontControls(const char* title,const std::vector<fm11::GuiFontFace>& faces,
                             int& selection,int& pixels) {
        ImGui::PushID(title);
        ImGui::TextUnformatted(title);
        ImGui::SetNextItemWidth(-1);
        if(!faces.empty() && ImGui::BeginCombo("##face",faces[selection].label.c_str())) {
            for(int i=0;i<int(faces.size());++i) {
                ImGui::PushID(i);
                if(ImGui::Selectable(faces[i].label.c_str(),selection==i))selection=i;
                if(selection==i)ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        // Keep the size caption above its slider. A trailing label can
        // be clipped at large font sizes or in a narrow popup.
        ImGui::TextUnformatted(fm11::i18n::translate("Size (px)"));
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderInt("##size",&pixels,
                         FrontendFonts::minSize,FrontendFonts::maxSize);
        ImGui::PopID();
    }
    SDL_Window* window_;
    SDL_Renderer* renderer_;
    SDL_GLContext gl_;
    ImGuiContext* context_=nullptr;
    int menuHeight_=0;
    bool openScale_=false;
    double customScale_=1.0;
    std::optional<double> scaleRequest_;
    std::string scaleError_;
    bool openFont_=false;
    int fontSelection_=0,fontPixels_=19,japaneseSelection_=0,japanesePixels_=19;
    FrontendFonts appliedFonts_;
    std::vector<fm11::GuiFontFace> fontFaces_,japaneseFaces_;
    std::optional<fm11::GuiFontChoice> fontRequest_;
    std::string fontStatus_;
    bool showAbout_=false,showKeys_=false;
    bool continuousFrames_=false;
    std::optional<PrinterDevice::OpenMode> pendingPrinterChoose_;
    std::string printerError_;
    int pendingCmtChoose_=-1;
    std::string cmtError_;
    FilePickerGui* filePicker_=nullptr;
    int pendingChoose_=-1,pendingEject_=-1;
    int pendingHdd_=-1,pendingHddEject_=-1;
    int pendingBubble_=-1,pendingBubbleEject_=-1;
    bool pendingSettingsToggle_=false;
    bool openDiskError_=false;
    bool openResetError_=false;
    std::string resetError_;
    std::string diskError_;
};
#endif
