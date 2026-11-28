#pragma once
#include "SDL_stdinc.h"
typedef union SDL_Event { Uint32 type; } SDL_Event;
#define SDL_QUIT 0x100

#ifdef __cplusplus
extern "C" {
#endif
int SDL_PollEvent(SDL_Event *event);
int SDL_WaitEvent(SDL_Event *event);
#ifdef __cplusplus
}
#endif
