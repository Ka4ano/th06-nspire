#include "nsp_platform.h"

#include <libndls.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

unsigned nsp_heap_mark(void);

/* Set by the rasterizer when this frame did bit-identical work to the last one,
 * so the panel already holds the final image. */
extern u32 g_NspireSkipPresent;

/* --------------------------------------------------------------- display */

void nsp_display_init(void)
{
    lcd_init(SCR_240x320_565);
}

void nsp_present(const u16 *fb, i32 w, i32 h)
{
    static unsigned s_frames;

    /* Heartbeat: one line every 60 presented frames. If the log stops at a
     * frame number the game is stuck in the code right after that frame. */
    s_frames++;
    if ((s_frames % 60) == 0)
    {
        nsp_log("[frame] %u heap=%u\n", s_frames, (unsigned)nsp_heap_mark());
    }

    if (fb == NULL || g_NspireSkipPresent)
    {
        return;
    }

    /* Low-resolution mode: the engine renders into a small buffer and we blow it
     * up 2x straight into the panel buffer.  One source texel feeds a 2x2 block,
     * so this costs far less than what the four-fold pixel count saves. */
    if (w > 0 && h > 0 && (w * 2) == 320 && (h * 2) == 240)
    {
        static u16 s_upscaled[320 * 240];
        u16 *panel = s_upscaled;
        if (panel != NULL)
        {
            for (i32 x = 0; x < w; x++)
            {
                register const u16 *src = fb + (size_t)x * (size_t)h;
                u16 *d0 = panel + (size_t)(2 * x) * 240u;
                u16 *d1 = d0 + 240u;
                for (i32 y = 0; y < h; y++)
                {
                    const u16 c = src[y];
                    d0[2 * y] = c;
                    d0[2 * y + 1] = c;
                    d1[2 * y] = c;
                    d1[2 * y + 1] = c;
                }
            }
            lcd_blit((void *)s_upscaled, SCR_240x320_565);
            return;
        }
    }

    /* Full resolution: the render target is already laid out exactly like the
     * panel buffer (x-major, 320 columns of 240 rows), so the whole frame is one
     * blit.  This is the only path that ever touches the panel in that mode -
     * dropping it leaves the LCD frozen on its last image while the game runs. */
    lcd_blit((void *)fb, SCR_240x320_565);
}

/* ----------------------------------------------------------------- clock */

/* SP804 timer 2 of the second timer block: free running down counter running
 * at 32 kHz (the only clock the OS leaves usable on a CX). */
/* SP804 register map: +0x00 load, +0x04 current value, +0x08 control; the
 * second channel of the block lives 0x20 further along. We must read the
 * CURRENT VALUE (0x24) - reading the load register (0x20) returns a constant
 * and the whole game then freezes waiting for its fade timers. */
#define NSP_TIMER2_COUNTER (*(volatile u32 *)(0x900D0000u + 0x24u))
#define NSP_TICKS_PER_MS 32u

static u32 s_lastCounter;
static u32 s_accumTicks;
static bool s_clockReady;

/* Safety net: if the OS grabs the timer block back and the counter stops
 * advancing, the game would sit forever in a fade (that is exactly the "white
 * screen and nothing happens" hang). Frames keep being presented, so we can
 * synthesise time from the frame counter and keep the game alive. */
static u32 s_biasMs;
static u32 s_lastSeenMs;
static u32 s_frozenFrames;
static bool s_synthetic;

static inline void nsp_wait_for_interrupt(void)
{
    /* ARMv5TE has no WFI mnemonic in old assemblers; this is the CP15 form.
     * It does not mask interrupts and does not touch any timer register, so it
     * cannot repeat the libndls msleep bug that wedged the OS. */
    __asm__ volatile("mcr p15, 0, %0, c7, c0, 4" : : "r"(0));
}

void nsp_clock_init(void)
{
    if (s_clockReady)
    {
        return;
    }
    s_lastCounter = NSP_TIMER2_COUNTER;
    s_accumTicks = 0;
    s_clockReady = true;
}

/* Pause support: while the game is paused the idle loop keeps draining the
 * hardware counter, so the paused interval must not reach the game clock or
 * resuming would hand the game a multi-second frame delta. */
static bool s_clockPaused;
static u32 s_skipTicks;

void nsp_set_clock_paused(int on)
{
    s_clockPaused = (on != 0);
}

u32 nsp_millis(void)
{
    if (!s_clockReady)
    {
        nsp_clock_init();
    }
    u32 now = NSP_TIMER2_COUNTER;
    /* SP804 timer 2 is a 16-bit down-counter that reloads from 0xFFFF roughly
     * every 2 s, so the elapsed ticks have to be computed modulo 2^16; a plain
     * 32-bit subtraction turns every reload into a bogus multi-second jump. */
    u32 delta = (s_lastCounter - now) & 0xFFFFu;

    /* The OS reprograms this timer block for its own tick, so occasionally the
     * counter jumps by much more than one frame's worth of ticks. Swallowing a
     * huge jump keeps the millisecond clock monotonic instead of teleporting
     * the game's delta time. */
    if (delta > 3200u)
    {
        static u32 s_jumps;

        if (s_jumps < 4)
        {
            nsp_log("[clk] counter resync, dropped %u ticks\n", (unsigned)delta);
            s_jumps++;
        }
        delta = 0;
    }

    if (s_clockPaused)
    {
        s_skipTicks += delta;
        s_lastCounter = now;
        return (s_accumTicks - s_skipTicks) / NSP_TICKS_PER_MS + s_biasMs;
    }
    s_accumTicks += delta;
    s_lastCounter = now;
    return s_accumTicks / NSP_TICKS_PER_MS + s_biasMs;
}

static bool s_quitRequested;

/* input is sampled at most once per frame (see nsp_raw_input) */
static u16 s_inputCache;
static bool s_inputValid;

void nsp_request_quit(void)
{
    s_quitRequested = true;
}

bool nsp_quit_requested(void)
{
    return s_quitRequested;
}

void nsp_note_frame(void)
{
    u32 ms = nsp_millis();

    s_inputValid = false; /* next frame resamples the keys */

    if (ms != s_lastSeenMs)
    {
        s_lastSeenMs = ms;
        s_frozenFrames = 0;
        return;
    }

    s_frozenFrames++;
    if (!s_synthetic && s_frozenFrames > 120)
    {
        s_synthetic = true;
        nsp_log("[clk] counter appears frozen, switching to synthetic 60 fps time\n");
    }
    if (s_synthetic)
    {
        s_biasMs += 16;
    }
}

void nsp_delay_ms(u32 ms)
{
    u32 start = nsp_millis();
    while ((nsp_millis() - start) < ms)
    {
        nsp_wait_for_interrupt();
    }
}

/* ----------------------------------------------------------------- input */

/* Input is sampled at most once per frame: every isKeyPressed() on a
 * touchpad-mapped key costs an I2C transaction (~1 ms), and the game may ask
 * for the pad state several times inside one frame. */
u16 nsp_raw_input(void)
{
    u16 bits = 0;

    if (s_inputValid)
    {
        return s_inputCache;
    }

    /* Directions come from the 2/4/6/8 number keys. Every one of these is a
     * plain keypad-matrix read at 0x900E0000; the touchpad would cost an I2C
     * transaction per sample (~1 ms) which we cannot afford at 30 fps. */
    if (isKeyPressed(KEY_NSPIRE_8))
    {
        bits |= NSP_IN_UP;
    }
    if (isKeyPressed(KEY_NSPIRE_2))
    {
        bits |= NSP_IN_DOWN;
    }
    if (isKeyPressed(KEY_NSPIRE_4))
    {
        bits |= NSP_IN_LEFT;
    }
    if (isKeyPressed(KEY_NSPIRE_6))
    {
        bits |= NSP_IN_RIGHT;
    }

    /* Z stays as shoot for muscle memory; 5 is the middle of the 2/4/6/8 cross
     * and doubles as the confirm button in the menus. */
    if (isKeyPressed(KEY_NSPIRE_Z) || isKeyPressed(KEY_NSPIRE_5))
    {
        bits |= NSP_IN_SHOOT;
    }
    if (isKeyPressed(KEY_NSPIRE_5))
    {
        bits |= NSP_IN_ENTER;
    }
    if (isKeyPressed(KEY_NSPIRE_X))
    {
        bits |= NSP_IN_BOMB;
    }
    if (isKeyPressed(KEY_NSPIRE_SHIFT))
    {
        bits |= NSP_IN_FOCUS;
    }
    if (isKeyPressed(KEY_NSPIRE_ESC))
    {
        bits |= NSP_IN_MENU;
    }
    if (isKeyPressed(KEY_NSPIRE_CTRL))
    {
        bits |= NSP_IN_SKIP;
    }
    if (isKeyPressed(KEY_NSPIRE_ENTER) || isKeyPressed(KEY_NSPIRE_RET))
    {
        bits |= NSP_IN_ENTER;
    }
    if (isKeyPressed(KEY_NSPIRE_MENU))
    {
        bits |= NSP_IN_PAUSE;
    }

    /* Emergency exit. The ON key is wired to the power controller and cannot be
     * read by a program, so the two readable combos are used instead:
     * the scratchpad (home) key alone, or Esc+Enter held together. */
    if (isKeyPressed(KEY_NSPIRE_SCRATCHPAD) ||
        (isKeyPressed(KEY_NSPIRE_ESC) && (isKeyPressed(KEY_NSPIRE_ENTER) || isKeyPressed(KEY_NSPIRE_RET))))
    {
        bits |= NSP_IN_QUIT;
    }
    if ((bits & NSP_IN_QUIT) != 0)
    {
        nsp_request_quit();
    }

    s_inputCache = bits;
    s_inputValid = true;
    return bits;
}

/* ------------------------------------------------------------------- log */

/* Coarse heap watermark: how far the break has been pushed. Lets the log show
 * whether a hang is actually an out-of-memory. */
unsigned nsp_heap_mark(void)
{
    /* newlib in the Ndless SDK exports no sbrk/_sbrk, so we cannot read the
     * program break. Texture accounting (g_texBytes in NspireGfx) is logged
     * separately and is the number that actually matters. */
    return 0;
}

#define NSP_LOG_NAME "ntouhoulog.txt.tns"
#define NSP_LOG_CAP 8192

static char s_logBuf[NSP_LOG_CAP];
static size_t s_logLen;

static void nsp_log_write(const char *data, size_t len)
{
    FILE *f = fopen(NSP_LOG_NAME, "a");
    if (f == NULL)
    {
        return;
    }
    fwrite(data, 1, len, f);
    fclose(f); /* TI-OS only flushes document contents on close */
}

void nsp_log_reset(void)
{
    s_logLen = 0;
    FILE *f = fopen(NSP_LOG_NAME, "w");
    if (f != NULL)
    {
        fclose(f);
    }
}

void nsp_log_flush(void)
{
    if (s_logLen == 0)
    {
        return;
    }
    nsp_log_write(s_logBuf, s_logLen);
    s_logLen = 0;
}

void nsp_log(const char *fmt, ...)
{
    char tmp[512];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);

    if (n <= 0)
    {
        return;
    }
    size_t len = (size_t)n;
    if (len >= sizeof(tmp))
    {
        len = sizeof(tmp) - 1;
    }

    /* Write through immediately. TI-OS keeps document contents in memory until
     * the file is closed, and anything still buffered in our own array is lost
     * the moment the user force-quits, so there is no point in buffering. */
    (void)s_logBuf;
    (void)s_logLen;
    (void)NSP_LOG_CAP;
    nsp_log_write(tmp, len);
}

void nsp_msgbox(const char *title, const char *text)
{
    nsp_log_flush();
    show_msgbox(title, text);
}

extern "C" void nsp_bench_scan(void);

void nsp_platform_init(void)
{
    char cwd[128];

    nsp_log_reset();

    if (getcwd(cwd, sizeof(cwd)) == NULL)
    {
        cwd[0] = '\0';
    }
    nsp_log("[boot] platform init rev=%d cwd=%s heap=%u\n", (int)nl_ndless_rev(), cwd, (unsigned)nsp_heap_mark());
    nsp_log("[boot] build %s %s\n", __DATE__, __TIME__);

    nsp_clock_init();
    nsp_display_init();
    nsp_bench_scan();

    {
        u32 first = NSP_TIMER2_COUNTER;
        u32 spin = 0;

        while (spin < 20000u)
        {
            spin++;
            __asm__ volatile("" ::: "memory");
        }

        nsp_log("[clk] counter %u -> %u (moved %u ticks)\n", (unsigned)first, (unsigned)NSP_TIMER2_COUNTER,
                (unsigned)(first - NSP_TIMER2_COUNTER));
    }
}

/* ---- one-shot memory/loop benchmarks -------------------------------------
 * The software rasterizer has to be tuned against real hardware behaviour
 * (8 KiB D-cache, SDRAM bus), so the port measures the primitive access
 * patterns once at boot and logs them.  Everything is 76800 pixels, i.e. one
 * 320x240 screen, so the numbers are directly comparable to a frame. */
extern "C" void nsp_bench_scan(void)
{
    const int N = 320 * 240;
    unsigned short *dst = (unsigned short *)malloc((size_t)N * 2);
    unsigned short *tex = (unsigned short *)malloc(256 * 256 * 2);
    if (dst == NULL || tex == NULL)
    {
        nsp_log("[bench] out of memory\n");
        return;
    }
    for (int i = 0; i < N; i++)
    {
        dst[i] = 0;
    }
    for (int i = 0; i < 256 * 256; i++)
    {
        tex[i] = (unsigned short)(i * 7);
    }

    unsigned int t0, t1;

    /* 1. plain fill, 32-bit writes over the same amount of memory */
    t0 = nsp_millis();
    {
        unsigned int *d32 = (unsigned int *)dst;
        const unsigned int v = 0x12341234u;
        for (int i = 0; i < N / 2; i++)
        {
            d32[i] = v;
        }
    }
    t1 = nsp_millis();
    nsp_log("[bench] fill %u ms, %u ns/px\n", (unsigned)(t1 - t0), (unsigned)(((t1 - t0) * 1000000u) / (unsigned)N));

    /* 2. contiguous texel fetch + store (best case for the cache) */
    t0 = nsp_millis();
    {
        unsigned int idx = 0;
        for (int i = 0; i < N; i++)
        {
            dst[i] = tex[idx & 0xFFFF];
            idx++;
        }
    }
    t1 = nsp_millis();
    nsp_log("[bench] fetch~contig %u ms, %u ns/px\n", (unsigned)(t1 - t0), (unsigned)(((t1 - t0) * 1000000u) / (unsigned)N));

    /* 3. one texel per cache line: walking a 256-wide texture column by column
     *    (this is what a 90-degree rotated sprite does) */
    t0 = nsp_millis();
    {
        unsigned int idx = 0;
        for (int i = 0; i < N; i++)
        {
            dst[i] = tex[(idx & 0xFF) * 256 + ((idx >> 8) & 0xFF)];
            idx++;
        }
    }
    t1 = nsp_millis();
    nsp_log("[bench] fetch~stride256 %u ms, %u ns/px\n", (unsigned)(t1 - t0), (unsigned)(((t1 - t0) * 1000000u) / (unsigned)N));

    /* 4. same as 2 but with the destination read back (blending) */
    t0 = nsp_millis();
    {
        unsigned int idx = 0;
        for (int i = 0; i < N; i++)
        {
            const unsigned short t = tex[idx & 0xFFFF];
            const unsigned short d = dst[i];
            const int t5 = (i32)((t >> 11) & 0x1F);
            const int d5 = (i32)((d >> 11) & 0x1F);
            const int mix = (t5 * 128 + d5 * 127) / 255;
            dst[i] = (unsigned short)((mix << 11) | 0x001F);
            idx++;
        }
    }
    t1 = nsp_millis();
    nsp_log("[bench] blend~contig %u ms, %u ns/px\n", (unsigned)(t1 - t0), (unsigned)(((t1 - t0) * 1000000u) / (unsigned)N));

    free(dst);
    free(tex);
}

u16 *nsp_framebuffer(void)
{
    /* Deliberately returns NULL: rendering straight into the panel buffer
     * flickers (the scanout shows a half-drawn frame) and writes to panel
     * memory run at ~15 MB/s against ~28 MB/s for normal RAM, which made even
     * Clear() three times slower.  Keep a private back buffer and blit. */
    return NULL;
}
