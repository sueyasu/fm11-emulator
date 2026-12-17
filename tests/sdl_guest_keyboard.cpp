#include "SdlGuestKeyboard.h"
#include <initializer_list>

int main()
{
    SDL_KeyboardEvent key{};
    key.type=SDL_KEYDOWN;
    auto allowed=[&](SDL_Keycode sym,Uint16 mod,bool repeat,
                     bool kanji=false,bool settings=true) {
        key.keysym.sym=sym;
        key.keysym.mod=mod;
        key.repeat=repeat?1:0;
        return sdlGuestKeyDownAllowed(key,kanji,settings);
    };
    // First and repeat events must take the same guest path.
    for(auto sym:{SDLK_UP,SDLK_DOWN,SDLK_LEFT,SDLK_RIGHT,SDLK_BACKSPACE,
                  SDLK_DELETE,SDLK_RETURN,SDLK_KP_ENTER,SDLK_TAB,SDLK_HOME,
                  SDLK_INSERT,SDLK_PAGEUP,SDLK_PAGEDOWN,SDLK_ESCAPE,SDLK_F3}) {
        if(!allowed(sym,0,false) || !allowed(sym,0,true) ||
           !sdlGuestKeyCode(sym,0))return 1;
    }
    if(sdlGuestKeyCode(SDLK_LEFT,0)!=0x0118 ||
       sdlGuestKeyCode(SDLK_BACKSPACE,0)!=8)return 2;
    // Shifted arrows are group 30h, not the shifted PF group 20h.
    if(sdlGuestKeyCode(SDLK_UP,KMOD_SHIFT)!=0x0136 ||
       sdlGuestKeyCode(SDLK_DOWN,KMOD_SHIFT)!=0x0137 ||
       sdlGuestKeyCode(SDLK_LEFT,KMOD_SHIFT)!=0x0138 ||
       sdlGuestKeyCode(SDLK_RIGHT,KMOD_SHIFT)!=0x0139 ||
       sdlGuestKeyCode(SDLK_UP,0)!=0x0116 ||
       sdlGuestKeyCode(SDLK_DOWN,0)!=0x0117 ||
       sdlGuestKeyCode(SDLK_RIGHT,0)!=0x0119)return 12;
    if(!allowed(SDLK_a,KMOD_CTRL,true) ||
       sdlGuestKeyCode(SDLK_a,KMOD_CTRL)!=1)return 3;
    // Printable text is delivered only via SDL_TEXTINPUT; no duplicate.
    if(sdlGuestKeyCode(SDLK_a,0) || sdlGuestKeyCode(SDLK_SPACE,0))return 4;
    // Every physical F-key maps to the corresponding one-based PF code.
    for(int i=0;i<10;++i) {
        const auto sym=static_cast<SDL_Keycode>(SDLK_F1+i);
        if(sdlGuestKeyCode(sym,0)!=0x0101+i ||
           sdlGuestKeyCode(sym,KMOD_SHIFT)!=0x0121+i)return 5;
        if(!allowed(sym,0,false) || !allowed(sym,0,true) ||
           !allowed(sym,KMOD_SHIFT,false) ||
           !allowed(sym,KMOD_SHIFT,true))return 6;
        if(sdlGuestKeyCode(sym,KMOD_CTRL) ||
           sdlGuestKeyCode(sym,KMOD_ALT) ||
           sdlGuestKeyCode(sym,KMOD_GUI))return 9;
    }
    const Uint16 host=KMOD_CTRL|KMOD_SHIFT;
    for(auto sym:{SDLK_F1,SDLK_F2,SDLK_F10,SDLK_F12}) {
        if(!allowed(sym,host,false) || allowed(sym,host,true) ||
           sdlGuestKeyCode(sym,host))return 7;
    }
    if(!allowed(SDLK_F10,host,true,false,false) ||
       !sdlHostShortcutModifiers(host|KMOD_CAPS) ||
       sdlHostShortcutModifiers(host|KMOD_ALT) ||
       sdlHostShortcutModifiers(host|KMOD_GUI) ||
       sdlHostShortcutModifiers(KMOD_CTRL) ||
       sdlHostShortcutModifiers(KMOD_SHIFT))return 10;
    for(auto sym:{SDLK_F11,SDLK_F12})
        if(sdlGuestKeyCode(sym,0) || sdlGuestKeyCode(sym,KMOD_SHIFT) ||
           !allowed(sym,0,true))return 11;
    if(allowed(SDLK_PAGEDOWN,0,true,true) ||
       allowed(SDLK_F3,0,true,true))return 8;
    for(auto sym:{SDLK_PAUSE,SDLK_CANCEL})
        if(sdlGuestKeyCode(sym,0)!=0x0201 ||
           !allowed(sym,0,false) || allowed(sym,0,true))return 13;
    // Ctrl-C remains an ordinary guest control code.
    if(sdlGuestKeyCode(SDLK_c,KMOD_CTRL)!=3)return 14;
    return 0;
}
