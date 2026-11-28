#pragma once
#include "SDL_stdinc.h"
typedef struct SDL_RWops { const void *data; int size; int pos; } SDL_RWops;
#ifdef __cplusplus
extern "C" {
#endif
SDL_RWops *SDL_RWFromConstMem(const void *mem, int size);
#ifdef __cplusplus
}
#endif
