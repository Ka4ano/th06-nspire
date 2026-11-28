#pragma once
#include "SDL_stdinc.h"
#define SDL_LIL_ENDIAN 1234
#define SDL_BIG_ENDIAN 4321
#define SDL_BYTEORDER SDL_LIL_ENDIAN
#define SDL_FLOATWORDORDER SDL_LIL_ENDIAN
static inline constexpr Uint16 SDL_Swap16(Uint16 x){ return (Uint16)((Uint16)(x<<8)|(Uint16)(x>>8)); }
static inline constexpr Uint32 SDL_Swap32(Uint32 x){ return (Uint32)((x<<24)|((x<<8)&0x00FF0000u)|((x>>8)&0x0000FF00u)|(x>>24)); }
static inline constexpr Uint64 SDL_Swap64(Uint64 x){ return ((Uint64)SDL_Swap32((Uint32)x)<<32)|(Uint64)SDL_Swap32((Uint32)(x>>32)); }
