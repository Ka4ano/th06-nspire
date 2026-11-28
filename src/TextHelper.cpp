#include "TextHelper.hpp"
#include "GameErrorContext.hpp"
#include "GameWindow.hpp"
#include "Supervisor.hpp"
#include "platform/nsp_platform.h"

#include <cstring>

/* TextHelper on the Nspire.
 *
 * The original rasterised strings with SDL_ttf into an RGBA surface and then
 * stretched them into a game texture. This port has no FreeType, so strings
 * are drawn with the 12x12 bitmap font that already ships for the pause
 * dialog (tns/v24_font/font_data.h, exposed through nsp_ui.h).
 *
 * The string is rasterised into a scratch A4R4G4B4 buffer and pushed straight
 * into the target texture with SetTextureSubImage4444, which keeps alpha. The
 * generic sub-image upload marks the texture opaque, and that is what used to
 * paint stage dialogue as a solid black bar. */

#include <cstdlib>
#include <cstring>

#include "TextHelper.hpp"
#include "GameErrorContext.hpp"
#include "GameWindow.hpp"
#include "Supervisor.hpp"
#include "graphics/NspireGfx.hpp"
#include "platform/nsp_platform.h"
#include "platform/nsp_ui.h"

static u16 *s_scratch;
static size_t s_scratchPixels;

static inline u16 NspTo4444(ZunColor color)
{
    const u32 r = (color >> 16) & 0xFFu;
    const u32 g = (color >> 8) & 0xFFu;
    const u32 b = color & 0xFFu;
    u32 a = (color >> 24) & 0xFFu;
    if (a == 0)
    {
        a = 0xFFu;
    }
    return (u16)(((a >> 4) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4));
}

/* Blend one glyph into the scratch buffer; `bits` is 18 bytes of 12x12. */
static void NspBlitGlyph(u16 *dst, i32 dstW, i32 dstH, i32 x, i32 y, i32 gw, i32 gh, const u8 *bits, u16 color)
{
    for (i32 gy = 0; gy < gh; gy++)
    {
        const i32 py = y + gy;
        if (py < 0 || py >= dstH)
        {
            continue;
        }
        for (i32 gx = 0; gx < gw; gx++)
        {
            const i32 px = x + gx;
            if (px < 0 || px >= dstW)
            {
                continue;
            }
            const u32 bit = (u32)(gy * gw + gx);
            if ((bits[bit >> 3] & (u8)(0x80u >> (bit & 7u))) == 0)
            {
                continue;
            }
            dst[(size_t)py * (size_t)dstW + (size_t)px] = color;
        }
    }
}

/* Decode one UTF-8 sequence; returns the codepoint and advances *p. */
static u32 NspDecodeUtf8(const char **p)
{
    const u8 *s = (const u8 *)*p;
    if (s[0] < 0x80)
    {
        *p += 1;
        return s[0];
    }
    u32 cp;
    i32 extra;
    if ((s[0] & 0xE0) == 0xC0) { cp = s[0] & 0x1Fu; extra = 1; }
    else if ((s[0] & 0xF0) == 0xE0) { cp = s[0] & 0x0Fu; extra = 2; }
    else if ((s[0] & 0xF8) == 0xF0) { cp = s[0] & 0x07u; extra = 3; }
    else { *p += 1; return 0xFFFDu; }
    for (i32 i = 1; i <= extra; i++)
    {
        if ((s[i] & 0xC0) != 0x80)
        {
            *p += 1;
            return 0xFFFDu;
        }
        cp = (cp << 6) | (u32)(s[i] & 0x3Fu);
    }
    *p += extra + 1;
    return cp;
}

static void NspDrawPass(u16 *dst, i32 dstW, i32 dstH, i32 x0, i32 y0, i32 fontWidth, i32 gw, i32 gh, u16 color,
                        const char *text, i32 shadowDx, i32 shadowDy)
{
    i32 penX = x0;
    const char *p = text;

    while (*p != '\0')
    {
        const u32 cp = NspDecodeUtf8(&p);
        const u8 *bits = NspUiGlyphBits(cp);

        if (bits != NULL)
        {
            NspBlitGlyph(dst, dstW, dstH, penX + shadowDx, y0 + shadowDy, gw, gh, bits, color);
        }
        penX += fontWidth;
    }
}

TextHelper::TextHelper()
{
    this->width = 0;
    this->height = 0;
    this->imageSizeInBytes = 0;
    this->imageWidthInBytes = 0;
    this->buffer = NULL;
}

TextHelper::~TextHelper()
{
}

ZunResult TextHelper::CreateTextBuffer()
{
    g_TextBufferSurface = NULL;
    return ZUN_SUCCESS;
}

void TextHelper::ReleaseTextBuffer()
{
    g_TextBufferSurface = NULL;
    free(s_scratch);
    s_scratch = NULL;
    s_scratchPixels = 0;
}

void TextHelper::RenderTextToTexture(i32 xPos, i32 yPos, i32 spriteWidth, i32 spriteHeight, i32 fontHeight,
                                     i32 fontWidth, ZunColor textColor, ZunColor shadowColor,
                                     const char *string, TextureData *outTexture)
{
    if (outTexture == NULL || outTexture->handle.id == 0 || string == NULL || string[0] == '\0')
    {
        return;
    }
    const i32 texW = (i32)outTexture->width;
    const i32 texH = (i32)outTexture->height;

    if (texW <= 0 || texH <= 0)
    {
        return;
    }

    /* The caller passes the rectangle it wants refreshed; clip it to the
     * texture and rasterise into that sub-rectangle only. */
    i32 x0 = xPos;
    i32 y0 = yPos;
    i32 w = spriteWidth;
    i32 h = spriteHeight;

    if (w <= 0) { w = texW; }
    if (h <= 0) { h = texH; }
    if (x0 < 0) { w += x0; x0 = 0; }
    if (y0 < 0) { h += y0; y0 = 0; }
    if (x0 + w > texW) { w = texW - x0; }
    if (y0 + h > texH) { h = texH - y0; }
    if (w <= 0 || h <= 0)
    {
        return;
    }

    const i32 gw = 12;
    i32 glyphW = 12;
    i32 glyphH = 12;
    NspUiFontMetrics(&glyphW, &glyphH);
    (void)gw;
    if (glyphW <= 0 || glyphH <= 0) { glyphW = 12; glyphH = 12; }

    const i32 advance = fontWidth > 0 ? fontWidth : glyphW;
    (void)fontHeight;

    const size_t need = (size_t)w * (size_t)h;
    if (need > s_scratchPixels)
    {
        free(s_scratch);
        s_scratch = (u16 *)malloc(need * sizeof(u16));
        s_scratchPixels = (s_scratch != NULL) ? need : 0;
        if (s_scratch == NULL)
        {
            return;
        }
    }
    memset(s_scratch, 0, need * sizeof(u16));

    const u16 fg = NspTo4444(textColor);
    const u16 bg = NspTo4444(shadowColor);

    if ((shadowColor & COLOR_ALPHA_MASK) != 0)
    {
        NspDrawPass(s_scratch, w, h, 0, 0, advance, glyphW, glyphH, bg, string, 1, 1);
    }
    NspDrawPass(s_scratch, w, h, 0, 0, advance, glyphW, glyphH, fg, string, 0, 0);

    NspireGfx *gfx = (NspireGfx *)g_GfxBackend;
    if (gfx != NULL)
    {
        gfx->SetTextureSubImage4444(outTexture->handle, x0, y0, w, h, s_scratch);
    }
}

bool TextHelper::InvertAlpha(i32 x, i32 y, i32 spriteWidth, i32 fontHeight)
{
    (void)x;
    (void)y;
    (void)spriteWidth;
    (void)fontHeight;
    return true;
}
