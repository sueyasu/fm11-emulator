#pragma once
#include <SDL.h>

// Non-modal native transient relationship, not SDL_SetWindowModalFor:
// that API can disable parent input on some SDL implementations.
void showAuxiliaryWindow(SDL_Window* window,SDL_Window* parent);
