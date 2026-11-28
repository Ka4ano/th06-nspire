#include "nsp_ui.h"

#include <cstdlib>
#include <cstring>

#include "graphics/NspireGfx.hpp"
#include "platform/nsp_platform.h"

/* The bitmap font is generated locally: fonts are copyrighted and a 12x12
 * bitmap derived from one is a derivative work, so no blob is shipped in this
 * repository. Run tns/tools/genfont.py --font <yours> (see docs/building.md)
 * to create the header. Without it the dialog still draws its frame, and the
 * key-hint strings are skipped. */
#if defined(__has_include)
#  if __has_include("../../tns/v24_font/font_data.h")
#    include "../../tns/v24_font/font_data.h"
#  endif
#endif
#ifndef FONT_BYTES
static const unsigned char g_font_blob[14] = {'N', 'F', 'N', 'T', 1, 0, 12, 0, 12, 0, 0, 0, 0x20, 0};
#  define FONT_BYTES 14u
#endif

/* Overlay UI: bitmap text + boxes drawn straight into the colour buffer.
 *
 * Font container (NFNT, see tns/tools/genfont.py):
 *   0  'NFNT'
 *   4  u16 version (=1)
 *   6  u16 glyph width  (=12)
 *   8  u16 glyph height (=12)
 *  10  u16 glyph count
 *  12  u16 code[count]  -- ascending Unicode codepoints (ASCII + GB2312 set)
 *  12+2*count  count * 18 bytes per glyph, 12x12 = 144 bits, row major, MSB first
 *  (total = 12 + 20 * count bytes) */

u16 g_NspireUiForcePresent;

#define FB_STRIDE 240 /* framebuffer is fb[x * 240 + y] */

static const uint8_t *s_codes;
static const uint8_t *s_bits;
static u32 s_count;
static u32 s_gw = 12;
static u32 s_gh = 12;
static bool s_ready;
static u16 *s_backup;      /* pristine frame while the dialog is up */
static bool s_backupValid;

static inline u16 Rd16(const uint8_t *p)
{
    return (u16)(p[0] | (p[1] << 8));
}

static void NspUiInit(void)
{
    if (s_ready)
    {
        return;
    }
    s_ready = true;

    if (FONT_BYTES < 14 || g_font_blob[0] != 'N' || g_font_blob[1] != 'F' || g_font_blob[2] != 'N' ||
        g_font_blob[3] != 'T')
    {
        nsp_log("[ui] font blob has no NFNT magic\n");
        return;
    }

    s_gw = Rd16(g_font_blob + 6);
    s_gh = Rd16(g_font_blob + 8);
    s_count = Rd16(g_font_blob + 10);
    s_codes = g_font_blob + 12;
    s_bits = s_codes + (size_t)s_count * 2u;

    if (s_gw != 12 || s_gh != 12 ||
        12u + (size_t)s_count * 2u + (size_t)s_count * 18u > FONT_BYTES)
    {
        nsp_log("[ui] unexpected font geometry %ux%u count=%u\n", (unsigned)s_gw, (unsigned)s_gh, (unsigned)s_count);
        s_count = 0;
        return;
    }

    nsp_log("[ui] font ready: %u glyphs %ux%u\n", (unsigned)s_count, (unsigned)s_gw, (unsigned)s_gh);
}

/* Binary search the ascending code table. */
static i32 NspUiGlyph(u16 code)
{
    u32 lo = 0;
    u32 hi = s_count;

    while (lo < hi)
    {
        u32 mid = (lo + hi) >> 1;
        u16 v = Rd16(s_codes + (size_t)mid * 2u);

        if (v == code)
        {
            return (i32)mid;
        }
        if (v < code)
        {
            lo = mid + 1;
        }
        else
        {
            hi = mid;
        }
    }

    return -1;
}

void NspUiFontMetrics(i32 *glyphWidth, i32 *glyphHeight)
{
    NspUiInit();
    if (glyphWidth != NULL)
    {
        *glyphWidth = (i32)s_gw;
    }
    if (glyphHeight != NULL)
    {
        *glyphHeight = (i32)s_gh;
    }
}

const u8 *NspUiGlyphBits(u32 codepoint)
{
    NspUiInit();
    if (s_count == 0 || codepoint == 0 || codepoint > 0xFFFFu)
    {
        return NULL;
    }
    const i32 idx = NspUiGlyph((u16)codepoint);

    if (idx < 0)
    {
        return NULL;
    }
    return s_bits + (size_t)idx * 18u;
}

static void NspUiFill(u16 *fb, i32 x0, i32 y0, i32 x1, i32 y1, u16 color)
{
    if (x0 < 0)
    {
        x0 = 0;
    }
    if (y0 < 0)
    {
        y0 = 0;
    }
    if (x1 > 319)
    {
        x1 = 319;
    }
    if (y1 > 239)
    {
        y1 = 239;
    }

    for (i32 x = x0; x <= x1; x++)
    {
        u16 *col = fb + (size_t)x * FB_STRIDE;

        for (i32 y = y0; y <= y1; y++)
        {
            col[y] = color;
        }
    }
}

/* One 12x12 glyph at (x, y); `fg` for set bits, `bg` for clear bits. */
static void NspUiGlyphDraw(u16 *fb, i32 x, i32 y, const uint8_t *glyph, u16 fg, u16 bg)
{
    for (u32 gy = 0; gy < s_gh; gy++)
    {
        i32 py = y + (i32)gy;

        if (py < 0 || py > 239)
        {
            continue;
        }

        for (u32 gx = 0; gx < s_gw; gx++)
        {
            i32 px = x + (i32)gx;

            if (px < 0 || px > 319)
            {
                continue;
            }

            u32 bit = gy * s_gw + gx;
            u8 set = (u8)((glyph[bit >> 3] >> (7 - (bit & 7))) & 1);

            fb[(size_t)px * FB_STRIDE + (size_t)py] = set ? fg : bg;
        }
    }
}

/* Draw a GB2312/ASCII string. Returns the advance in pixels (12 per glyph). */
static i32 NspUiText(u16 *fb, i32 x, i32 y, const char *s, u16 fg, u16 bg)
{
    i32 cx = x;

    if (fb == NULL || s_count == 0)
    {
        return 0;
    }

    while (*s != '\0')
    {
        u16 code;
        u8 b0 = (u8)*s++;

        if (b0 < 0x80)
        {
            code = b0;
        }
        else if ((b0 & 0xE0) == 0xC0)
        {
            code = (u16)(((b0 & 0x1F) << 6) | ((u8)*s & 0x3F));
            s++;
        }
        else if ((b0 & 0xF0) == 0xE0)
        {
            code = (u16)(((b0 & 0x0F) << 12) | (((u8)s[0] & 0x3F) << 6) | ((u8)s[1] & 0x3F));
            s += 2;
        }
        else
        {
            break;
        }

        i32 g = NspUiGlyph(code);
        const uint8_t *glyph = (g >= 0) ? s_bits + (size_t)g * 18u : NULL;

        if (glyph != NULL)
        {
            NspUiGlyphDraw(fb, cx, y, glyph, fg, bg);
        }
        else
        {
            NspUiFill(fb, cx, y, cx + (i32)s_gw - 1, y + (i32)s_gh - 1, fg);
            nsp_log("[ui] missing glyph %04X\n", (unsigned)code);
        }

        cx += (i32)s_gw;
    }

    return cx - x;
}

void NspUiDrawPauseDialog(i32 selected)
{
    u16 *fb;
    i32 bx0 = 40;
    i32 by0 = 70;
    i32 bx1 = 280;
    i32 by1 = 170;

    NspUiInit();

    fb = NspireGetFramebuffer();
    if (fb == NULL)
    {
        return;
    }

    /* Restore the undimmed frame first: the dialog is redrawn every paused
     * frame, and dimming an already dimmed buffer would fade to black. */
    if (!s_backupValid)
    {
        if (s_backup == NULL)
        {
            s_backup = (u16 *)malloc((size_t)320 * 240 * sizeof(u16));
        }
        if (s_backup != NULL)
        {
            memcpy(s_backup, fb, (size_t)320 * 240 * sizeof(u16));
            s_backupValid = true;
        }
    }
    else
    {
        memcpy(fb, s_backup, (size_t)320 * 240 * sizeof(u16));
    }

    /* GBA-style 50% dim of the whole frame, so the dialog reads on any stage. */
    for (i32 x = 0; x < 320; x++)
    {
        u16 *col = fb + (size_t)x * FB_STRIDE;

        for (i32 y = 0; y < 240; y++)
        {
            col[y] = (u16)((col[y] & 0xF7DEu) >> 1);
        }
    }

    NspUiFill(fb, bx0 - 2, by0 - 2, bx1 + 2, by1 + 2, NSP_UI_BOX_EDGE);
    NspUiFill(fb, bx0, by0, bx1, by1, NSP_UI_BOX_FILL);

    /* Title. */
    NspUiText(fb, bx0 + 14, by0 + 10, "游戏暂停", NSP_UI_TEXT_FG, NSP_UI_BOX_FILL);

    /* Options. */
    NspUiText(fb, bx0 + 26, by0 + 34, "继续游戏", selected == 0 ? NSP_UI_SEL_FG : NSP_UI_TEXT_FG,
              NSP_UI_BOX_FILL);
    NspUiText(fb, bx0 + 26, by0 + 52, "退出游戏", selected == 1 ? NSP_UI_SEL_FG : NSP_UI_TEXT_FG,
              NSP_UI_BOX_FILL);

    /* Selection marker. */
    NspUiText(fb, bx0 + 14, by0 + 34 + (selected != 0 ? 18 : 0), ">", NSP_UI_SEL_FG, NSP_UI_BOX_FILL);

    /* Hint line. */
    NspUiText(fb, bx0 + 12, by1 - 18, "ENTER 确认   ESC 取消", NSP_UI_TEXT_FG, NSP_UI_BOX_FILL);

    g_NspireUiForcePresent = 1;
}

void NspUiCloseDialog(void)
{
    s_backupValid = false;
}

void NspUiShutdown(void)
{
    if (s_backup != NULL)
    {
        free(s_backup);
        s_backup = NULL;
    }
    s_backupValid = false;
    s_ready = false;
}
