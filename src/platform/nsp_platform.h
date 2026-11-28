#pragma once

/* Nspire platform services for the th06 port: display, clock, input, logging. */

#include "inttypes.hpp"

/* raw key bits produced by nsp_raw_input() */
#define NSP_IN_UP (1 << 0)
#define NSP_IN_DOWN (1 << 1)
#define NSP_IN_LEFT (1 << 2)
#define NSP_IN_RIGHT (1 << 3)
#define NSP_IN_SHOOT (1 << 4)
#define NSP_IN_BOMB (1 << 5)
#define NSP_IN_FOCUS (1 << 6)
#define NSP_IN_MENU (1 << 7)
#define NSP_IN_SKIP (1 << 8)
#define NSP_IN_ENTER (1 << 9)
#define NSP_IN_PAUSE (1 << 10)   /* the "menu"/home style key */
#define NSP_IN_QUIT (1 << 11)    /* scratchpad: force exit to OS */

void nsp_platform_init(void);

void nsp_display_init(void);

void nsp_present(const u16 *fb, i32 w, i32 h);
/* Live LCD framebuffer, or NULL if the panel has no direct buffer.
 * Drawing straight into it saves the whole-frame blit in SwapBuffers(). */
u16 *nsp_framebuffer(void);

void nsp_clock_init(void);
u32 nsp_millis(void);
void nsp_delay_ms(u32 ms);
/* called once per presented frame by the display layer */
void nsp_note_frame(void);

/* Freeze the game clock so a paused game sees no elapsed time on resume. */
void nsp_set_clock_paused(int on);

/* emergency exit request (scratchpad key / Esc+Enter) */
void nsp_request_quit(void);
bool nsp_quit_requested(void);

u16 nsp_raw_input(void);

/* log helpers: everything is buffered and appended to ntouhoulog.txt.tns */
void nsp_log_reset(void);
void nsp_log(const char *fmt, ...);
void nsp_log_flush(void);

/* coarse heap watermark (sbrk(0)); 0 if unavailable */
unsigned nsp_heap_mark(void);

void nsp_msgbox(const char *title, const char *text);
