#include "I18n.h"
#include <SDL.h>
#include <clocale>
#include <filesystem>
#ifdef FM11_HAVE_GETTEXT
#include <libintl.h>
#endif
namespace fm11::i18n {
namespace {bool coverage=false;}
void setFontCoverage(bool available) {coverage=available;}
bool fontCoverage() {return coverage;}
void initialize() {
#ifdef FM11_HAVE_GETTEXT
    // Do not change LC_NUMERIC, LC_CTYPE or other guest/host parsing rules.
    std::setlocale(LC_MESSAGES,"");
    std::filesystem::path base;
    if(char* path=SDL_GetBasePath()) {
        base=path;
        SDL_free(path);
    }
    // Installed/AppImage: usr/bin -> usr/share/locale.
    // Build tree: fm11-sdl and locale/ are siblings.
    auto dir=base/"locale";
    std::error_code ec;
    if(base.empty() || !std::filesystem::is_directory(dir,ec))
        dir=base/"../share/locale";
    ec.clear();
    if(base.empty() || !std::filesystem::is_directory(dir,ec))
        dir=FM11_LOCALE_INSTALL_DIR;
    bindtextdomain("fm11emu",dir.string().c_str());
    bind_textdomain_codeset("fm11emu","UTF-8");
#endif
}
const char* catalogMessage(const char* message) {
#ifdef FM11_HAVE_GETTEXT
    return dgettext("fm11emu",message);
#else
    return message;
#endif
}
const char* translate(const char* message) {
    return coverage?catalogMessage(message):message;
}
}
