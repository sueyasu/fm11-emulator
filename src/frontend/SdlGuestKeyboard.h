#pragma once
#include <SDL.h>
#include <cstdint>

// Require Ctrl+Shift, with no Alt/GUI modifier (lock bits ignored).
inline bool sdlHostShortcutModifiers(Uint16 mod)
{
    return (mod&KMOD_CTRL) && (mod&KMOD_SHIFT) &&
           !(mod&(KMOD_ALT|KMOD_GUI));
}

// Host shortcuts are handled by the frontend, never by the guest.
// SDL's OS-generated repeat events use the same guest mapping as the
// initial press. Printable characters remain exclusively SDL_TEXTINPUT.
inline bool sdlGuestKeyDownAllowed(const SDL_KeyboardEvent& key,
                                  bool testKanji,
                                  bool settingsShortcuts)
{
    if(!key.repeat)return true;
    const auto sym=key.keysym.sym;
    const auto mod=key.keysym.mod;
    if(sym==SDLK_PAUSE || sym==SDLK_CANCEL || testKanji || (sdlHostShortcutModifiers(mod) &&
       (sym==SDLK_F1 || sym==SDLK_F2 || sym==SDLK_F12 ||
        (settingsShortcuts && sym==SDLK_F10))))return false;
    return true;
}

inline std::uint16_t sdlGuestKeyCode(SDL_Keycode sym, Uint16 mod)
{
    std::uint16_t code=0;
    if(sym==SDLK_PAUSE || sym==SDLK_CANCEL)code=0x0201; // FM-11 BREAK
    else if(sym==SDLK_RETURN || sym==SDLK_KP_ENTER)code=0x000d;
    else if(sym==SDLK_BACKSPACE)code=0x0008;
    else if(sym==SDLK_TAB)code=0x0009;
    else if(sym==SDLK_ESCAPE)code=0x001b;
    else if(sym==SDLK_INSERT)code=0x0110;
    else if(sym==SDLK_DELETE)code=0x0114;
    else if(sym==SDLK_HOME)code=0x0115;
    else if(sym==SDLK_UP)code=(mod&KMOD_SHIFT)?0x0136:0x0116;
    else if(sym==SDLK_DOWN)code=(mod&KMOD_SHIFT)?0x0137:0x0117;
    else if(sym==SDLK_LEFT)code=(mod&KMOD_SHIFT)?0x0138:0x0118;
    else if(sym==SDLK_RIGHT)code=(mod&KMOD_SHIFT)?0x0139:0x0119;
    else if(sym==SDLK_PAGEUP)code=0x0136;
    else if(sym==SDLK_PAGEDOWN)code=0x0137;
    else if(sym>=SDLK_F1 && sym<=SDLK_F10) {
        if(!(mod&(KMOD_CTRL|KMOD_ALT|KMOD_GUI)))
            code=static_cast<std::uint16_t>(0x0101+sym-SDLK_F1+
                                          ((mod&KMOD_SHIFT)?0x20:0));
    }
    else if((mod&KMOD_CTRL) && sym>=SDLK_a && sym<=SDLK_z)
        code=static_cast<std::uint16_t>(sym-SDLK_a+1);
    else if((mod&KMOD_CTRL) && sym==SDLK_LEFTBRACKET)code=0x001b;
    else if((mod&KMOD_CTRL) && sym==SDLK_BACKSLASH)code=0x001c;
    else if((mod&KMOD_CTRL) && sym==SDLK_RIGHTBRACKET)code=0x001d;
    return code;
}
