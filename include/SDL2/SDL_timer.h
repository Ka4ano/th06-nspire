#pragma once
#include "SDL_stdinc.h"
#ifdef __cplusplus
extern "C" {
#endif
Uint32 SDL_GetTicks(void);
void SDL_Delay(Uint32 ms);
Uint64 SDL_GetPerformanceCounter(void);
Uint64 SDL_GetPerformanceFrequency(void);
#ifdef __cplusplus
}
#endif
