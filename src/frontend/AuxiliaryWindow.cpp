#include "AuxiliaryWindow.h"
#include <SDL_syswm.h>
#include <string>
#if defined(FM11_HAVE_X11_PARENT) && defined(SDL_VIDEO_DRIVER_X11)
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#endif
#if defined(FM11_HAVE_WAYLAND_PARENT) && defined(SDL_VIDEO_DRIVER_WAYLAND) && SDL_VERSION_ATLEAST(2,0,22)
#include <wayland-client.h>
#endif

namespace {
bool setTransientParent(SDL_Window* child,SDL_Window* parent) {
    if(!child || !parent || child==parent)return false;
    SDL_SysWMinfo c{},p{};
    SDL_VERSION(&c.version);
    SDL_VERSION(&p.version);
    if(!SDL_GetWindowWMInfo(child,&c) || !SDL_GetWindowWMInfo(parent,&p) ||
       c.subsystem!=p.subsystem)return false;
#if defined(FM11_HAVE_X11_PARENT) && defined(SDL_VIDEO_DRIVER_X11)
    if(c.subsystem==SDL_SYSWM_X11 && c.info.x11.display==p.info.x11.display) {
        // Only WM_TRANSIENT_FOR, no _NET_WM_STATE_MODAL or input grab.
        XSetTransientForHint(c.info.x11.display,c.info.x11.window,p.info.x11.window);
        XFlush(c.info.x11.display);
        return true;
    }
#endif
#if defined(FM11_HAVE_WAYLAND_PARENT) && defined(SDL_VIDEO_DRIVER_WAYLAND) && SDL_VERSION_ATLEAST(2,0,22)
    if(c.subsystem==SDL_SYSWM_WAYLAND && c.info.wl.display==p.info.wl.display &&
       c.info.wl.xdg_toplevel && p.info.wl.xdg_toplevel) {
        // xdg-shell v1: xdg_toplevel.set_parent (opcode 1, nullable object).
        // SDL exposes the toplevel role, including libdecor when supported.
        // Avoid generating a second copy of the xdg-shell protocol symbols.
        auto* proxy=reinterpret_cast<wl_proxy*>(c.info.wl.xdg_toplevel);
        wl_proxy_marshal(proxy,1,p.info.wl.xdg_toplevel);
        return true;
    }
#endif
    return false;
}
}
void showAuxiliaryWindow(SDL_Window* window,SDL_Window* parent) {
    // X11 needs the hint before mapping. Wayland may create its role only
    // during ShowWindow, so retry after showing if it was not yet available.
    const bool parentSet=setTransientParent(window,parent);
    constexpr const char* hint="SDL_WINDOW_NO_ACTIVATION_WHEN_SHOWN";
    const char* previous=SDL_GetHint(hint);
    const bool hadPrevious=previous!=nullptr;
    const std::string saved=hadPrevious?previous:"";
    SDL_SetHintWithPriority(hint,"1",SDL_HINT_OVERRIDE);
    SDL_ShowWindow(window);
    if(hadPrevious)SDL_SetHintWithPriority(hint,saved.c_str(),SDL_HINT_OVERRIDE);
    else SDL_ResetHint(hint);
    if(!parentSet && !setTransientParent(window,parent)) {
        static bool warned=false;
        if(!warned) {
            SDL_LogDebug(SDL_LOG_CATEGORY_VIDEO,"Non-modal transient parent unavailable on this SDL video backend");
            warned=true;
        }
    }
}
