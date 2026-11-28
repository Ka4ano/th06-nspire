#pragma once
#include "SDL_surface.h"
typedef struct SDL_Window SDL_Window;
typedef void *SDL_GLContext;
#define SDL_WINDOWPOS_UNDEFINED 0x1FFF0000u
#define SDL_WINDOWPOS_CENTERED  0x2FFF0000u
enum { SDL_WINDOW_FULLSCREEN=1, SDL_WINDOW_OPENGL=2, SDL_WINDOW_SHOWN=4, SDL_WINDOW_HIDDEN=8,
       SDL_WINDOW_BORDERLESS=16, SDL_WINDOW_RESIZABLE=32, SDL_WINDOW_FULLSCREEN_DESKTOP=0x1001 };

#define SDL_DISABLE 0
#define SDL_ENABLE 1

#ifdef __cplusplus
extern "C" {
#endif
int SDL_ShowCursor(int toggle);
#ifdef __cplusplus
}
#endif
