#pragma once

/* Minimal immediate-mode overlay UI for the Nspire port.
 *
 * The game's own text path (TextHelper + SDL_ttf) is not available, and the
 * in-game pause menu was never ported, so ESC used to wedge the game. This
 * module draws a confirm dialog straight into the renderer's colour buffer
 * using the 12x12 GB2312 bitmap font that ships with the port.
 *
 * Everything here writes 5-6-5 pixels directly: no textures, no rasterizer
 * state, so it cannot disturb the draw path the game is using. */

#include "inttypes.hpp"

/* 1 while the pause dialog wants the frame: forces the presenter to blit even
 * if the game's draw calls were all identical to the previous frame. */
extern u16 g_NspireUiForcePresent;

/* Draw the pause/quit dialog. `selected` is 0 = continue, 1 = quit. */
void NspUiDrawPauseDialog(i32 selected);

/* Foreground/background colours used by the dialog (5-6-5). */
#define NSP_UI_BOX_FILL 0x2104u   /* very dark grey  */
#define NSP_UI_BOX_EDGE 0xFFFFu   /* white           */
#define NSP_UI_TEXT_FG 0xFFFFu
#define NSP_UI_TEXT_BG 0x0000u
#define NSP_UI_SEL_FG 0xFFE0u     /* yellow          */

/* Call when the dialog closes so the next open re-snapshots the frame. */
void NspUiCloseDialog(void);

/* 12x12 bitmap font, for callers that rasterise text into their own buffer
 * (TextHelper). `NspUiGlyphBits` returns 18 bytes of 144 bits, row major,
 * MSB first, or NULL when the codepoint is missing. */
void NspUiFontMetrics(i32 *glyphWidth, i32 *glyphHeight);
const u8 *NspUiGlyphBits(u32 codepoint);

void NspUiShutdown(void);
