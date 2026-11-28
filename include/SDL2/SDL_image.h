#pragma once
#include "SDL_surface.h"
#include "SDL_rwops.h"
#define IMG_INIT_JPG 0x1
#define IMG_INIT_PNG 0x2
#ifdef __cplusplus
extern "C" {
#endif
int IMG_Init(int flags);
void IMG_Quit(void);
SDL_Surface *IMG_Load_RW(SDL_RWops *src, int freesrc);
#ifdef __cplusplus
}
#endif
