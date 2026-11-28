#pragma once
#include "SDL_scancode.h"
#ifdef __cplusplus
extern "C" {
#endif
const Uint8 *SDL_GetKeyboardState(int *numkeys);
#ifdef __cplusplus
}
#endif
