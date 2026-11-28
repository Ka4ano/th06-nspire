/* Host (macOS) implementation of the Nspire platform layer, so the exact same
 * game sources can be run and inspected without a calculator. */

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cstring>

#include "platform/nsp_platform.h"
#include "Supervisor.hpp"
#include "MainMenu.hpp"

static std::chrono::steady_clock::time_point s_start;
static int s_frameLimit = 0;
static int s_frames;
static const char *s_dumpDir;
static int s_debugFrom = 0;
static int s_debugTo = 0;

/* Scripted input: NSP_INPUT="start-end:TOK|TOK;start-end:TOK" (frames are 1-based
 * presented frames). Tokens map to the NSP_IN_* bits. */
struct InputSeg
{
    int first;
    int last;
    unsigned short mask;
};

static InputSeg s_segments[64];
static int s_segmentCount;
static int s_dumpEvery;
static int s_dumpList[256];
static int s_dumpListCount;

static unsigned short TokenToBit(const char *tok, int len)
{
    if (len == 2 && strncmp(tok, "UP", 2) == 0) return NSP_IN_UP;
    if (len == 4 && strncmp(tok, "DOWN", 4) == 0) return NSP_IN_DOWN;
    if (len == 4 && strncmp(tok, "LEFT", 4) == 0) return NSP_IN_LEFT;
    if (len == 5 && strncmp(tok, "RIGHT", 5) == 0) return NSP_IN_RIGHT;
    if (len == 5 && strncmp(tok, "SHOOT", 5) == 0) return NSP_IN_SHOOT;
    if (len == 4 && strncmp(tok, "BOMB", 4) == 0) return NSP_IN_BOMB;
    if (len == 5 && strncmp(tok, "FOCUS", 5) == 0) return NSP_IN_FOCUS;
    if (len == 4 && strncmp(tok, "MENU", 4) == 0) return NSP_IN_MENU;
    if (len == 4 && strncmp(tok, "SKIP", 4) == 0) return NSP_IN_SKIP;
    if (len == 5 && strncmp(tok, "ENTER", 5) == 0) return NSP_IN_ENTER;
    return 0;
}

static void ParseInputScript(const char *script)
{
    while (*script != 0 && s_segmentCount < 64)
    {
        int first = 0;
        int last = 0;
        while (*script >= '0' && *script <= '9') { first = first * 10 + (*script - '0'); script++; }
        if (*script != '-') break;
        script++;
        while (*script >= '0' && *script <= '9') { last = last * 10 + (*script - '0'); script++; }
        unsigned short mask = 0;
        if (*script == ':')
        {
            script++;
            const char *tok = script;
            while (*script != 0 && *script != ';')
            {
                if (*script == '|')
                {
                    mask |= TokenToBit(tok, (int)(script - tok));
                    tok = script + 1;
                }
                script++;
            }
            mask |= TokenToBit(tok, (int)(script - tok));
        }
        s_segments[s_segmentCount].first = first;
        s_segments[s_segmentCount].last = last;
        s_segments[s_segmentCount].mask = mask;
        s_segmentCount++;
        if (*script == ';') script++;
    }
    std::printf("[sim] parsed %d input segments\n", s_segmentCount);
}

static void ParseDumpConfig(void)
{
    const char *every = std::getenv("NSP_DUMP_EVERY");
    s_dumpEvery = every != NULL ? std::atoi(every) : 0;
    const char *list = std::getenv("NSP_DUMP_FRAMES");
    if (list != NULL)
    {
        while (*list != 0 && s_dumpListCount < 256)
        {
            int v = 0;
            bool any = false;
            while (*list >= '0' && *list <= '9') { v = v * 10 + (*list - '0'); list++; any = true; }
            if (any) s_dumpList[s_dumpListCount++] = v;
            if (*list == ',') list++;
            else if (*list != 0) list++;
        }
    }
}

/* NSP_FIXED_CLOCK=1: see nsp_millis_real below. */
static u32 s_fixedMs;
static u32 s_fixedReads;
static bool s_fixedClock;

extern int g_NspireDrawDebug;

void nsp_platform_init(void)
{
    if (std::getenv("NSP_DRAW_DEBUG") != NULL) { g_NspireDrawDebug = 1; }
    s_start = std::chrono::steady_clock::now();
    const char *limit = std::getenv("SIM_FRAMES");
    s_frameLimit = limit != NULL ? std::atoi(limit) : 0;
    const char *dbgFrom = std::getenv("NSP_DEBUG_FROM");
    const char *dbgTo = std::getenv("NSP_DEBUG_TO");
    s_debugFrom = dbgFrom != NULL ? std::atoi(dbgFrom) : 0;
    s_debugTo = dbgTo != NULL ? std::atoi(dbgTo) : 0;
    s_fixedClock = std::getenv("NSP_FIXED_CLOCK") != NULL;
    s_dumpDir = std::getenv("SIM_DUMP");
    if (s_dumpDir == NULL)
    {
        s_dumpDir = "/tmp/simout";
    }
    ParseDumpConfig();
    const char *script = std::getenv("NSP_INPUT");
    if (script != NULL) { ParseInputScript(script); }
    std::printf("[sim] platform init, frame limit %d, dump dir %s\n", s_frameLimit, s_dumpDir);
}

void nsp_display_init(void)
{
    std::printf("[sim] display init\n");
}

void nsp_present(const u16 *fb, i32 w, i32 h)
{
    s_frames++;

    if (s_debugFrom != 0)
    {
        g_NspireDrawDebug = (s_frames >= s_debugFrom && s_frames <= s_debugTo) ? 1 : 0;
    }

    if (s_frames <= 3 || (s_frames % 30) == 0)
    {
        std::printf("[sim] present frame %d (%dx%d) supervisor=%d mainmenu=%d\n", s_frames, (int)w, (int)h,
                    (int)g_Supervisor.curState, (int)g_MainMenu.gameState);
    }

    bool wantDump = (s_frames == 30) || (s_frames == 120) || (s_frames == 300) ||
                    (s_frameLimit > 0 && s_frames >= s_frameLimit);
    if (!wantDump && s_dumpEvery > 0 && (s_frames % s_dumpEvery) == 0) { wantDump = true; }
    if (!wantDump)
    {
        for (int i = 0; i < s_dumpListCount; i++)
        {
            if (s_dumpList[i] == s_frames) { wantDump = true; break; }
        }
    }

    if (wantDump)
    {
        char path[512];
        std::snprintf(path, sizeof(path), "%s/frame_%05d.ppm", s_dumpDir, s_frames);
        FILE *f = std::fopen(path, "wb");
        if (f != NULL)
        {
            /* fb is stored in the device's portrait layout: index = x*240 + y.
             * Write a landscape 320x240 PPM by transposing. */
            std::fprintf(f, "P6\n%d %d\n255\n", (int)w, (int)h);
            for (int y = 0; y < (int)h; y++)
            {
                for (int x = 0; x < (int)w; x++)
                {
                    u16 px = fb[x * h + y];
                    unsigned char rgb[3];
                    rgb[0] = (unsigned char)(((px >> 11) & 0x1F) * 255 / 31);
                    rgb[1] = (unsigned char)(((px >> 5) & 0x3F) * 255 / 63);
                    rgb[2] = (unsigned char)((px & 0x1F) * 255 / 31);
                    std::fwrite(rgb, 1, 3, f);
                }
            }
            std::fclose(f);
            std::printf("[sim] wrote %s\n", path);
        }
    }

    if (s_frameLimit > 0 && s_frames >= s_frameLimit)
    {
        std::printf("[sim] reached frame limit, exiting\n");
        std::fflush(stdout);
        std::exit(0);
    }
}

void nsp_clock_init(void)
{
    s_start = std::chrono::steady_clock::now();
}

static u32 nsp_millis_real(void);

/* Mirrors the device-side frozen-counter fallback so the behaviour can be
 * tested on the host (NSP_FREEZE_CLOCK=1 simulates a dead timer). */
static u32 s_biasMs;
static u32 s_lastSeenMs;
static u32 s_frozenFrames;
static bool s_synthetic;

static u32 nsp_millis_raw(void)
{
    static const int s_freeze = std::getenv("NSP_FREEZE_CLOCK") != NULL;
    if (s_freeze)
    {
        return 0; /* simulate a dead clock on hardware */
    }
    return nsp_millis_real();
}

void nsp_request_quit(void)
{
    /* host sim: the pause dialog is only wired up on the device */
}

bool nsp_quit_requested(void)
{
    return false;
}

void nsp_set_clock_paused(int on)
{
    /* The host clock is driven by wall time only; pausing is cosmetic here. */
    (void)on;
}

u32 nsp_millis(void)
{
    return nsp_millis_raw() + s_biasMs;
}

/* NSP_FIXED_CLOCK=1 advances the clock by a fixed step per frame instead of
 * reading the wall clock.  Two runs of the same build then produce identical
 * frames, which is what makes an A/B comparison of a renderer change (or of
 * the backdrop cache) meaningful - with real time the game logic diverges
 * within a few frames and every later frame differs for unrelated reasons. */
static u32 nsp_millis_real(void)
{
    if (s_fixedClock)
    {
        /* The game busy-waits on the clock between frames, so a clock that only
         * advanced once per frame would deadlock.  Advancing one millisecond
         * every 8192 reads keeps those spins terminating while staying
         * perfectly reproducible for a given build. */
        if (++s_fixedReads > 100000)
        {
            s_fixedReads = 0;
            s_fixedMs += 1;
        }
        return s_fixedMs;
    }
    auto now = std::chrono::steady_clock::now();
    return (u32)std::chrono::duration_cast<std::chrono::milliseconds>(now - s_start).count();
}

void nsp_note_frame(void)
{
    if (s_fixedClock)
    {
        s_fixedMs += 17;
        s_fixedReads = 0;
        return;
    }
    u32 ms = nsp_millis();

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
        std::printf("[sim] clock frozen, switching to synthetic 60 fps time\n");
    }
    if (s_synthetic)
    {
        s_biasMs += 16;
    }
}

void nsp_delay_ms(u32 ms)
{
    /* The sim should not sleep: it runs as fast as possible. */
    (void)ms;
}

u16 nsp_raw_input(void)
{
    for (int i = 0; i < s_segmentCount; i++)
    {
        if (s_frames >= s_segments[i].first && s_frames <= s_segments[i].last)
        {
            return s_segments[i].mask;
        }
    }
    return 0;
}

void nsp_log_reset(void)
{
    FILE *f = std::fopen("sim_log.txt", "w");
    if (f != NULL)
    {
        std::fclose(f);
    }
}

void nsp_log(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    std::vprintf(fmt, args);
    va_end(args);

    FILE *f = std::fopen("sim_log.txt", "a");
    if (f != NULL)
    {
        va_start(args, fmt);
        std::vfprintf(f, fmt, args);
        va_end(args);
        std::fclose(f);
    }
}

void nsp_log_flush(void)
{
    std::fflush(stdout);
}

void nsp_msgbox(const char *title, const char *text)
{
    std::printf("\n[msgbox] %s\n%s\n", title, text);
    std::fflush(stdout);
}

u16 *nsp_framebuffer(void)
{
    return NULL;
}
