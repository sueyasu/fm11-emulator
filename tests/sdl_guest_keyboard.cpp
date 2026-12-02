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
    if(!allowed(SDLK_a,KMOD_CTRL,true) ||
       sdlGuestKeyCode(SDLK_a,KMOD_CTRL)!=1)return 3;
    // Printable text is delivered only via SDL_TEXTINPUT; no duplicate.
    if(sdlGuestKeyCode(SDLK_a,0) || sdlGuestKeyCode(SDLK_SPACE,0))return 4;
    for(auto sym:{SDLK_F1,SDLK_F2}) {
        if(!allowed(sym,0,false) || allowed(sym,0,true))return 5;
    }
    if(!allowed(SDLK_F10,KMOD_CTRL,false) ||
       allowed(SDLK_F10,KMOD_CTRL,true) ||
       !allowed(SDLK_F10,KMOD_CTRL,true,false,false))return 6;
    if(allowed(SDLK_F12,KMOD_CTRL,true) ||
       !allowed(SDLK_F12,0,true))return 7;
    if(allowed(SDLK_PAGEDOWN,0,true,true) ||
       allowed(SDLK_F3,0,true,true))return 8;
    return 0;
}
