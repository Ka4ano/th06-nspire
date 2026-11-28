#include "nsp_inflate.h"

#include <SDL2/SDL.h>

#include <cstdlib>
#include <cstring>

namespace
{

unsigned int ReadBE32(const unsigned char *p)
{
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) | ((unsigned int)p[2] << 8) | (unsigned int)p[3];
}

bool ChunkTypeIs(const unsigned char *type, const char *name)
{
    return std::memcmp(type, name, 4) == 0;
}

int Paeth(int a, int b, int c)
{
    int p = a + b - c;
    int pa = p > a ? p - a : a - p;
    int pb = p > b ? p - b : b - p;
    int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc)
    {
        return a;
    }
    if (pb <= pc)
    {
        return b;
    }
    return c;
}

} // namespace

/* Decodes a PNG image into a freshly allocated RGBA32 (byte order R,G,B,A)
 * buffer. Returns NULL on any unsupported/corrupt input. */
SDL_Surface *NspDecodePng(const unsigned char *data, std::size_t size)
{
    static const unsigned char kSignature[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

    if (data == NULL || size < 8 || std::memcmp(data, kSignature, 8) != 0)
    {
        return NULL;
    }

    unsigned int width = 0;
    unsigned int height = 0;
    int bitDepth = 0;
    int colorType = -1;
    int interlace = 0;
    const unsigned char *palette = NULL;
    unsigned int paletteEntries = 0;
    const unsigned char *transparency = NULL;
    unsigned int transparencyLen = 0;
    unsigned char *idat = NULL;
    std::size_t idatLen = 0;
    std::size_t idatCap = 0;
    bool sawHeader = false;

    std::size_t pos = 8;
    while (pos + 8 <= size)
    {
        unsigned int length = ReadBE32(data + pos);
        const unsigned char *type = data + pos + 4;
        const unsigned char *chunkData = data + pos + 8;
        if (pos + 12 + length > size)
        {
            break;
        }

        if (ChunkTypeIs(type, "IHDR") && length >= 13)
        {
            width = ReadBE32(chunkData);
            height = ReadBE32(chunkData + 4);
            bitDepth = chunkData[8];
            colorType = chunkData[9];
            interlace = chunkData[12];
            sawHeader = true;
        }
        else if (ChunkTypeIs(type, "PLTE"))
        {
            palette = chunkData;
            paletteEntries = length / 3;
        }
        else if (ChunkTypeIs(type, "tRNS"))
        {
            transparency = chunkData;
            transparencyLen = length;
        }
        else if (ChunkTypeIs(type, "IDAT"))
        {
            if (idatLen + length > idatCap)
            {
                std::size_t newCap = (idatLen + length) * 2 + 1024;
                unsigned char *grown = (unsigned char *)std::realloc(idat, newCap);
                if (grown == NULL)
                {
                    std::free(idat);
                    return NULL;
                }
                idat = grown;
                idatCap = newCap;
            }
            std::memcpy(idat + idatLen, chunkData, length);
            idatLen += length;
        }
        else if (ChunkTypeIs(type, "IEND"))
        {
            break;
        }

        pos += 12 + length;
    }

    if (!sawHeader || width == 0 || height == 0 || idat == NULL || interlace != 0)
    {
        std::free(idat);
        return NULL;
    }

    int channels;
    switch (colorType)
    {
    case 0:
        channels = 1;
        break;
    case 2:
        channels = 3;
        break;
    case 3:
        channels = 1;
        break;
    case 4:
        channels = 2;
        break;
    case 6:
        channels = 4;
        break;
    default:
        std::free(idat);
        return NULL;
    }

    if (colorType == 3 && palette == NULL)
    {
        std::free(idat);
        return NULL;
    }

    const std::size_t stride = ((std::size_t)width * channels * bitDepth + 7) / 8;
    const std::size_t rawSize = (stride + 1) * height;

    unsigned char *raw = (unsigned char *)std::malloc(rawSize);
    if (raw == NULL)
    {
        std::free(idat);
        return NULL;
    }

    std::size_t produced = 0;
    if (!NspZlibDecompress(idat, idatLen, raw, rawSize, &produced) || produced < rawSize)
    {
        std::free(raw);
        std::free(idat);
        return NULL;
    }
    std::free(idat);

    /* Undo the per-scanline filters in place. */
    const std::size_t filterBpp = (std::size_t)((channels * bitDepth + 7) / 8);
    const std::size_t fixedBpp = filterBpp == 0 ? 1 : filterBpp;

    for (unsigned int y = 0; y < height; y++)
    {
        unsigned char *row = raw + y * (stride + 1);
        int filter = row[0];
        unsigned char *cur = row + 1;
        unsigned char *prev = y > 0 ? raw + (y - 1) * (stride + 1) + 1 : NULL;

        for (std::size_t x = 0; x < stride; x++)
        {
            int a = x >= fixedBpp ? cur[x - fixedBpp] : 0;
            int b = prev != NULL ? prev[x] : 0;
            int c = (prev != NULL && x >= fixedBpp) ? prev[x - fixedBpp] : 0;
            switch (filter)
            {
            case 0:
                break;
            case 1:
                cur[x] = (unsigned char)(cur[x] + a);
                break;
            case 2:
                cur[x] = (unsigned char)(cur[x] + b);
                break;
            case 3:
                cur[x] = (unsigned char)(cur[x] + ((a + b) >> 1));
                break;
            case 4:
                cur[x] = (unsigned char)(cur[x] + Paeth(a, b, c));
                break;
            default:
                std::free(raw);
                return NULL;
            }
        }
    }

    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, (int)width, (int)height, 32, SDL_PIXELFORMAT_RGBA32);
    if (surface == NULL)
    {
        std::free(raw);
        return NULL;
    }

    unsigned char *dst = (unsigned char *)surface->pixels;

    for (unsigned int y = 0; y < height; y++)
    {
        const unsigned char *row = raw + y * (stride + 1) + 1;
        unsigned char *out = dst + (std::size_t)y * surface->pitch;

        for (unsigned int x = 0; x < width; x++)
        {
            unsigned int r = 0, g = 0, b = 0, a = 255;
            const unsigned char *p = row + ((std::size_t)x * channels * bitDepth) / 8;

            if (bitDepth == 8)
            {
                switch (colorType)
                {
                case 0:
                {
                    r = g = b = p[0];
                    if (transparencyLen >= 2 && p[0] == transparency[1])
                    {
                        a = 0;
                    }
                    break;
                }
                case 2:
                    r = p[0];
                    g = p[1];
                    b = p[2];
                    break;
                case 3:
                {
                    unsigned int index = p[0];
                    if (index < paletteEntries)
                    {
                        r = palette[index * 3 + 0];
                        g = palette[index * 3 + 1];
                        b = palette[index * 3 + 2];
                    }
                    if (index < transparencyLen)
                    {
                        a = transparency[index];
                    }
                    break;
                }
                case 4:
                    r = g = b = p[0];
                    a = p[1];
                    break;
                case 6:
                    r = p[0];
                    g = p[1];
                    b = p[2];
                    a = p[3];
                    break;
                }
            }
            else if (bitDepth == 16)
            {
                switch (colorType)
                {
                case 0:
                    r = g = b = p[0];
                    break;
                case 2:
                    r = p[0];
                    g = p[2];
                    b = p[4];
                    break;
                case 4:
                    r = g = b = p[0];
                    a = p[2];
                    break;
                case 6:
                    r = p[0];
                    g = p[2];
                    b = p[4];
                    a = p[6];
                    break;
                default:
                    break;
                }
            }
            else /* 1, 2, 4 bit: palette or grayscale */
            {
                /* 'p' already advanced by x*bits/8, so index from the row start. */
                std::size_t bitPos = (std::size_t)x * bitDepth;
                std::size_t byteIndex = bitPos >> 3;
                unsigned int shift = (unsigned int)(8 - bitDepth - (bitPos & 7));
                unsigned int sample = byteIndex < stride
                                          ? (unsigned int)((row[byteIndex] >> shift) & ((1u << bitDepth) - 1u))
                                          : 0u;

                if (colorType == 3)
                {
                    if (sample < paletteEntries)
                    {
                        r = palette[sample * 3 + 0];
                        g = palette[sample * 3 + 1];
                        b = palette[sample * 3 + 2];
                    }
                    if (sample < transparencyLen)
                    {
                        a = transparency[sample];
                    }
                }
                else
                {
                    unsigned int scaled = sample * 255u / ((1u << bitDepth) - 1u);
                    r = g = b = scaled;
                }
            }

            out[x * 4 + 0] = (unsigned char)r;
            out[x * 4 + 1] = (unsigned char)g;
            out[x * 4 + 2] = (unsigned char)b;
            out[x * 4 + 3] = (unsigned char)a;
        }
    }

    std::free(raw);
    return surface;
}
