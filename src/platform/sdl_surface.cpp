/* Minimal software SDL_Surface implementation for the th06 Nspire port.
 * Only the formats the game actually asks for are supported. */

#include <SDL2/SDL.h>

#include <cstddef>
#include <cstdlib>
#include <cstring>

unsigned g_SurfBytes = 0;

static int BytesPerPixelOfFormat(SDL_PixelFormatEnum format)
{
    switch (format)
    {
    case SDL_PIXELFORMAT_RGBA32: /* == ABGR8888 */
    case SDL_PIXELFORMAT_ARGB8888:
        return 4;
    case SDL_PIXELFORMAT_RGBA4444:
    case SDL_PIXELFORMAT_RGBA5551:
    case SDL_PIXELFORMAT_RGB565:
        return 2;
    case SDL_PIXELFORMAT_RGB24:
        return 3;
    default:
        return 0;
    }
}

SDL_Surface *SDL_CreateRGBSurfaceWithFormat(Uint32 flags, int w, int h, int depth, Uint32 format)
{
    (void)depth;
    int bpp = BytesPerPixelOfFormat((SDL_PixelFormatEnum)format);
    if (bpp == 0 || w <= 0 || h <= 0)
    {
        return NULL;
    }

    SDL_Surface *surface = (SDL_Surface *)std::calloc(1, sizeof(SDL_Surface));
    if (surface == NULL)
    {
        return NULL;
    }

    SDL_PixelFormat *fmt = (SDL_PixelFormat *)std::calloc(1, sizeof(SDL_PixelFormat));
    if (fmt == NULL)
    {
        std::free(surface);
        return NULL;
    }

    fmt->format = (SDL_PixelFormatEnum)format;
    fmt->BytesPerPixel = (Uint8)bpp;
    fmt->BitsPerPixel = (Uint8)(bpp * 8);

    surface->flags = flags;
    surface->format = fmt;
    surface->w = w;
    surface->h = h;
    surface->pitch = w * bpp;
    surface->pixels = std::calloc(1, (size_t)surface->pitch * h);
    g_SurfBytes += (unsigned)((size_t)w * (size_t)h * (size_t)bpp);
    surface->refcount = 1;

    if (surface->pixels == NULL)
    {
        std::free(fmt);
        std::free(surface);
        return NULL;
    }

    return surface;
}

SDL_Surface *SDL_ConvertSurfaceFormat(SDL_Surface *src, Uint32 format, Uint32 flags)
{
    if (src == NULL)
    {
        return NULL;
    }
    if ((Uint32)src->format->format == format)
    {
        /* Upstream SDL always returns a new surface; callers free the source
         * right after, so aliasing here would hand back freed memory. */
        SDL_Surface *same = SDL_CreateRGBSurfaceWithFormat(flags, src->w, src->h, src->format->BitsPerPixel, format);
        if (same == NULL)
        {
            return NULL;
        }
        for (int y = 0; y < src->h; y++)
        {
            const Uint8 *s = (const Uint8 *)src->pixels + (size_t)y * src->pitch;
            Uint8 *d = (Uint8 *)same->pixels + (size_t)y * same->pitch;
            for (int x = 0; x < src->w * src->format->BytesPerPixel; x++)
            {
                d[x] = s[x];
            }
        }
        return same;
    }

    SDL_Surface *dst = SDL_CreateRGBSurfaceWithFormat(flags, src->w, src->h, BytesPerPixelOfFormat((SDL_PixelFormatEnum)format) * 8, format);
    if (dst == NULL)
    {
        return NULL;
    }

    const Uint8 *srcRow = (const Uint8 *)src->pixels;
    Uint8 *dstRow = (Uint8 *)dst->pixels;
    const int srcBpp = src->format->BytesPerPixel;
    const int dstBpp = dst->format->BytesPerPixel;
    const bool dstIs16 = dstBpp == 2;

    for (int y = 0; y < src->h; y++)
    {
        const Uint8 *s = srcRow;
        Uint8 *d = dstRow;
        for (int x = 0; x < src->w; x++)
        {
            Uint8 r = 0, g = 0, b = 0, a = 255;

            if (srcBpp == 4)
            {
                /* RGBA32 (== ABGR8888 in memory: R,G,B,A bytes) */
                r = s[0];
                g = s[1];
                b = s[2];
                a = s[3];
            }
            else if (srcBpp == 3)
            {
                r = s[0];
                g = s[1];
                b = s[2];
            }
            else if (srcBpp == 2)
            {
                /* Assume 565 source */
                Uint16 v = (Uint16)(s[0] | (s[1] << 8));
                r = (Uint8)(((v >> 11) & 0x1F) << 3);
                g = (Uint8)(((v >> 5) & 0x3F) << 2);
                b = (Uint8)((v & 0x1F) << 3);
            }

            if (dstIs16)
            {
                Uint16 out;
                switch (dst->format->format)
                {
                case SDL_PIXELFORMAT_RGB565:
                    out = (Uint16)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
                    break;
                case SDL_PIXELFORMAT_RGBA4444: /* ARGB4444 in memory */
                    out = (Uint16)(((a >> 4) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4));
                    break;
                case SDL_PIXELFORMAT_RGBA5551: /* ARGB1555 in memory */
                    out = (Uint16)(((a >> 7) << 15) | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
                    break;
                default:
                    out = 0;
                    break;
                }
                d[0] = (Uint8)(out & 0xFF);
                d[1] = (Uint8)(out >> 8);
            }
            else
            {
                d[0] = r;
                d[1] = g;
                d[2] = b;
                if (dstBpp == 4)
                {
                    d[3] = a;
                }
            }

            s += srcBpp;
            d += dstBpp;
        }
        srcRow += src->pitch;
        dstRow += dst->pitch;
    }

    return dst;
}

void SDL_FreeSurface(SDL_Surface *s)
{
    if (s == NULL)
    {
        return;
    }
    if (s->pixels != NULL)
    {
        g_SurfBytes -= (unsigned)((size_t)s->pitch * (size_t)s->h);
        std::free(s->pixels);
    }
    if (s->format != NULL)
    {
        std::free(s->format);
    }
    std::free(s);
}

int SDL_LockSurface(SDL_Surface *s)
{
    (void)s;
    return 0;
}

void SDL_UnlockSurface(SDL_Surface *s)
{
    (void)s;
}

int SDL_BlitScaled(SDL_Surface *src, const SDL_Rect *srcRect, SDL_Surface *dst, SDL_Rect *dstRect)
{
    if (src == NULL || dst == NULL)
    {
        return -1;
    }

    SDL_Rect sr = srcRect != NULL ? *srcRect : (SDL_Rect){0, 0, src->w, src->h};
    SDL_Rect dr = dstRect != NULL ? *dstRect : (SDL_Rect){0, 0, dst->w, dst->h};

    if (sr.w <= 0 || sr.h <= 0 || dr.w <= 0 || dr.h <= 0)
    {
        return -1;
    }

    const int srcBpp = src->format->BytesPerPixel;
    const int dstBpp = dst->format->BytesPerPixel;

    for (int y = 0; y < dr.h; y++)
    {
        int sy = sr.y + (y * sr.h) / dr.h;
        if (sy >= src->h)
        {
            sy = src->h - 1;
        }
        const Uint8 *sRow = (const Uint8 *)src->pixels + (size_t)sy * src->pitch;
        Uint8 *dRow = (Uint8 *)dst->pixels + (size_t)(dr.y + y) * dst->pitch;

        for (int x = 0; x < dr.w; x++)
        {
            int sx = sr.x + (x * sr.w) / dr.w;
            if (sx >= src->w)
            {
                sx = src->w - 1;
            }
            std::memcpy(dRow + (size_t)(dr.x + x) * dstBpp, sRow + (size_t)sx * srcBpp,
                        (size_t)(srcBpp < dstBpp ? srcBpp : dstBpp));
        }
    }

    return 0;
}

/* ---- SDL_image stubs: the real decoder lands with the offline texture pack ---- */

extern "C" int IMG_Init(int flags)
{
    (void)flags;
    return 0;
}

extern "C" void IMG_Quit(void)
{
}

SDL_Surface *NspDecodePng(const unsigned char *data, std::size_t size);
SDL_Surface *NspDecodeJpeg(const unsigned char *data, std::size_t size);

extern "C" SDL_Surface *IMG_Load_RW(SDL_RWops *src, int freesrc)
{
    (void)freesrc;
    if (src == NULL || src->data == NULL)
    {
        return NULL;
    }
    const unsigned char *bytes = (const unsigned char *)src->data;
    /* Sniff the container: TH06 mixes .png and .jpg inside the same .DAT files. */
    if (src->size >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8)
    {
        return NspDecodeJpeg(bytes, (std::size_t)src->size);
    }
    return NspDecodePng(bytes, (std::size_t)src->size);
}

extern "C" SDL_RWops *SDL_RWFromConstMem(const void *mem, int size)
{
    static SDL_RWops rw;
    rw.data = mem;
    rw.size = size;
    rw.pos = 0;
    return &rw;
}

SDL_Surface *SDL_CreateRGBSurfaceWithFormatFrom(void *pixels, int width, int height, int depth, int pitch,
                                                Uint32 format)
{
    (void)depth;
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, depth, format);
    if (surface == NULL)
    {
        return NULL;
    }
    if (surface->pixels != NULL)
    {
        std::free(surface->pixels);
    }
    surface->pixels = pixels;
    surface->pitch = pitch;
    return surface;
}

int SDL_SoftStretchLinear(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst, const SDL_Rect *dstrect)
{
    SDL_Rect dr;
    if (dstrect != NULL)
    {
        dr = *dstrect;
    }
    else
    {
        dr = (SDL_Rect){0, 0, dst->w, dst->h};
    }
    return SDL_BlitScaled(src, srcrect, dst, &dr);
}
