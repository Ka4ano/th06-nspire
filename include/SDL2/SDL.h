#pragma once
#include "SDL_stdinc.h"
#include "SDL_endian.h"
#include "SDL_pixels.h"
#include "SDL_surface.h"
#include "SDL_rwops.h"
#include "SDL_video.h"
#include "SDL_timer.h"
#include "SDL_events.h"
#include "SDL_keyboard.h"
#include "SDL_scancode.h"
#include "SDL_audio.h"
#include "SDL_gamecontroller.h"
#include "SDL_messagebox.h"
#define SDL_INIT_TIMER 0x1
#define SDL_INIT_AUDIO 0x10
#define SDL_INIT_VIDEO 0x20
#define SDL_INIT_GAMECONTROLLER 0x2000
#define SDL_INIT_EVERYTHING 0xF231
#ifdef __cplusplus
extern "C" {
#endif
int SDL_Init(Uint32 flags);
void SDL_Quit(void);
#ifdef __cplusplus
}
#endif
