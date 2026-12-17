#pragma once
#ifdef FM11_SETTINGS_GUI
#include <SDL.h>
#include "imgui.h"
#include "GuiFonts.h"
#include "I18n.h"
#include "AuxiliaryWindow.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"
#include "EditableFileDialog.h"
#include "imgui_internal.h"
#include <algorithm>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>

// A genuine, standalone SDL window with its own ImGui context, not an
// ImGui child/modal window within the CRT or Settings window. Nonblocking:
// the frontend continues to poll events, render and run guest workers.
class FilePickerGui {
public:
    using SelectionFn=std::function<void(const std::string&)>;
    FilePickerGui() {
        window_=SDL_CreateWindow(fm11::i18n::translate("FM-11 - Choose file"),
            SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,1024,740,
            SDL_WINDOW_HIDDEN|SDL_WINDOW_RESIZABLE|SDL_WINDOW_SKIP_TASKBAR);
        if(!window_)throw std::runtime_error(SDL_GetError());
        SDL_SetWindowMinimumSize(window_,850,620);
        renderer_=SDL_CreateRenderer(window_,-1,SDL_RENDERER_ACCELERATED);
        if(!renderer_)renderer_=SDL_CreateRenderer(window_,-1,SDL_RENDERER_SOFTWARE);
        if(!renderer_)throw std::runtime_error(SDL_GetError());
        context_=ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        ImGui::StyleColorsLight();
        auto& io=ImGui::GetIO();
        io.IniFilename=nullptr;
        fm11::setupGuiFont(io,20.0f);
        ImGui::GetStyle().ScaleAllSizes(1.2f);
        if(!ImGui_ImplSDL2_InitForSDLRenderer(window_,renderer_) ||
           !ImGui_ImplSDLRenderer2_Init(renderer_))
            throw std::runtime_error("File picker ImGui initialization failed");
    }
    ~FilePickerGui() {
        if(context_) {
            ImGui::SetCurrentContext(context_);
            ImGui_ImplSDLRenderer2_Shutdown();
            ImGui_ImplSDL2_Shutdown();
            ImGui::DestroyContext(context_);
        }
        if(renderer_)SDL_DestroyRenderer(renderer_);
        if(window_)SDL_DestroyWindow(window_);
    }
    FilePickerGui(const FilePickerGui&)=delete;
    FilePickerGui& operator=(const FilePickerGui&)=delete;
    void replaceFont(ImFontAtlas* atlas) {
        ImGui::SetCurrentContext(context_);
        ImGui_ImplSDLRenderer2_DestroyFontsTexture();
        fm11::replaceGuiFont(ImGui::GetIO(),atlas);
    }
    static constexpr const char* hddImageFilters="HDD images{.img,.IMG,.raw,.RAW,.hdd,.HDD,.nhd,.NHD,.bin,.BIN},All files{.*}";
    bool open(SDL_Window* parent,const std::string& title,const std::string& selected,
              SelectionFn accept,const char* filters="Disk images{.d88,.D88,.d77,.D77,.raw,.img,.nhd},.*") {
        if(active_) {
            // A second file request must not steal focus or signal attention.
            return false;
        }
        // The caller may still be rendering its own ImGui frame (including
        // a PushID/PopID pair). Restore its context on every exit.
        ContextScope context(context_);
        resetInput();
        accept_=std::move(accept);
        parent_=parent;
        active_=true;
        const std::filesystem::path current(selected);
        IGFD::FileDialogConfig config;
        config.path=current.has_parent_path()?current.parent_path().string():".";
        if(current.has_filename())config.fileName=current.filename().string();
        config.countSelectionMax=1;
        // No ImGui modal flag: the OS-level SDL window is already independent.
        picker_.OpenDialog("FM11IndependentFilePicker",title,filters,config);
        SDL_SetWindowTitle(window_,title.c_str());
        SDL_SetWindowSize(window_,1024,740);
        showAuxiliaryWindow(window_,parent_);
        return true;
    }
    bool active() const {return active_;}
    void closeForParent(SDL_Window* parent) {
        if(active_ && parent_==parent) {
            ContextScope context(context_);
            close();
        }
    }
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
        // Late releases/text events from a hidden picker must not reach the guest.
        if(!active_)return true;
        if(event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_CLOSE) {
            close();
            return true;
        }
        ImGui::SetCurrentContext(context_);
        // The SDL2 backend queues button state but not the button event's
        // position. A first click after showing/focusing can otherwise use
        // the previous pointer position (e.g. over OK or Cancel).
        if(event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP)
            ImGui::GetIO().AddMousePosEvent(float(event.button.x),float(event.button.y));
        ImGui_ImplSDL2_ProcessEvent(&event);
        return true;
    }
    void render() {
        if(!active_)return;
        ImGui::SetCurrentContext(context_);
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        int width=0,height=0;
        SDL_GetWindowSize(window_,&width,&height);
        // ImGuiFileDialog creates an ordinary ImGui window. Without an
        // explicit position, ImGui places it with a default inset; size
        // constraints alone do not account for that offset, clipping the
        // chooser's bottom/right controls. The SDL window itself supplies
        // the title bar and resize frame, so fill its client area exactly.
        const ImVec2 clientSize{float(std::max(1,width)),
                                float(std::max(1,height))};
        ImGui::SetNextWindowPos(ImVec2{0.0f,0.0f},ImGuiCond_Always);
        ImGui::SetNextWindowSize(clientSize,ImGuiCond_Always);
        constexpr ImGuiWindowFlags flags=ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoCollapse;
        if(picker_.Display("FM11IndependentFilePicker",flags,
                           clientSize,clientSize)) {
            if(picker_.IsOk() && accept_) {
                const auto path=picker_.GetFilePathName();
                auto callback=std::move(accept_);
                close();
                callback(path);
            } else close();
        }
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer_,245,246,248,255);
        SDL_RenderClear(renderer_);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(),renderer_);
        SDL_RenderPresent(renderer_);
    }
private:
    struct ContextScope {
        ImGuiContext* previous;
        explicit ContextScope(ImGuiContext* next):previous(ImGui::GetCurrentContext()) {
            ImGui::SetCurrentContext(next);
        }
        ~ContextScope() {ImGui::SetCurrentContext(previous);}
        ContextScope(const ContextScope&)=delete;
        ContextScope& operator=(const ContextScope&)=delete;
    };
    void resetInput() {
        // A dialog can close on mouse-down (double-click), before SDL sends
        // its release. Clear the SDL backend's button mask as well as ImGui's
        // queued and active input before the next use of this context.
        for(Uint8 button : {SDL_BUTTON_LEFT,SDL_BUTTON_MIDDLE,SDL_BUTTON_RIGHT,
                            SDL_BUTTON_X1,SDL_BUTTON_X2}) {
            SDL_Event release{};
            release.type=SDL_MOUSEBUTTONUP;
            release.button.windowID=SDL_GetWindowID(window_);
            release.button.button=button;
            ImGui_ImplSDL2_ProcessEvent(&release);
        }
        auto& io=ImGui::GetIO();
        io.ClearEventsQueue();
        io.ClearInputKeys();
        io.ClearInputMouse();
        ImGui::ClearActiveID();
    }
    void close() {
        if(!active_)return;
        ImGui::SetCurrentContext(context_);
        picker_.Close();
        active_=false;
        accept_={};
        SDL_HideWindow(window_);
        parent_=nullptr;
    }
    SDL_Window* parent_=nullptr;
    SDL_Window* window_=nullptr;
    SDL_Renderer* renderer_=nullptr;
    ImGuiContext* context_=nullptr;
    EditableFileDialog picker_;
    SelectionFn accept_;
    bool active_=false;
};
#endif
