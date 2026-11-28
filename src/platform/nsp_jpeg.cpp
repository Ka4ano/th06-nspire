/* nsp_jpeg.cpp - minimal baseline JPEG decoder for the Nspire port.
 *
 * Scope: SOF0 baseline sequential, 8-bit precision, 1 or 3 components,
 * arbitrary sampling factors (4:4:4, 4:2:2, 4:2:0, 4:1:1), restart intervals.
 * Not supported: progressive, arithmetic coding, lossless, CMYK/YCCK (4 comps).
 *
 * Output: SDL_Surface with RGBA32 pixel layout (bytes R,G,B,A).
 */

#include "nsp_jpeg.h"

#include <SDL2/SDL.h>

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace
{
const int kZigZag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

struct HuffTable
{
    int mincode[17];
    int maxcode[17];
    int valptr[17];
    unsigned char vals[256];
};

struct Component
{
    int id;
    int hs, vs;      /* sampling factors */
    int tq;          /* quantisation table id */
    int td, ta;      /* huffman table ids */
    int blocksPerLine, blocksPerColumn;
    int stride;      /* in samples, padded to block size */
    unsigned char *plane;
};

struct Decoder
{
    const unsigned char *data;
    std::size_t size;
    std::size_t pos;

    unsigned int bitBuf;
    int bitCnt;

    int width, height;
    int ncomp;
    int maxHs, maxVs;
    int mcusX, mcusY;
    int restartInterval;
    int restartLeft;

    unsigned short quant[4][64];
    HuffTable dc[4];
    HuffTable ac[4];

    Component comp[4];
    int predictor[4];

    int eobrun;
};

/* ---------------------------------------------------------------- bit input */

void FillBits(Decoder &d)
{
    while (d.bitCnt <= 24)
    {
        unsigned int byte = 0;
        if (d.pos < d.size)
        {
            byte = d.data[d.pos++];
            if (byte == 0xFF)
            {
                /* Byte stuffing: 0xFF00 means literal 0xFF, other 0xFFxx are markers
                 * and must not be consumed as entropy data. */
                unsigned int next = (d.pos < d.size) ? d.data[d.pos] : 0;
                if (next == 0x00)
                {
                    d.pos++;
                }
                else
                {
                    byte = 0;
                    d.pos--; /* leave the marker for the marker parser */
                }
            }
        }
        d.bitBuf |= byte << (24 - d.bitCnt);
        d.bitCnt += 8;
    }
}

int GetBits(Decoder &d, int n)
{
    if (n == 0)
    {
        return 0;
    }
    if (d.bitCnt < n)
    {
        FillBits(d);
    }
    int v = (int)(d.bitBuf >> (32 - n));
    d.bitBuf <<= n;
    d.bitCnt -= n;
    return v;
}

int GetBit(Decoder &d)
{
    if (d.bitCnt < 1)
    {
        FillBits(d);
    }
    int v = (int)(d.bitBuf >> 31);
    d.bitBuf <<= 1;
    d.bitCnt -= 1;
    return v;
}

int DecodeHuff(Decoder &d, const HuffTable &t)
{
    int code = 0;
    for (int l = 1; l <= 16; l++)
    {
        code = (code << 1) | GetBit(d);
        if (t.maxcode[l] >= 0 && code <= t.maxcode[l])
        {
            return t.vals[t.valptr[l] + code - t.mincode[l]];
        }
    }
    return 0;
}

int Extend(int v, int n)
{
    return (v < (1 << (n - 1))) ? v - (1 << n) + 1 : v;
}

/* -------------------------------------------------------------- IDCT helper */

struct IdctTables
{
    float cosTable[8][8];
    bool ready = false;
};

IdctTables &GetIdctTables()
{
    static IdctTables t;
    if (!t.ready)
    {
        for (int x = 0; x < 8; x++)
        {
            for (int u = 0; u < 8; u++)
            {
                const double pi = 3.14159265358979323846;
                double c = (u == 0) ? (1.0 / std::sqrt(2.0)) : 1.0;
                t.cosTable[x][u] = (float)(c * std::cos((2 * x + 1) * u * pi / 16.0) * 0.5);
            }
        }
        t.ready = true;
    }
    return t;
}

/* Separable float IDCT: rows first, then columns. */
void Idct8x8(float *blk, unsigned char *out, int outStride)
{
    IdctTables &t = GetIdctTables();
    float tmp[64];

    for (int y = 0; y < 8; y++)
    {
        for (int x = 0; x < 8; x++)
        {
            float sum = 0.0f;
            for (int u = 0; u < 8; u++)
            {
                sum += blk[y * 8 + u] * t.cosTable[x][u];
            }
            tmp[y * 8 + x] = sum;
        }
    }

    for (int x = 0; x < 8; x++)
    {
        for (int y = 0; y < 8; y++)
        {
            float sum = 0.0f;
            for (int v = 0; v < 8; v++)
            {
                sum += tmp[v * 8 + x] * t.cosTable[y][v];
            }
            int s = (int)(sum + 128.5f);
            if (s < 0)
            {
                s = 0;
            }
            if (s > 255)
            {
                s = 255;
            }
            out[y * outStride + x] = (unsigned char)s;
        }
    }
}

/* --------------------------------------------------------- entropy decoding */

bool DecodeBlock(Decoder &d, Component &c, int bx, int by)
{
    float blk[64];
    std::memset(blk, 0, sizeof(blk));

    int t = DecodeHuff(d, d.dc[c.td]);
    int diff = 0;
    if (t != 0)
    {
        diff = Extend(GetBits(d, t), t);
    }
    d.predictor[c.id] += diff;
    blk[0] = (float)d.predictor[c.id] * (float)d.quant[c.tq][0];

    for (int k = 1; k < 64;)
    {
        int rs = DecodeHuff(d, d.ac[c.ta]);
        int s = rs & 15;
        int r = rs >> 4;
        if (s == 0)
        {
            if (r != 15)
            {
                d.eobrun = (1 << r) - 1;
                if (r != 0)
                {
                    d.eobrun += GetBits(d, r);
                }
                break;
            }
            k += 16;
            continue;
        }
        k += r;
        if (k > 63)
        {
            break;
        }
        int v = Extend(GetBits(d, s), s);
        blk[kZigZag[k]] = (float)v * (float)d.quant[c.tq][kZigZag[k]];
        k++;
    }

    Idct8x8(blk, c.plane + by * 8 * c.stride + bx * 8, c.stride);
    return true;
}

void DecodeRestart(Decoder &d)
{
    for (int i = 0; i < 4; i++)
    {
        d.predictor[i] = 0;
    }
    d.eobrun = 0;
    /* Align to the next marker, then skip RSTn. */
    d.bitBuf = 0;
    d.bitCnt = 0;
    while (d.pos + 1 < d.size)
    {
        if (d.data[d.pos] == 0xFF && d.data[d.pos + 1] >= 0xD0 && d.data[d.pos + 1] <= 0xD7)
        {
            d.pos += 2;
            break;
        }
        d.pos++;
    }
}

bool DecodeScan(Decoder &d)
{
    for (int i = 0; i < 4; i++)
    {
        d.predictor[i] = 0;
    }
    d.bitBuf = 0;
    d.bitCnt = 0;
    d.eobrun = 0;
    d.restartLeft = d.restartInterval;

    for (int my = 0; my < d.mcusY; my++)
    {
        for (int mx = 0; mx < d.mcusX; mx++)
        {
            for (int ci = 0; ci < d.ncomp; ci++)
            {
                Component &c = d.comp[ci];
                for (int v = 0; v < c.vs; v++)
                {
                    for (int h = 0; h < c.hs; h++)
                    {
                        DecodeBlock(d, c, mx * c.hs + h, my * c.vs + v);
                        if (d.eobrun > 0)
                        {
                            d.eobrun--;
                        }
                    }
                }
            }
            if (d.restartInterval > 0)
            {
                if (--d.restartLeft == 0)
                {
                    DecodeRestart(d);
                    d.restartLeft = d.restartInterval;
                }
            }
        }
    }
    return true;
}

/* ------------------------------------------------------------ marker parsing */

bool ParseDQT(Decoder &d, const unsigned char *p, int len)
{
    int i = 0;
    while (i < len)
    {
        int pq = p[i] >> 4;
        int tq = p[i] & 15;
        i++;
        if (tq > 3)
        {
            return false;
        }
        for (int k = 0; k < 64; k++)
        {
            if (pq == 0)
            {
                d.quant[tq][kZigZag[k]] = p[i];
                i += 1;
            }
            else
            {
                d.quant[tq][kZigZag[k]] = (unsigned short)((p[i] << 8) | p[i + 1]);
                i += 2;
            }
        }
    }
    return true;
}

bool ParseDHT(Decoder &d, const unsigned char *p, int len)
{
    int i = 0;
    while (i < len)
    {
        int tc = p[i] >> 4;
        int th = p[i] & 15;
        i++;
        if (tc > 1 || th > 3)
        {
            return false;
        }
        int bits[17];
        int total = 0;
        for (int l = 1; l <= 16; l++)
        {
            bits[l] = p[i + l - 1];
            total += bits[l];
        }
        i += 16;
        HuffTable &t = (tc == 0) ? d.dc[th] : d.ac[th];
        for (int k = 0; k < total; k++)
        {
            t.vals[k] = p[i + k];
        }
        i += total;

        int code = 0;
        int k = 0;
        for (int l = 1; l <= 16; l++)
        {
            t.valptr[l] = 0;
            t.mincode[l] = -1;
            t.maxcode[l] = -1;
            if (bits[l] > 0)
            {
                t.valptr[l] = k;
                t.mincode[l] = code;
                code += bits[l];
                k += bits[l];
                t.maxcode[l] = code - 1;
            }
            code <<= 1;
        }
    }
    return true;
}

bool ParseSOF(Decoder &d, const unsigned char *p, int len)
{
    if (len < 6)
    {
        return false;
    }
    int precision = p[0];
    d.height = (p[1] << 8) | p[2];
    d.width = (p[3] << 8) | p[4];
    d.ncomp = p[5];
    if (precision != 8 || d.width <= 0 || d.height <= 0 || d.ncomp < 1 || d.ncomp > 4)
    {
        return false;
    }
    if (len < 6 + d.ncomp * 3)
    {
        return false;
    }

    d.maxHs = 1;
    d.maxVs = 1;
    for (int i = 0; i < d.ncomp; i++)
    {
        Component &c = d.comp[i];
        c.id = p[6 + i * 3];
        c.hs = p[7 + i * 3] >> 4;
        c.vs = p[7 + i * 3] & 15;
        c.tq = p[8 + i * 3];
        if (c.hs < 1 || c.hs > 4 || c.vs < 1 || c.vs > 4 || c.tq > 3)
        {
            return false;
        }
        if (c.hs > d.maxHs)
        {
            d.maxHs = c.hs;
        }
        if (c.vs > d.maxVs)
        {
            d.maxVs = c.vs;
        }
    }

    d.mcusX = (d.width + 8 * d.maxHs - 1) / (8 * d.maxHs);
    d.mcusY = (d.height + 8 * d.maxVs - 1) / (8 * d.maxVs);

    for (int i = 0; i < d.ncomp; i++)
    {
        Component &c = d.comp[i];
        c.blocksPerLine = d.mcusX * c.hs;
        c.blocksPerColumn = d.mcusY * c.vs;
        c.stride = c.blocksPerLine * 8;
        std::size_t bytes = (std::size_t)c.stride * (std::size_t)(c.blocksPerColumn * 8);
        c.plane = (unsigned char *)std::calloc(bytes ? bytes : 1, 1);
        if (c.plane == NULL)
        {
            return false;
        }
    }
    return true;
}

int Clamp255(int v)
{
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

SDL_Surface *BuildRgbaSurface(Decoder &d)
{
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, d.width, d.height, 32, SDL_PIXELFORMAT_RGBA32);
    if (s == NULL)
    {
        return NULL;
    }

    const Component &y = d.comp[0];
    const Component &cb = d.comp[d.ncomp >= 3 ? 1 : 0];
    const Component &cr = d.comp[d.ncomp >= 3 ? 2 : 0];

    for (int py = 0; py < d.height; py++)
    {
        unsigned char *row = (unsigned char *)s->pixels + (std::size_t)py * s->pitch;
        int cy = py * cb.vs / d.maxVs;
        int yy = py * y.vs / d.maxVs;
        for (int px = 0; px < d.width; px++)
        {
            int cx = px * cb.hs / d.maxHs;
            int yx = px * y.hs / d.maxHs;
            int Y = y.plane[yy * y.stride + yx];

            int r, g, b;
            if (d.ncomp >= 3)
            {
                int Cb = cb.plane[cy * cb.stride + cx] - 128;
                int Cr = cr.plane[cy * cr.stride + cx] - 128;
                r = Clamp255(Y + (int)std::lrint(1.40200 * Cr));
                g = Clamp255(Y + (int)std::lrint(-0.34414 * Cb - 0.71414 * Cr));
                b = Clamp255(Y + (int)std::lrint(1.77200 * Cb));
            }
            else
            {
                r = g = b = Y;
            }

            unsigned char *o = row + (std::size_t)px * 4;
            o[0] = (unsigned char)r;
            o[1] = (unsigned char)g;
            o[2] = (unsigned char)b;
            o[3] = 255;
        }
    }
    return s;
}
} // namespace

SDL_Surface *NspDecodeJpeg(const unsigned char *data, std::size_t size)
{
    if (data == NULL || size < 4 || data[0] != 0xFF || data[1] != 0xD8)
    {
        return NULL;
    }

    Decoder d;
    std::memset(&d, 0, sizeof(d));
    d.data = data;
    d.size = size;
    d.pos = 2;
    d.restartInterval = 0;

    bool sawSof = false;
    bool sawSos = false;

    while (d.pos + 1 < d.size)
    {
        if (data[d.pos] != 0xFF)
        {
            d.pos++;
            continue;
        }
        unsigned char marker = data[d.pos + 1];
        d.pos += 2;

        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7))
        {
            continue;
        }
        if (marker == 0xD9)
        {
            break;
        }
        if (d.pos + 1 >= d.size)
        {
            break;
        }

        int len = (data[d.pos] << 8) | data[d.pos + 1];
        if (len < 2 || d.pos + len > d.size)
        {
            break;
        }
        const unsigned char *payload = data + d.pos + 2;
        int plen = len - 2;

        switch (marker)
        {
        case 0xC0: /* SOF0 baseline */
            if (!ParseSOF(d, payload, plen))
            {
                goto fail;
            }
            sawSof = true;
            break;
        case 0xC1: /* SOF1 extended sequential, same layout as baseline */
            if (!ParseSOF(d, payload, plen))
            {
                goto fail;
            }
            sawSof = true;
            break;
        case 0xC2:
        case 0xC3:
        case 0xC5:
        case 0xC6:
        case 0xC7:
        case 0xC9: /* progressive / lossless / arithmetic: unsupported */
            goto fail;
        case 0xC4:
            if (!ParseDHT(d, payload, plen))
            {
                goto fail;
            }
            break;
        case 0xDB:
            if (!ParseDQT(d, payload, plen))
            {
                goto fail;
            }
            break;
        case 0xDD:
            if (plen >= 2)
            {
                d.restartInterval = (payload[0] << 8) | payload[1];
            }
            break;
        case 0xDA: /* SOS: parse component selectors, then decode entropy data */
        {
            if (!sawSof || plen < 1)
            {
                goto fail;
            }
            int ns = payload[0];
            for (int i = 0; i < ns; i++)
            {
                int cid = payload[1 + i * 2];
                int tables = payload[2 + i * 2];
                for (int c = 0; c < d.ncomp; c++)
                {
                    if (d.comp[c].id == cid)
                    {
                        d.comp[c].td = tables >> 4;
                        d.comp[c].ta = tables & 15;
                    }
                }
            }
            d.pos += len;
            if (!DecodeScan(d))
            {
                goto fail;
            }
            sawSos = true;
            /* Only the first scan matters for baseline; stop here. */
            goto done;
        }
        default:
            break;
        }

        d.pos += len;
    }

done:
    if (!sawSof || !sawSos)
    {
        goto fail;
    }
    {
        SDL_Surface *s = BuildRgbaSurface(d);
        for (int i = 0; i < 4; i++)
        {
            if (d.comp[i].plane != NULL)
            {
                std::free(d.comp[i].plane);
            }
        }
        return s;
    }

fail:
    for (int i = 0; i < 4; i++)
    {
        if (d.comp[i].plane != NULL)
        {
            std::free(d.comp[i].plane);
        }
    }
    return NULL;
}
