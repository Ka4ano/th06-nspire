#pragma once

#include <cstddef>

struct SDL_Surface;

/* Minimal baseline JPEG decoder. Returns an RGBA32 SDL_Surface, or NULL. */
SDL_Surface *NspDecodeJpeg(const unsigned char *data, std::size_t size);
