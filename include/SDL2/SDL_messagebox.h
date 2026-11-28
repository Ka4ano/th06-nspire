#pragma once
#include "SDL_stdinc.h"
typedef struct SDL_MessageBoxButtonData { Uint32 flags; int buttonid; const char *text; } SDL_MessageBoxButtonData;
typedef struct SDL_MessageBoxColor { Uint8 r, g, b; } SDL_MessageBoxColor;
typedef struct SDL_MessageBoxColorScheme { SDL_MessageBoxColor colors[5]; } SDL_MessageBoxColorScheme;
typedef struct SDL_MessageBoxData { Uint32 flags; void *window; const char *title; const char *message; int numbuttons; const SDL_MessageBoxButtonData *buttons; const SDL_MessageBoxColorScheme *colorScheme; } SDL_MessageBoxData;
#define SDL_MESSAGEBOX_ERROR 0x10
#define SDL_MESSAGEBOX_INFORMATION 0x40
#ifdef __cplusplus
extern "C" {
#endif
int SDL_ShowSimpleMessageBox(Uint32 flags, const char *title, const char *message, void *window);
int SDL_ShowMessageBox(const SDL_MessageBoxData *data, int *buttonid);
#ifdef __cplusplus
}
#endif
