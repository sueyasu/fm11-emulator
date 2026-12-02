#pragma once
namespace fm11::i18n {
// Call once on the GUI thread before constructing any GUI contexts.
void initialize();
// Disable localized GUI text if the selected atlas cannot display it.
void setFontCoverage(bool available);
bool fontCoverage();
// Bypass the coverage gate when checking glyphs in a candidate atlas.
const char* catalogMessage(const char* message);
// English msgid fallback if gettext/catalog/locale is unavailable.
const char* translate(const char* message);
}
