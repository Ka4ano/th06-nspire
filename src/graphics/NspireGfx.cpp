#include "NspireGfx.hpp"

#include <cstdio>
#include <cstdlib>

#include "GameWindow.hpp"
#include "platform/nsp_platform.h"
#include "utils.hpp"

#include <cstdlib>
#include <cstring>

/* 64-bit accumulator type used by the triangle setup maths below. */
typedef long long i64;

NspireGfx *g_NspireGfx = NULL;

/* Implemented by the port layer (GameWindow.cpp). Copies the finished
 * 320x240 RGB565 frame into the panel framebuffer. */
extern void NspirePresentFramebuffer(const u16 *fb, i32 width, i32 height);

static void NspireBuildBlendTables(void);

static int g_NspireDrawDebugInit = 0;
int g_NspireDrawDebug = 0;

/* Live total of texture storage in bytes. On a CX with ~30 MiB of free heap
 * this is the number that decides whether the game survives, so every
 * (re)allocation is logged with the running total. */
u32 g_texBytes = 0;
u32 g_leanTris, g_genTris, g_whyBits;

#define FB_W GAME_WINDOW_WIDTH_REAL
#define FB_H GAME_WINDOW_HEIGHT_REAL
/* GBA-class renderer.  The depth buffer is a second full-frame stream (77 KB
 * written per frame) and every per-pixel depth test/write costs more than the
 * colour work on this part; TH06 is 2D and draws back-to-front, so depth is
 * dropped entirely.  Build with -DNSP_GBA_NO_DEPTH=0 (or set NSP_DEPTH=1 at
 * run time) to get the old behaviour back for comparison. */
#ifndef NSP_GBA_NO_DEPTH
#define NSP_GBA_NO_DEPTH 1
#endif

/* GBA-class blending: two levels only (opaque / 50% average) instead of a
 * 16-level per-pixel alpha blend. */
#ifndef NSP_GBA_ALPHA
#define NSP_GBA_ALPHA 1
#endif

static const bool s_nspDepthOn = (NSP_GBA_NO_DEPTH == 0) ||
                                 (getenv("NSP_DEPTH") != NULL && getenv("NSP_DEPTH")[0] == '1');

/* Stages issue 60+ draw calls per frame, so the signature arrays must be
 * able to hold every call, not just the first sixteen. */
#define NSP_SIG_MAX 128

static inline bool NspBgCacheEnabled();

/* Static composite cache.
 *
 * The leading draw calls of a frame are usually identical from one frame to
 * the next: a still background plus a few menu panels.  The framebuffer as it
 * stands right after the last of those calls is cached together with their
 * signatures, and every later frame starts by copying that image back, which
 * replaces all of them with one linear copy.
 *
 * Skipping is safe because the calls are verified in order: a call is only
 * skipped while its signature still equals the cached one, and at the first
 * mismatch drawing resumes from that call onwards.  The already restored
 * image is still correct at that point because it covers exactly the calls
 * that did match. */
static u16 *s_comp565;
static u8 *s_compDep;
static u64 s_compSig[NSP_SIG_MAX];
static u32 s_compP;         /* number of leading calls the cached image covers */
static u8 s_compValid;
static u8 s_compHasDepth;
static u32 s_prepP;         /* prefix to snapshot at the end of this frame */
static u32 s_frameHasDepth; /* set when any call of this frame writes depth */


/* Bring-up breadcrumb. On the device a fault inside a span loop looks exactly
 * like a hung OS: the log just stops.  For the first frames we therefore write
 * one line per span and one per kernel entry, so the last line before the
 * freeze names the triangle, the row and the kernel that was executing.
 * Compiled out on the host. */
extern u32 g_NspireWhyFrame;
static u32 s_traceLeft = 4000;
#if defined(_TINSPIRE) && defined(NSP_TRACE_DRAW)
#define NSP_TRACE_LO() (g_NspireWhyFrame <= 4)
#define NSP_TRACE_OUT(...) nsp_log(__VA_ARGS__)
#elif defined(NSP_TRACE_DRAW)
static inline bool NspTraceWanted()
{
    static int s_from = -1;
    static int s_to = -1;
    if (s_from < 0)
    {
        const char *a = getenv("NSP_TF");
        const char *b = getenv("NSP_TT");
        s_from = (a != NULL) ? atoi(a) : 150;
        s_to = (b != NULL) ? atoi(b) : 151;
    }
    const int f = (int)g_NspireWhyFrame;
    return s_from <= s_to && f >= s_from && f <= s_to;
}
#define NSP_TRACE_LO() (NspTraceWanted())
#define NSP_TRACE_OUT(...) fprintf(stderr, __VA_ARGS__)
#else
#define NSP_TRACE_LO() (0)
#define NSP_TRACE_OUT(...) \
    do                     \
    {                      \
    } while (0)
#endif
#define NSP_TR(...)                     \
    do                                  \
    {                                   \
        if (NSP_TRACE_LO() && s_traceLeft > 0) \
        {                               \
            s_traceLeft--;              \
            NSP_TRACE_OUT(__VA_ARGS__); \
        }                               \
    } while (0)
#define NSP_TR_OFF() (void)s_traceLeft

/* ----------------------------------------------------------------- helpers */


/* The pixel loops used to contain plain integer divisions (`x * 255 / 31`,
 * `x / 255`, ...).  GCC on ARMv5TE cannot strength-reduce those without an
 * integer-multiply instruction, so every one of them became an out-of-line
 * __divsi3 call (~40 cycles).  These tables and the shift/add divide keep the
 * exact same results with a handful of cycles. */
static const u8 k5to8[32] = {0, 8, 16, 24, 32, 41, 49, 57, 65, 74, 82, 90, 98, 106, 115, 123, 131, 139, 148, 156, 164, 172, 180, 189, 197, 205, 213, 222, 230, 238, 246, 255};
static const u8 k6to8[64] = {0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60, 64, 68, 72, 76, 80, 85, 89, 93, 97, 101, 105, 109, 113, 117, 121, 125, 129, 133, 137, 141, 145, 149, 153, 157, 161, 165, 170, 174, 178, 182, 186, 190, 194, 198, 202, 206, 210, 214, 218, 222, 226, 230, 234, 238, 242, 246, 250, 255};

/* floor(x / 255) for 0 <= x <= 65025, exactly (verified exhaustively). */
static inline __attribute__((always_inline)) i32 NspDiv255(i32 x)
{
    const i32 t = x + 1;
    return (t + (t >> 8)) >> 8;
}

static inline __attribute__((always_inline)) u16 rgb_to_565(i32 r, i32 g, i32 b)
{
    return (u16)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static inline u16 argb_to_4444(i32 a, i32 r, i32 g, i32 b)
{
    return (u16)(((a & 0xF0) << 8) | ((r & 0xF0) << 4) | ((g & 0xF0)) | (b >> 4));
}

/* ------------------------------------------------------------------- setup */

/* 12-bit ARGB4444 colour -> RGB565, built once. */
/* 4-bit to 5/6-bit channel expansion (v * 31 / 15 and v * 63 / 15, rounded).
 * Used by the fast blend path so that no division ends up in the pixel loop. */
static const u8 k4to5[16] = {0, 2, 4, 6, 8, 10, 12, 14, 17, 19, 21, 23, 25, 27, 29, 31};
static const u8 k4to6[16] = {0, 4, 8, 13, 17, 21, 25, 29, 34, 38, 42, 46, 50, 55, 59, 63};
static u32 g_fastCopy, g_fastBlend, g_fastSkip, g_fastDepthSkip;
static u64 g_iterCount, g_rowCount;
static u16 k4444To565[4096];
static bool k4444To565Ready;

static void NspireBuild4444Lut(void)
{
    if (k4444To565Ready)
    {
        return;
    }
    k4444To565Ready = true;
    for (u32 i = 0; i < 4096; i++)
    {
        const u32 r = (i >> 8) & 0xF;
        const u32 g = (i >> 4) & 0xF;
        const u32 b = i & 0xF;
        k4444To565[i] = (u16)(((r * 31 / 15) << 11) | ((g * 63 / 15) << 5) | (b * 31 / 15));
    }
}

GfxInterface *NspireGfx::Init()
{
    NspireGfx *self = new NspireGfx;

    /* Prefer the live LCD buffer: drawing into it removes the whole-frame blit
     * that SwapBuffers() would otherwise have to pay for (~10 ms on a CX). */
    u16 *live = (FB_W == 320 && FB_H == 240) ? nsp_framebuffer() : NULL;
    if (live != NULL)
    {
        self->framebuffer = live;
        self->ownsFramebuffer = 0;
    }
    else
    {
        self->framebuffer = (u16 *)calloc((size_t)FB_W * FB_H, sizeof(u16));
        self->ownsFramebuffer = 1;
    }
    self->depthBuffer = (u8 *)calloc((size_t)FB_W * FB_H, sizeof(u8));
    if (self->framebuffer == NULL || self->depthBuffer == NULL)
    {
        delete self;
        return NULL;
    }

    self->model.Identity();
    self->view.Identity();
    self->projection.Identity();
    self->textureMatrix.Identity();

    self->viewport[0] = 0;
    self->viewport[1] = 0;
    self->viewport[2] = FB_W;
    self->viewport[3] = FB_H;

    self->depthNear = 0.0f;
    self->depthFar = 1.0f;
    self->clearDepth = 0;
    NspireBuild4444Lut();
    self->clearColor = 0xFF000000;

    self->posPtr = NULL;
    self->posStride = 0;
    self->uvPtr = NULL;
    self->uvStride = 0;
    self->diffusePtr = NULL;
    self->diffuseStride = 0;
    self->hasUv = 0;
    self->hasDiffuse = 0;

    self->colorOpRgb = COLOR_OP_MODULATE;
    self->colorOpAlpha = COLOR_OP_MODULATE;
    self->textureFactor = 0xFFFFFFFF;

    self->blendMode = BLEND_INV_SRC_ALPHA;
    self->blendEnabled = 0;
    self->depthTestEnabled = 1;
    self->depthMask = 1;
    self->depthFunc = DEPTH_FUNC_LEQUAL;

    for (i32 i = 0; i < NSPIRE_GFX_MAX_TEXTURES; i++)
    {
        self->textures[i].pixels = NULL;
        self->textures[i].width = 0;
        self->textures[i].height = 0;
        self->textures[i].hasAlpha = 0;
        self->textures[i].kind = 0;
        self->textures[i].used = 0;
    }
    self->boundTexture = GfxTextureHandle();

    self->drawCalls = 0;
    self->pixelsRasterized = 0;
    NspireBuildBlendTables();
    self->pixelsFast = 0;
    self->trianglesRasterized = 0;

    g_NspireGfx = self;
    return self;
}

NspireGfx::~NspireGfx()
{
    for (i32 i = 0; i < NSPIRE_GFX_MAX_TEXTURES; i++)
    {
        if (this->textures[i].pixels != NULL)
        {
            free(this->textures[i].pixels);
            this->textures[i].pixels = NULL;
        }
    }
    if (this->framebuffer != NULL)
    {
        if (this->ownsFramebuffer)
        {
            free(this->framebuffer);
        }
        this->framebuffer = NULL;
    }
    if (this->depthBuffer != NULL)
    {
        free(this->depthBuffer);
        this->depthBuffer = NULL;
    }
    if (g_NspireGfx == this)
    {
        g_NspireGfx = NULL;
    }
}

/* ------------------------------------------------------------------- state */

static f32 s_nspFogNear = 0.0f;
static f32 s_nspFogFar = 0.0f;
static u32 s_nspFogColor = 0xFF000000u;
static f32 s_nspFogZFar = -1.0f;
static bool s_nspFogOn = false;

/* D3D applied its linear fog to every vertex; this backend has no fog stage,
 * so the factor is folded into the vertex alpha.  While a stage runs, the
 * background is the only geometry with a non-zero window depth, and the frame
 * has just been cleared to the fog colour, so an alpha blend against the
 * framebuffer reproduces the reference blend exactly. */
static f32 NspFogZFar(void)
{
    if (s_nspFogZFar < 0.0f)
    {
        const char *e = getenv("NSP_FOG_ZFAR");
        s_nspFogZFar = (e != NULL && e[0] != '\0') ? (f32)atof(e) : 900.0f;
    }
    return s_nspFogZFar;
}

void NspireGfx::SetFogRange(f32 nearPlane, f32 farPlane)
{
    s_nspFogNear = nearPlane;
    s_nspFogFar = farPlane;
    s_nspFogOn = (s_nspFogFar > s_nspFogNear) && (s_nspFogNear > 0.0f);
}

void NspireGfx::SetFogColor(ZunColor color)
{
    s_nspFogColor = (u32)color;
}

void NspireGfx::ToggleVertexAttribute(u8 attr, bool enable)
{
    if ((attr & VERTEX_ATTR_TEX_COORD) != 0)
    {
        this->hasUv = enable ? 1 : 0;
    }
    if ((attr & VERTEX_ATTR_DIFFUSE) != 0)
    {
        this->hasDiffuse = enable ? 1 : 0;
    }
}

void NspireGfx::SetAttributePointer(VertexAttributeArrays attr, std::size_t stride, void *ptr)
{
    switch (attr)
    {
    case VERTEX_ARRAY_POSITION:
        this->posPtr = ptr;
        this->posStride = stride;
        break;
    case VERTEX_ARRAY_TEX_COORD:
        this->uvPtr = ptr;
        this->uvStride = stride;
        break;
    case VERTEX_ARRAY_DIFFUSE:
        this->diffusePtr = ptr;
        this->diffuseStride = stride;
        break;
    }
}

void NspireGfx::SetColorOp(TextureOpComponent component, ColorOp op)
{
    if (component == COMPONENT_RGB)
    {
        this->colorOpRgb = op;
    }
    else
    {
        this->colorOpAlpha = op;
    }
}

void NspireGfx::SetTextureFactor(ZunColor factor)
{
    this->textureFactor = factor;
}

void NspireGfx::SetTransformMatrix(TransformMatrix type, const ZunMatrix &matrix)
{
    switch (type)
    {
    case MATRIX_MODEL:
        this->model = matrix;
        break;
    case MATRIX_VIEW:
        this->view = matrix;
        break;
    case MATRIX_PROJECTION:
        this->projection = matrix;
        break;
    case MATRIX_TEXTURE:
        this->textureMatrix = matrix;
        break;
    }
}

void NspireGfx::SetTextureFilter()
{
}

void NspireGfx::GetViewport(u32 *viewport)
{
    viewport[0] = (u32)this->viewport[0];
    viewport[1] = (u32)this->viewport[1];
    viewport[2] = (u32)this->viewport[2];
    viewport[3] = (u32)this->viewport[3];
}

void NspireGfx::GetDepthRange(f32 *depthRange)
{
    depthRange[0] = this->depthNear;
    depthRange[1] = this->depthFar;
}

void NspireGfx::SetViewport(i32 x, i32 y, i32 width, i32 height)
{
    this->viewport[0] = x;
    this->viewport[1] = y;
    this->viewport[2] = width;
    this->viewport[3] = height;
}

void NspireGfx::SetDepthRange(f32 nearPlane, f32 farPlane)
{
    this->depthNear = nearPlane;
    this->depthFar = farPlane;
}

void NspireGfx::Enable(Capabilities cap)
{
    if (cap == CAPS_BLEND)
    {
        this->blendEnabled = 1;
    }
    else if (cap == CAPS_DEPTH_TEST)
    {
        this->depthTestEnabled = 1;
    }
}

bool NspireGfx::HasError()
{
    return false;
}

void NspireGfx::SetBlendMode(BlendMode mode)
{
    /* Debug hook: NSP_NO_ADD=1 forces every sprite through normal alpha
     * blending, to tell "the ANM really asked for additive" apart from
     * "our additive path is wrong". */
    static const int s_noAdd = getenv("NSP_NO_ADD") != NULL ? 1 : 0;
    this->blendMode = (s_noAdd != 0) ? BLEND_INV_SRC_ALPHA : mode;
}

void NspireGfx::SetDepthMask(bool enable)
{
    this->depthMask = enable ? 1 : 0;
}

void NspireGfx::SetDepthFunc(DepthFunc func)
{
    this->depthFunc = func;
}

void NspireGfx::SetClearDepth(f32 depth)
{
    f32 v = depth * 65535.0f;
    if (v < 0.0f)
    {
        v = 0.0f;
    }
    if (v > 65535.0f)
    {
        v = 65535.0f;
    }
    (void)v;
    this->clearDepth = (u8)(depth * 255.0f + 0.5f);
}

void NspireGfx::SetClearColor(f32 r, f32 g, f32 b, f32 a)
{
    i32 ri = (i32)(r * 255.0f);
    i32 gi = (i32)(g * 255.0f);
    i32 bi = (i32)(b * 255.0f);
    i32 ai = (i32)(a * 255.0f);
    this->clearColor = ((u32)ai << 24) | ((u32)ri << 16) | ((u32)gi << 8) | (u32)bi;
}

/* Coarse per-frame cost breakdown in whole milliseconds, sampled by the
 * platform heartbeat so a slow device run can be attributed without a profiler. */
u32 g_NspireClearMs;
u32 g_NspireDrawMs;
/* Clears issued in the current frame: the render path clears more than once per
 * frame during fades, and the log cannot tell one 24 ms clear from six. */
u32 g_NspireClearN;

/* Per-draw-call breakdown of the previous frame, so a device log can show where
 * the draw time actually goes (call count, primitives, pixels, milliseconds). */
u32 g_NspireCallMs[NSP_CALL_MAX];
i32 g_NspireCallLean[NSP_CALL_MAX];
i32 g_NspireCallGen[NSP_CALL_MAX];
i32 g_NspireCallWhy[NSP_CALL_MAX];
i32 g_NspireCallFastPx[NSP_CALL_MAX];
i32 g_NspireCallPrims[NSP_CALL_MAX];
i32 g_NspireCallPx[NSP_CALL_MAX];
i32 g_NspireCallCount[NSP_CALL_MAX];
i32 g_NspireCallN;
/* Temporary diagnostic: raw per-call state so a log can show which field makes
 * a draw call differ from the previous frame. */
u32 g_NspireCallSt[NSP_CALL_MAX][12];
/* Asset name of each call's texture, so the per-call log can be read without a
 * separate texture table dump. */
char g_NspireCallName[NSP_CALL_MAX][20];
/* Set by the asset loader right before an upload: the basename ends up in the
 * texture, so a log line can say which picture a draw call paints. */
const char *g_NspireTexNameHint = NULL;
u32 g_NspireDrawCallsLast;
u32 g_NspirePixelsLast;
u32 g_NspirePixelsFastLast;

void NspireGfx::Clear(u32 clearBits)
{
    const u32 tClear0 = nsp_millis();
    g_NspireClearN++;
    this->depthWritten = 0;
    /* The composite cache restores the whole framebuffer at the first draw
     * call of the frame, which makes clearing it first pure waste. */
    const bool compositeRestores = NspBgCacheEnabled() && s_compValid != 0 && s_compP != 0;
    if ((clearBits & CLEAR_COLOR_BUFFER) != 0 && !compositeRestores)
    {
        u16 c = rgb_to_565((i32)((this->clearColor >> 16) & 0xFF), (i32)((this->clearColor >> 8) & 0xFF),
                           (i32)(this->clearColor & 0xFF));
        /* 32-bit stores: adjacent pixels are contiguous in the rotated layout
         * and both dimensions are even, so a full screen is 38400 words. */
        u32 *p = (u32 *)this->framebuffer;
        const u32 c2 = ((u32)c << 16) | (u32)c;
        i32 n = (FB_W * FB_H) / 2;
        while (n-- > 0)
        {
            *p++ = c2;
        }
    }
    if (s_nspDepthOn && (clearBits & CLEAR_DEPTH_BUFFER) != 0 && !(compositeRestores && s_compHasDepth != 0))
    {
        u32 *p = (u32 *)this->depthBuffer;
        const u32 d4 = ((u32)this->clearDepth << 24) | ((u32)this->clearDepth << 16) |
                       ((u32)this->clearDepth << 8) | (u32)this->clearDepth;
        i32 n = (FB_W * FB_H) / 4;
        while (n-- > 0)
        {
            *p++ = d4;
        }
    }

    g_NspireClearMs += nsp_millis() - tClear0;
}

/* ---------------------------------------------------------------- textures */

GfxTextureHandle NspireGfx::CreateTexture()
{
    static u32 s_created;

    for (i32 i = 1; i < NSPIRE_GFX_MAX_TEXTURES; i++)
    {
        if (this->textures[i].used == 0)
        {
            this->textures[i].used = 1;
            this->textures[i].pixels = NULL;
            this->textures[i].width = 0;
            this->textures[i].height = 0;
            this->textures[i].hasAlpha = 0;
            this->textures[i].kind = 0;
            return GfxTextureHandle((u32)i);
        }
    }
    return GfxTextureHandle();
}

void NspireGfx::BindTexture(GfxTextureHandle handle)
{
    this->boundTexture = handle;
}

void NspireGfx::DeleteTexture(GfxTextureHandle handle)
{
    u32 id = handle.id;
    if (id == 0 || id >= NSPIRE_GFX_MAX_TEXTURES)
    {
        return;
    }
    if (this->textures[id].pixels != NULL)
    {
        free(this->textures[id].pixels);
        this->textures[id].pixels = NULL;
    }
    this->textures[id].used = 0;
}

void NspireGfxDbgTex(u32 w, u32 h, int fmt)
{
    if (g_NspireDrawDebug)
    {
        static int n = 0;
        if (n < 60)
        {
            n++;
            fprintf(stderr, "[tex] %ux%u fmt*100+type=%d\n", w, h, fmt);
        }
    }
}

/* Turn an alpha texture into 565 + a bit-15 keep-mask. Soft alpha edges are
 * thresholded (>= 50%) because scene sprites in this game are hard-edged and
 * the cut-out loop is an order of magnitude cheaper than full blending.
 *
 * Turn a binary-alpha texture (alpha either fully clear or fully opaque) into a
 * 565 image whose bit 15 marks "keep this pixel". Such textures - every sprite
 * sheet in this game - then render with a plain texel copy instead of a full
 * alpha-blend path, which is roughly ten times cheaper per pixel. */
static void NspireMakeBinaryAlphaMask(NspireGfxTexture *tex)
{
    static const u8 k4to5[16] = {0, 2, 4, 6, 8, 10, 12, 15, 17, 19, 21, 23, 25, 27, 29, 31};
    static const u8 k4to6[16] = {0, 4, 8, 12, 16, 21, 25, 29, 33, 37, 42, 46, 50, 54, 58, 63};

    if (tex->pixels == NULL || tex->width <= 0 || tex->height <= 0)
    {
        return;
    }
    if (tex->kind != 1 && tex->kind != 2)
    {
        return;
    }

    const size_t count = (size_t)tex->width * (size_t)tex->height;
    const u16 cut = (tex->kind == 1) ? 0x8 : 0x1;
    const u16 full = (tex->kind == 1) ? 0xF : 0x1;

    /* Only hard-edged art may be turned into a cut-out: panels and gradients use
     * alpha as an opacity ramp and must keep the general blending path. */
    size_t soft = 0;
    size_t visible = 0;
    for (size_t i = 0; i < count; i++)
    {
        const u16 p = tex->pixels[i];
        const u16 a = (tex->kind == 1) ? (u16)((p >> 12) & 0xF) : (u16)((p >> 15) & 0x1);
        if (a != 0)
        {
            visible++;
            if (a != full)
            {
                soft++;
            }
        }
    }
    if (visible == 0 || soft * 20 > visible)
    {
        return; /* more than 5% soft edge pixels: keep full alpha blending */
    }

    for (size_t i = 0; i < count; i++)
    {
        const u16 p = tex->pixels[i];
        u16 a;
        u16 r5;
        u16 g6;
        u16 b5;
        if (tex->kind == 1)
        {
            a = (u16)((p >> 12) & 0xF);
            r5 = k4to5[(p >> 8) & 0xF];
            g6 = k4to6[(p >> 4) & 0xF];
            b5 = k4to5[p & 0xF];
        }
        else
        {
            a = (u16)((p >> 15) & 0x1);
            r5 = (u16)((p >> 10) & 0x1F);
            g6 = (u16)(((p >> 5) & 0x1F) * 63 / 31);
            b5 = (u16)(p & 0x1F);
        }
        tex->pixels[i] = (a >= cut) ? (u16)(0x8000 | (r5 << 11) | (g6 << 5) | b5) : 0x0000;
    }
    tex->kind = 3;
}


/* A 1x1 texture makes every pixel of a span identical, so the texel and
 * colour-op cascade collapses to a single colour.  Blending a constant costs
 * about a quarter of what re-deriving the texel per pixel does, which is what
 * the menu's flat overlays (76 560 px each) were paying. */
static inline i32 NspClamp255(i32 v)
{
    return (v < 0) ? 0 : ((v > 255) ? 255 : v);
}

template <bool TESTZ, bool WRITEZ>
static __attribute__((noinline)) void NspSpanFlatZT(u16 *dst, u8 *dep, i32 r, i32 g, i32 b, i32 alpha, i32 n,
                                                    i32 sz, i32 dz)
{
    const u16 c = rgb_to_565(r, g, b);
    if (alpha >= 255)
    {
        for (i32 i = 0; i < n; i++)
        {
            const i32 z = NspClamp255(sz >> 16);
            if (TESTZ && z > (i32)dep[i])
            {
                sz += dz;
                continue;
            }
            if (WRITEZ)
            {
                dep[i] = (u8)z;
            }
            dst[i] = c;
            sz += dz;
        }
        return;
    }
    const i32 ia = 255 - alpha;
    for (i32 i = 0; i < n; i++)
    {
        const i32 z = NspClamp255(sz >> 16);
        if (TESTZ && z > (i32)dep[i])
        {
            sz += dz;
            continue;
        }
        const i32 d = dst[i];
        const i32 dr = k5to8[(d >> 11) & 0x1F];
        const i32 dg = k6to8[(d >> 5) & 0x3F];
        const i32 db = k5to8[d & 0x1F];
        dst[i] = rgb_to_565(NspDiv255(r * alpha + dr * ia), NspDiv255(g * alpha + dg * ia),
                            NspDiv255(b * alpha + db * ia));
        if (WRITEZ)
        {
            dep[i] = (u8)z;
        }
        sz += dz;
    }
}

static __attribute__((noinline)) void NspSpanFlatZ(u16 *dst, u8 *dep, i32 r, i32 g, i32 b, i32 alpha, i32 n,
                                                    i32 sz, i32 dz, int testZ, int writeZ)
{
    if (testZ != 0)
    {
        if (writeZ != 0)
        {
            NspSpanFlatZT<true, true>(dst, dep, r, g, b, alpha, n, sz, dz);
        }
        else
        {
            NspSpanFlatZT<true, false>(dst, dep, r, g, b, alpha, n, sz, dz);
        }
    }
    else if (writeZ != 0)
    {
        NspSpanFlatZT<false, true>(dst, dep, r, g, b, alpha, n, sz, dz);
    }
    else
    {
        NspSpanFlatZT<false, false>(dst, dep, r, g, b, alpha, n, sz, dz);
    }
}

/* 565-space blend with 4-bit alpha: three lookup tables replace the per-pixel
 * multiply + divide chain of the exact path (which costs ~937 ns/px on a CX vs
 * ~221 ns/px for a plain copy).  Weighted rounding is exact for the 0 and 15
 * endpoints, so fully transparent / fully opaque texels are bit-identical. */
static u8 kBlend5[16 * 32 * 32];
static u8 kBlend6[16 * 64 * 64];
static bool s_blendTablesBuilt;
u32 g_NspireWhyFrame;
u32 g_NspireWhyFrom;

static void NspireBuildBlendTables(void)
{
    if (s_blendTablesBuilt)
    {
        return;
    }
    for (u32 a = 0; a < 16; a++)
    {
        for (u32 s = 0; s < 32; s++)
        {
            for (u32 d = 0; d < 32; d++)
            {
                kBlend5[(a << 10) | (s << 5) | d] = (u8)((s * a + d * (15 - a) + 7) / 15);
            }
        }
        for (u32 s = 0; s < 64; s++)
        {
            for (u32 d = 0; d < 64; d++)
            {
                kBlend6[(a << 12) | (s << 6) | d] = (u8)((s * a + d * (15 - a) + 7) / 15);
            }
        }
    }
    s_blendTablesBuilt = true;
}

/* Blend one scanline of an ARGB4444 / ARGB1555 texture over the framebuffer in
 * 565 space.  Called only when the vertex colour and texture factor are white,
 * so no modulation applies and no depth test/write happens. */
/* Constant-colour span: a 1x1 texture (the screen darkening overlays) samples the
 * same texel for every pixel, so the expensive part - the texel fetch, the UV
 * clamp and the colour maths - can be done once per span instead of 19200 times. */
static __attribute__((noinline)) void NspSpanConst(u16 *dst, u8 *dep, i32 r, i32 g, i32 b, i32 alpha,
                                                   i32 n, int testZ, int writeZ, u8 z)
{
    if (alpha >= 255)
    {
        const u16 c = rgb_to_565(r, g, b);
        if (testZ != 0)
        {
            for (i32 i = 0; i < n; i++, dst++, dep++)
            {
                if (z <= (i32)*dep)
                {
                    if (writeZ != 0)
                    {
                        *dep = z;
                    }
                    *dst = c;
                }
            }
        }
        else
        {
            for (i32 i = 0; i < n; i++, dst++)
            {
                *dst = c;
            }
        }
        return;
    }
    if (alpha <= 0)
    {
        return;
    }
    for (i32 i = 0; i < n; i++, dst++, dep++)
    {
        if (testZ != 0 && z > (i32)*dep)
        {
            continue;
        }
        const u16 d = *dst;
        const i32 dr = k5to8[(d >> 11) & 0x1F];
        const i32 dg = k6to8[(d >> 5) & 0x3F];
        const i32 db = k5to8[d & 0x1F];
        *dst = rgb_to_565(NspDiv255(r * alpha + dr * (255 - alpha)),
                          NspDiv255(g * alpha + dg * (255 - alpha)),
                          NspDiv255(b * alpha + db * (255 - alpha)));
        if (writeZ != 0)
        {
            *dep = z;
        }
    }
}

static __attribute__((noinline)) void NspSpanBlend565(u16 *dst, u8 *dep, const u16 *tex, u32 texH, i32 texW,
                                                      i32 kind, u32 su, u32 sv, u32 du, u32 dv, i32 n,
                                                      int testZ, int writeZ, u8 z)
{
    const i32 th = (i32)texH;
    for (i32 i = 0; i < n; i++, su += du, sv += dv)
    {
        i32 tu = (i32)(su >> 16);
        i32 tv = (i32)(sv >> 16);
        if (tu < 0)
        {
            tu = 0;
        }
        else if (tu >= texW)
        {
            tu = texW - 1;
        }
        if (tv < 0)
        {
            tv = 0;
        }
        else if (tv >= th)
        {
            tv = th - 1;
        }
        const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
        const u32 a = (kind == 1) ? ((texel >> 12) & 0xF) : (u32)((texel >> 15) & 1) * 15u;
        if (a == 0)
        {
            continue;
        }
        u16 src565;
        if (kind == 1)
        {
            src565 = k4444To565[texel & 0xFFF];
        }
        else
        {
            const u32 r5 = (texel >> 10) & 0x1F;
            const u32 g5 = (texel >> 5) & 0x1F;
            const u32 b5 = texel & 0x1F;
            src565 = (u16)((r5 << 11) | (((g5 * 63u + 15u) / 31u) << 5) | b5);
        }
        if (a == 15)
        {
            if (testZ == 0 || z <= dep[i])
            {
                dst[i] = src565;
                if (writeZ != 0)
                {
                    dep[i] = z;
                }
            }
            continue;
        }
        const u16 d = dst[i];
        const u32 sr = (src565 >> 11) & 0x1F;
        const u32 sg = (src565 >> 5) & 0x3F;
        const u32 sb = src565 & 0x1F;
        const u32 dr = (d >> 11) & 0x1F;
        const u32 dg = (d >> 5) & 0x3F;
        const u32 db = d & 0x1F;
        const u32 rr = kBlend5[(a << 10) | (sr << 5) | dr];
        const u32 gg = kBlend6[(a << 12) | (sg << 6) | dg];
        const u32 bb = kBlend5[(a << 10) | (sb << 5) | db];
        if (testZ == 0 || z <= dep[i])
        {
            dst[i] = (u16)((rr << 11) | (gg << 5) | bb);
            if (writeZ != 0)
            {
                dep[i] = z;
            }
        }
    }
}

/* A texture whose alpha is only fully-off or fully-on does not need the
 * general blend path: it can be stored as RGB565 plus a keep-mask in bit 15 and
 * drawn with the lean copy loop, which is several times cheaper per pixel.
 * A1R5G5B5 is binary by construction; A4R4G4B4 is converted only when every
 * texel really is 0 or 15, so soft edges keep the exact blend path. */
static void NspireNormaliseBinaryAlpha(NspireGfxTexture *tex)
{
    static const bool disabled = getenv("NSP_NO_NORM") != NULL;
    if (disabled)
    {
        return;
    }
    const u32 count = tex->width * tex->height;
    if (tex->kind == 1)
    {
        /* Only textures whose alpha really is fully-off / fully-on may take the
         * cut-out path: forcing it on soft-edged sprites punches visible holes
         * in portraits and CG panels (checked on the character-select screen). */
        bool binary = true;
        for (u32 i = 0; i < count && binary; i++)
        {
            const u16 a = (u16)((tex->pixels[i] >> 12) & 0xF);
            if (a > 0 && a < 0xF)
            {
                binary = false;
            }
        }
        if (!binary)
        {
            return;
        }
    }
    else if (tex->kind != 2)
    {
        return;
    }

    for (u32 i = 0; i < count; i++)
    {
        const u16 p = tex->pixels[i];
        u16 on;
        u16 r5;
        u16 g6;
        u16 b5;
        if (tex->kind == 1)
        {
            on = (u16)(((p >> 12) & 0xF) != 0);
            r5 = k4to5[(p >> 8) & 0xF];
            g6 = k4to6[(p >> 4) & 0xF];
            b5 = k4to5[p & 0xF];
        }
        else
        {
            on = (u16)((p >> 15) & 0x1);
            r5 = (u16)((p >> 10) & 0x1F);
            g6 = (u16)((((p >> 5) & 0x1F) * 63u + 15u) / 31u);
            b5 = (u16)(p & 0x1F);
        }
        tex->pixels[i] = on != 0 ? (u16)(0x8000 | (r5 << 11) | (g6 << 5) | b5) : 0x0000;
    }
    tex->kind = 3;
}

/* ARGB4444 span with per-pixel depth (LEQUAL).  The stage background is
 * emitted as ~450 small triangles whose z varies across the surface, so the
 * constant-depth span helpers above never apply to it and every pixel used to
 * crawl through the fully general loop.  This reproduces that loop's math for
 * the very common "white vertex colour, white texture factor, MODULATE,
 * 4-bit alpha" case -- 8-bit blending with the exact same rounding -- but with
 * no UV-negativity checks, no colour-op branches and no texel-format ladder. */
/* Branchless clamp.  The ARM926 has no CMOV but ARMv5 conditional execution
 * turns both of these into a compare plus a predicated move, which is far
 * cheaper than the predicted-wrong branch the old if-chain produced for every
 * single pixel of a full-screen sprite. */
static inline __attribute__((always_inline)) i32 NspClampI(i32 v, i32 lo, i32 hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline __attribute__((always_inline)) u32 NspMinU(u32 a, u32 b)
{
    return a < b ? a : b;
}

/* The four depth cases are template parameters rather than runtime flags: the
 * per-pixel "should I test / should I write" branches used to cost more than
 * the blend itself for the flat 2D layers that make up the menus. */
template <bool TESTZ, bool WRITEZ>
static __attribute__((noinline)) void NspSpanBlend4444ZT(u16 *dst, u8 *dep, const u16 *tex, u32 texH, i32 texW,
                                                         i32 su, i32 sv, i32 du, i32 dv, i32 n, i32 sz, i32 dz,
                                                         const u8 *aLut)
{
    const i32 th = (i32)texH;
    for (i32 i = 0; i < n; i++, su += du, sv += dv, sz += dz)
    {
        if (TESTZ || WRITEZ)
        {
            const i32 z = NspClamp255(sz >> 16);
            if (TESTZ && (u8)z > dep[i])
            {
                continue;
            }
            if (WRITEZ)
            {
                dep[i] = (u8)z;
            }
        }
        const i32 tu = NspClampI(su >> 16, 0, texW - 1);
        const i32 tv = NspClampI(sv >> 16, 0, th - 1);
        const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
        const i32 alpha = (i32)aLut[(texel >> 12) & 0xF];
        if (alpha == 0)
        {
            continue;
        }
        const i32 r = (i32)((texel >> 8) & 0xF) * 17;
        const i32 g = (i32)((texel >> 4) & 0xF) * 17;
        const i32 b = (i32)(texel & 0xF) * 17;
        if (alpha >= 255)
        {
            dst[i] = rgb_to_565(r, g, b);
            continue;
        }
        const u16 d = dst[i];
        const i32 ia = 255 - alpha;
        dst[i] = rgb_to_565(NspDiv255(r * alpha + (i32)k5to8[(d >> 11) & 0x1F] * ia),
                            NspDiv255(g * alpha + (i32)k6to8[(d >> 5) & 0x3F] * ia),
                            NspDiv255(b * alpha + (i32)k5to8[d & 0x1F] * ia));
    }
}


/* ------------------------------------------------------------ GBA alpha ---- */
/* GBA hardware has exactly two blend levels: opaque and 50%.  Soft per-pixel
 * alpha costs three table lookups and six multiplies here, which is more than
 * the rasteriser can pay; quantising to a 1-bit cutout plus a 50% average
 * brings the whole stage class down to a couple of ALU ops per pixel. */
template <bool TESTZ, bool WRITEZ, bool HALF>
static __attribute__((noinline)) void NspSpanGba4444ZT(u16 *dst, u8 *dep, const u16 *tex, u32 texH,
                                                       i32 texW, i32 su, i32 sv, i32 du, i32 dv,
                                                       i32 n, i32 sz, i32 dz)
{
    for (i32 i = 0; i < n; i++)
    {
        const u32 tu = (su & 0x80000000) ? 0u : NspMinU((u32)(su >> 16), (u32)texW - 1u);
        const u32 tv = (sv & 0x80000000) ? 0u : NspMinU((u32)(sv >> 16), texH - 1u);
        const u8 z = NspClamp255(sz >> 16);
        const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
        if (TESTZ || WRITEZ)
        {
            if (TESTZ && dep[i] < z)
            {
                su += du; sv += dv; sz += dz;
                continue;
            }
            if (WRITEZ) { dep[i] = z; }
        }
        if ((texel >> 12) >= 8)
        {
            const u16 src = k4444To565[texel & 0x0FFFu];
            if (HALF)
            {
                const u16 d = dst[i];
                dst[i] = (u16)(((d & 0xF7DEu) >> 1) + ((src & 0xF7DEu) >> 1));
            }
            else
            {
                dst[i] = src;
            }
        }
        su += du; sv += dv; sz += dz;
    }
}

static __attribute__((noinline)) void NspSpanGba4444Z(u16 *dst, u8 *dep, const u16 *tex, u32 texH,
                                                      i32 texW, i32 su, i32 sv, i32 du, i32 dv,
                                                      i32 n, int testZ, int writeZ, i32 sz, i32 dz,
                                                      int half)
{
    const int t = (testZ != 0) ? 1 : 0;
    const int w = (writeZ != 0) ? 1 : 0;
    if (half != 0)
    {
        if (t && w) { NspSpanGba4444ZT<true, true, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz); }
        else if (t) { NspSpanGba4444ZT<true, false, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz); }
        else if (w) { NspSpanGba4444ZT<false, true, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz); }
        else { NspSpanGba4444ZT<false, false, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz); }
        return;
    }
    if (t && w) { NspSpanGba4444ZT<true, true, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz); }
    else if (t) { NspSpanGba4444ZT<true, false, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz); }
    else if (w) { NspSpanGba4444ZT<false, true, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz); }
    else { NspSpanGba4444ZT<false, false, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz); }
}

static __attribute__((noinline)) void NspSpanBlend4444Z(u16 *dst, u8 *dep, const u16 *tex, u32 texH, i32 texW,
                                                        i32 su, i32 sv, i32 du, i32 dv, i32 n, int testZ,
                                                        int writeZ, i32 sz, i32 dz, i32 tfA)
{
    /* The 4-bit alpha ladder is a draw constant once the texture factor has
     * been folded in; building sixteen entries here removes a multiply and a
     * divide-by-255 from every pixel. */
    u8 aLut[16];
    for (i32 a4 = 0; a4 < 16; a4++)
    {
        i32 a = a4 * 17;
        if (tfA != 255)
        {
            a = NspDiv255(a * tfA);
        }
        aLut[a4] = (u8)a;
    }

    if (testZ == 0)
    {
        if (writeZ == 0)
        {
            NspSpanBlend4444ZT<false, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, aLut);
        }
        else
        {
            NspSpanBlend4444ZT<false, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, aLut);
        }
        return;
    }
    if (writeZ == 0)
    {
        NspSpanBlend4444ZT<true, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, aLut);
    }
    else
    {
        NspSpanBlend4444ZT<true, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, aLut);
    }
}

/* Opaque RGB565 texture (optionally carrying a 1-bit alpha mask) blended at a
 * single constant alpha: the vertex colour is white and the colour operation
 * leaves the texel untouched, so every pixel is just "lerp the destination
 * toward the texel".  These are the title-screen layers and the stage smoke
 * overlays; each covers 76 560 pixels and used to walk the general loop at
 * 700-900 ns per pixel because no specialised kernel accepted them. */
template <bool TESTZ, bool WRITEZ, bool MASK>
static __attribute__((noinline)) void NspSpan565AlphaZT(u16 *dst, u8 *dep, const u16 *tex, u32 texH, i32 texW,
                                                        i32 su, i32 sv, i32 du, i32 dv, i32 n, i32 sz, i32 dz,
                                                        i32 alpha)
{
    const i32 ia = 255 - alpha;
    for (i32 i = 0; i < n; i++, su += du, sv += dv, sz += dz)
    {
        if (TESTZ || WRITEZ)
        {
            const i32 z = NspClamp255(sz >> 16);
            if (TESTZ && (u8)z > dep[i])
            {
                continue;
            }
            if (WRITEZ)
            {
                dep[i] = (u8)z;
            }
        }
        const i32 tu = NspClampI(su >> 16, 0, texW - 1);
        const i32 tv = NspClampI(sv >> 16, 0, (i32)texH - 1);
        const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
        if (MASK && (texel & 0x8000u) == 0)
        {
            continue;
        }
        const u16 d = dst[i];
        dst[i] = rgb_to_565(
            NspDiv255((i32)k5to8[(texel >> 11) & 0x1F] * alpha + (i32)k5to8[(d >> 11) & 0x1F] * ia),
            NspDiv255((i32)k6to8[(texel >> 5) & 0x3F] * alpha + (i32)k6to8[(d >> 5) & 0x3F] * ia),
            NspDiv255((i32)k5to8[texel & 0x1F] * alpha + (i32)k5to8[d & 0x1F] * ia));
    }
}

static __attribute__((noinline)) void NspSpan565AlphaZ(u16 *dst, u8 *dep, const u16 *tex, u32 texH, i32 texW,
                                                       i32 su, i32 sv, i32 du, i32 dv, i32 n, int testZ,
                                                       int writeZ, i32 sz, i32 dz, i32 alpha, int mask)
{
    const int tz = (testZ != 0) ? 1 : 0;
    const int wz = (writeZ != 0) ? 1 : 0;
    if (mask == 0)
    {
        if (tz == 0 && wz == 0)
        {
            NspSpan565AlphaZT<false, false, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, alpha);
        }
        else if (tz == 0)
        {
            NspSpan565AlphaZT<false, true, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, alpha);
        }
        else if (wz == 0)
        {
            NspSpan565AlphaZT<true, false, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, alpha);
        }
        else
        {
            NspSpan565AlphaZT<true, true, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, alpha);
        }
        return;
    }
    if (tz == 0 && wz == 0)
    {
        NspSpan565AlphaZT<false, false, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, alpha);
    }
    else if (tz == 0)
    {
        NspSpan565AlphaZT<false, true, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, alpha);
    }
    else if (wz == 0)
    {
        NspSpan565AlphaZT<true, false, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, alpha);
    }
    else
    {
        NspSpan565AlphaZT<true, true, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, alpha);
    }
}

/* Tinted ARGB4444 texture: the primitive's vertex colour and the texture
 * factor are constant for the whole triangle, so every output channel is a
 * function of a single 4-bit texel field and a 16-entry table can replace all
 * of the per-pixel /255 work.  This is the stage-background layer (why=0x5C):
 * a tinted, alpha-blended quad that used to cost ~2.6 us per pixel because the
 * general loop's body is far larger than the 16 KiB instruction cache. */
template <bool TESTZ, bool WRITEZ>
static inline void NspSpanTint4444ZT(u16 *dst, u8 *dep, const u16 *tex, u32 texH, i32 texW, i32 su,
                                     i32 sv, i32 du, i32 dv, i32 n, i32 sz, i32 dz, const u8 *tR,
                                     const u8 *tG, const u8 *tB, const u8 *tA)
{
    for (i32 i = 0; i < n; i++, dst++, dep++, su += du, sv += dv, sz += dz)
    {
        if (TESTZ || WRITEZ)
        {
            i32 z = sz >> 16;
            if (z < 0)
            {
                z = 0;
            }
            else if (z > 255)
            {
                z = 255;
            }
            if (TESTZ && (u8)z > *dep)
            {
                continue;
            }
            if (WRITEZ)
            {
                *dep = (u8)z;
            }
        }
        i32 tu = su >> 16;
        if (tu < 0)
        {
            tu = 0;
        }
        else if (tu >= texW)
        {
            tu = texW - 1;
        }
        i32 tv = sv >> 16;
        if (tv < 0)
        {
            tv = 0;
        }
        else if (tv >= (i32)texH)
        {
            tv = (i32)texH - 1;
        }
        const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
        const i32 a = (i32)tA[(texel >> 12) & 0xF];
        if (a == 0)
        {
            continue;
        }
        const i32 ia = 255 - a;
        *dst = rgb_to_565(
            NspDiv255((i32)tR[(texel >> 8) & 0xF] * a + (i32)k5to8[(*dst >> 11) & 0x1F] * ia),
            NspDiv255((i32)tG[(texel >> 4) & 0xF] * a + (i32)k6to8[(*dst >> 5) & 0x3F] * ia),
            NspDiv255((i32)tB[texel & 0xF] * a + (i32)k5to8[*dst & 0x1F] * ia));
    }
}

static __attribute__((noinline)) void NspSpanTint4444Z(u16 *dst, u8 *dep, const u16 *tex, u32 texH,
                                                       i32 texW, i32 su, i32 sv, i32 du, i32 dv,
                                                       i32 n, int testZ, int writeZ, i32 sz, i32 dz,
                                                       const u8 *tR, const u8 *tG, const u8 *tB,
                                                       const u8 *tA)
{
    const bool tz = testZ != 0;
    const bool wz = writeZ != 0;
    if (!tz && !wz)
    {
        NspSpanTint4444ZT<false, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, tR, tG, tB, tA);
    }
    else if (!tz)
    {
        NspSpanTint4444ZT<false, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, tR, tG, tB, tA);
    }
    else if (!wz)
    {
        NspSpanTint4444ZT<true, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, tR, tG, tB, tA);
    }
    else
    {
        NspSpanTint4444ZT<true, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, tR, tG, tB, tA);
    }
}

/* Masked colour-keyed RGB565 copy with a constant channel scale and a per-pixel
 * depth walk: this is the stage background mesh (why=0x04).  It used to be the
 * single most expensive thing on the screen: the general loop is the only path
 * that walks z per pixel, and its body does not fit the instruction cache, so
 * ~113 k pixels per frame cost ~2.6 us each.  Every output channel here is a
 * function of one 5/6-bit texel field, so three tables turn the whole pixel
 * into three lookups and an OR. */
template <bool TESTZ, bool WRITEZ, bool MASK>
static inline void NspSpanCopyTintZT(u16 *dst, u8 *dep, const u16 *tex, u32 texH, i32 texW, i32 su,
                                     i32 sv, i32 du, i32 dv, i32 n, i32 sz, i32 dz, const u16 *oR,
                                     const u16 *oG, const u16 *oB)
{
#if !defined(NSP_NO_FASTSPAN_TINT)
    if (!TESTZ && !WRITEZ)
    {
        const i64 suEnd = (i64)su + (i64)du * (i64)(n - 1);
        const i64 svEnd = (i64)sv + (i64)dv * (i64)(n - 1);
        const i64 uLim = (i64)texW << 16;
        const i64 vLim = (i64)(i32)texH << 16;

        if (su >= 0 && sv >= 0 && suEnd >= 0 && suEnd < uLim && svEnd >= 0 && svEnd < vLim)
        {
            const size_t H = (size_t)texH;

            for (i32 i = 0; i < n; i++)
            {
                const u16 texel = tex[((size_t)((u32)su >> 16) * H) + (size_t)((u32)sv >> 16)];

                su += du;
                sv += dv;
                if (MASK && (texel & 0x8000u) == 0)
                {
                    continue;
                }
                dst[i] = (u16)(oR[(texel >> 11) & 0x1F] | oG[(texel >> 5) & 0x3F] | oB[texel & 0x1F]);
            }
            return;
        }
    }
#endif
    for (i32 i = 0; i < n; i++, dst++, dep++, su += du, sv += dv, sz += dz)
    {
        if (TESTZ || WRITEZ)
        {
            i32 z = sz >> 16;
            if (z < 0)
            {
                z = 0;
            }
            else if (z > 255)
            {
                z = 255;
            }
            if (TESTZ && (u8)z > *dep)
            {
                continue;
            }
            if (WRITEZ)
            {
                *dep = (u8)z;
            }
        }
        i32 tu = su >> 16;
        if (tu < 0)
        {
            tu = 0;
        }
        else if (tu >= texW)
        {
            tu = texW - 1;
        }
        i32 tv = sv >> 16;
        if (tv < 0)
        {
            tv = 0;
        }
        else if (tv >= (i32)texH)
        {
            tv = (i32)texH - 1;
        }
        const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
        if (MASK && (texel & 0x8000u) == 0)
        {
            continue;
        }
        *dst = (u16)(oR[(texel >> 11) & 0x1F] | oG[(texel >> 5) & 0x3F] | oB[texel & 0x1F]);
    }
}

static __attribute__((noinline)) void NspSpanCopyTintZ(u16 *dst, u8 *dep, const u16 *tex, u32 texH,
                                                       i32 texW, i32 su, i32 sv, i32 du, i32 dv,
                                                       i32 n, int testZ, int writeZ, i32 sz, i32 dz,
                                                       const u16 *oR, const u16 *oG, const u16 *oB,
                                                       int mask)
{
    if (testZ == 0 && writeZ == 0)
    {
        if (mask) { NspSpanCopyTintZT<false, false, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, oR, oG, oB); }
        else { NspSpanCopyTintZT<false, false, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, oR, oG, oB); }
    }
    else if (testZ == 0)
    {
        if (mask) { NspSpanCopyTintZT<false, true, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, oR, oG, oB); }
        else { NspSpanCopyTintZT<false, true, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, oR, oG, oB); }
    }
    else if (writeZ == 0)
    {
        if (mask) { NspSpanCopyTintZT<true, false, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, oR, oG, oB); }
        else { NspSpanCopyTintZT<true, false, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, oR, oG, oB); }
    }
    else
    {
        if (mask) { NspSpanCopyTintZT<true, true, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, oR, oG, oB); }
        else { NspSpanCopyTintZT<true, true, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, sz, dz, oR, oG, oB); }
    }
}

/* GL_COMBINE_RGB = GL_ADD against a white texture factor saturates every
 * channel to 255 before the blend, so these draws are nothing more than
 * "blend the destination toward white by the texel's alpha".  That makes the
 * result a function of the 4-bit alpha level and the destination channel
 * alone, so the five/six-bit outputs are precomputed once and the pixel loop
 * does three table reads: this is the state of the additive glow layers, which
 * used to walk the fully general loop at roughly 2 us per pixel. */
static u8 kWhiteTo5[16 * 32];
static u8 kWhiteTo6[16 * 64];
static bool s_whiteTablesBuilt;

static void NspireBuildWhiteBlendTables(void)
{
    if (s_whiteTablesBuilt)
    {
        return;
    }
    for (i32 a4 = 0; a4 < 16; a4++)
    {
        const i32 a = a4 * 17;
        const i32 ia = 255 - a;
        for (i32 d = 0; d < 32; d++)
        {
            kWhiteTo5[(a4 << 5) | d] = (u8)(((NspDiv255(255 * a + (i32)k5to8[d] * ia)) & 0xF8) >> 3);
        }
        for (i32 d = 0; d < 64; d++)
        {
            kWhiteTo6[(a4 << 6) | d] = (u8)(((NspDiv255(255 * a + (i32)k6to8[d] * ia)) & 0xFC) >> 2);
        }
    }
    s_whiteTablesBuilt = true;
}

/* ARGB4444 texture, white vertex colour and texture factor, ADD colour op,
 * constant window depth.  The alpha ladder runs before the texel fetch so a
 * rejected or written pixel behaves exactly like the general loop. */
template <bool TESTZ, bool WRITEZ>
static __attribute__((noinline)) void NspSpanWhite4444T(u16 *dst, u8 *dep, const u16 *tex, u32 texH, i32 texW,
                                                        i32 su, i32 sv, i32 du, i32 dv, i32 n, u8 z)
{
    const i32 th = (i32)texH;
    for (i32 i = 0; i < n; i++, su += du, sv += dv)
    {
        if (TESTZ && z > dep[i])
        {
            continue;
        }
        if (WRITEZ)
        {
            dep[i] = z;
        }
        const i32 tu = NspClampI(su >> 16, 0, texW - 1);
        const i32 tv = NspClampI(sv >> 16, 0, th - 1);
        const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
        const i32 a4 = (i32)((texel >> 12) & 0xF);
        if (a4 == 0)
        {
            continue;
        }
        const u16 d = dst[i];
        dst[i] = (u16)(((u32)kWhiteTo5[(a4 << 5) | (i32)(d >> 11)] << 11) |
                       ((u32)kWhiteTo6[(a4 << 6) | (i32)((d >> 5) & 0x3F)] << 5) |
                       (u32)kWhiteTo5[(a4 << 5) | (i32)(d & 0x1F)]);
    }
}

static __attribute__((noinline)) void NspSpanWhite4444(u16 *dst, u8 *dep, const u16 *tex, u32 texH, i32 texW,
                                                       i32 su, i32 sv, i32 du, i32 dv, i32 n, int testZ,
                                                       int writeZ, u8 z)
{
    if (testZ == 0)
    {
        if (writeZ == 0)
        {
            NspSpanWhite4444T<false, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, z);
        }
        else
        {
            NspSpanWhite4444T<false, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, z);
        }
        return;
    }
    if (writeZ == 0)
    {
        NspSpanWhite4444T<true, false>(dst, dep, tex, texH, texW, su, sv, du, dv, n, z);
    }
    else
    {
        NspSpanWhite4444T<true, true>(dst, dep, tex, texH, texW, su, sv, du, dv, n, z);
    }
}


/* Every HUD sprite in front.png - the 16x16 Chinese labels, the emblem and the
 * 32x32 panel tile - is drawn at half scale on the 320x240 screen, so a point
 * sample only ever sees one texel of each 2x2 block: 1-2 px strokes turn into
 * coloured moire and the 16 px labels collapse into an unreadable smear.
 *
 * Averaging each 2x2 block and replicating the average over the block makes
 * every 2:1 point sample return the box filtered value, which is exactly what
 * the 640x480 original looks like when it is scaled down.  It costs nothing
 * per pixel: the whole 256x256 atlas is 65 536 texels, touched once at upload.
 * Disable with NSP_NO_ATLASFILTER=1. */
static void NspPrefilterRect2x2(NspireGfxTexture *tex, i32 x0, i32 y0, i32 w, i32 h)
{
    if (tex->pixels == NULL || tex->kind != 1)
    {
        return;
    }

    const i32 hh = tex->height;

    for (i32 x = x0; x + 1 < x0 + w; x += 2)
    {
        for (i32 y = y0; y + 1 < y0 + h; y += 2)
        {
            u32 acc[4] = {0, 0, 0, 0};

            for (i32 dx = 0; dx < 2; dx++)
            {
                for (i32 dy = 0; dy < 2; dy++)
                {
                    const u16 p = tex->pixels[(size_t)(x + dx) * (size_t)hh + (size_t)(y + dy)];

                    acc[0] += (u32)((p >> 12) & 0xFu);
                    acc[1] += (u32)((p >> 8) & 0xFu);
                    acc[2] += (u32)((p >> 4) & 0xFu);
                    acc[3] += (u32)(p & 0xFu);
                }
            }

            const u16 avg = (u16)((((acc[0] + 2u) >> 2) << 12) | (((acc[1] + 2u) >> 2) << 8) |
                                  (((acc[2] + 2u) >> 2) << 4) | ((acc[3] + 2u) >> 2));

            for (i32 dx = 0; dx < 2; dx++)
            {
                for (i32 dy = 0; dy < 2; dy++)
                {
                    tex->pixels[(size_t)(x + dx) * (size_t)hh + (size_t)(y + dy)] = avg;
                }
            }
        }
    }
}

void NspireGfx::SetTextureImage(u32 width, u32 height, PixelFormat fmt, PixelDataType type, const void *data)
{
    NspireGfxDbgTex(width, height, (int)fmt * 100 + (int)type);
    u32 id = this->boundTexture.id;
    if (id == 0 || id >= NSPIRE_GFX_MAX_TEXTURES)
    {
        return;
    }

    if (id >= NSPIRE_GFX_MAX_TEXTURES)
    {
        nsp_log("[tex] bad id %d (max %d)\n", (int)id, (int)NSPIRE_GFX_MAX_TEXTURES);
        return;
    }

    NspireGfxTexture *tex = &this->textures[id];
    const i32 prevW = tex->width;
    const i32 prevH = tex->height;

    if (tex->pixels != NULL)
    {
        g_texBytes -= (u32)((u32)tex->width * (u32)tex->height * 2u);
        free(tex->pixels);
        tex->pixels = NULL;
    }

    tex->pixels = (u16 *)calloc((size_t)width * (size_t)height, sizeof(u16));
    if (tex->pixels != NULL)
    {
        g_texBytes += (u32)((u32)width * (u32)height * 2u);
        nsp_log("[tex] idx=%d %ux%u total=%u KiB %s\n", (int)id, (unsigned)width, (unsigned)height,
                (unsigned)(g_texBytes / 1024u), (g_NspireTexNameHint != NULL) ? g_NspireTexNameHint : "");
    }
    if (tex->pixels == NULL)
    {
        nsp_log("[tex] ALLOC FAILED %ux%u\n", (unsigned)width, (unsigned)height);
        tex->width = 0;
        tex->height = 0;
        return;
    }
    tex->width = (i32)width;
    tex->height = (i32)height;

    /* Remember which asset this texture came from (basename only). */
    if (g_NspireTexNameHint != NULL)
    {
        const char *base = g_NspireTexNameHint;
        for (const char *p = base; *p != '\0'; p++)
        {
            if (*p == '/' || *p == '\\')
            {
                base = p + 1;
            }
        }
        i32 n = 0;
        while (n < (i32)sizeof(tex->name) - 1 && base[n] != '\0')
        {
            tex->name[n] = base[n];
            n++;
        }
        tex->name[n] = '\0';
    }
    else if (prevW != (i32)width || prevH != (i32)height)
    {
        /* A second, nameless upload of the same image must not erase the
         * asset name: the atlas filters below key off it. */
        tex->name[0] = '\0';
    }

    u32 count = width * height;

    tex->srcBytes = (type == PIXEL_UNSIGNED_BYTE) ? ((fmt == PIXEL_RGBA) ? 4 : 3) : 2;

    if (data == NULL)
    {
        /* The engine uses a NULL upload purely to (re)size a texture before
         * writing it through SetTextureSubImage. */
        tex->hasAlpha = (fmt == PIXEL_RGBA) ? 1 : 0;
        for (u32 i = 0; i < count; i++)
        {
            tex->pixels[i] = rgb_to_565(0, 0, 0);
        }
        return;
    }

    /* Textures are stored column-major (index = u * height + v) because the
     * panel is mounted rotated: the rasterizer walks a scanline along screen Y,
     * which corresponds to the texture's V axis.  With the usual row-major
     * layout every texel fetch of a scanline landed in a different cache line
     * (measured 755 ns/px vs 91 ns/px for a contiguous walk). */
    if (type == PIXEL_UNSIGNED_SHORT_5_6_5 && data != NULL)
    {
        const u16 *src = (const u16 *)data;
        const u32 h = tex->height;
        const u32 w = tex->width;
        for (u32 y = 0; y < h; y++)
        {
            for (u32 x = 0; x < w; x++)
            {
                tex->pixels[((size_t)x * (size_t)h + (size_t)y)] = src[(size_t)y * (size_t)w + (size_t)x];
            }
        }
        tex->hasAlpha = 0;
        tex->kind = 0;
    }
    else if ((type == PIXEL_UNSIGNED_SHORT_4_4_4_4 || type == PIXEL_UNSIGNED_SHORT_5_5_5_1) && data != NULL)
    {
        const u16 *src = (const u16 *)data;
        const u32 h = tex->height;
        const u32 w = tex->width;
        for (u32 y = 0; y < h; y++)
        {
            for (u32 x = 0; x < w; x++)
            {
                tex->pixels[((size_t)x * (size_t)h + (size_t)y)] = src[(size_t)y * (size_t)w + (size_t)x];
            }
        }
        tex->hasAlpha = 1;
        tex->kind = (type == PIXEL_UNSIGNED_SHORT_5_5_5_1) ? 2 : 1;
        NspireNormaliseBinaryAlpha(tex);
        if (tex->kind == 3)
        {
            nsp_log("[texkind] idx=%u %ux%u binary alpha -> mask copy\n", (unsigned)id, (unsigned)w,
                    (unsigned)h);
        }
        /* Cut-out conversion is off: it turns soft alpha edges hard and the
         * texture atlas here mixes sprites with gradient panels.  Kept for
         * experiments (NSP_CUTOUT=1). */
        if (getenv("NSP_CUTOUT") != NULL)
        {
            NspireMakeBinaryAlphaMask(tex);
        }
    }
    else
    {
        /* PIXEL_UNSIGNED_BYTE: tightly packed RGB or RGBA rows */
        const u8 *src = (const u8 *)data;
        const i32 bpp = (fmt == PIXEL_RGBA) ? 4 : 3;
        const u32 h = tex->height;
        const u32 w = tex->width;
        for (u32 y = 0; y < h; y++)
        {
            for (u32 x = 0; x < w; x++)
            {
                const size_t i = (size_t)y * (size_t)w + (size_t)x;
                const u32 r = src[i * (size_t)bpp + 0];
                const u32 g = src[i * (size_t)bpp + 1];
                const u32 b = src[i * (size_t)bpp + 2];
                if (bpp == 4)
                {
                    tex->pixels[((size_t)x * (size_t)h + (size_t)y)] = argb_to_4444(src[i * 4 + 3], (i32)r, (i32)g, (i32)b);
                    tex->hasAlpha = 1;
                    tex->kind = 1;
                }
                else
                {
                    tex->pixels[((size_t)x * (size_t)h + (size_t)y)] = rgb_to_565((i32)r, (i32)g, (i32)b);
                    tex->hasAlpha = 0;
                    tex->kind = 0;
                }
            }
        }
        if (bpp == 4)
        {
            NspireNormaliseBinaryAlpha(tex);
            if (tex->kind == 3)
            {
                nsp_log("[texkind] idx=%u %ux%u binary alpha -> mask copy\n", (unsigned)id, (unsigned)w,
                        (unsigned)h);
            }
        }
    }
    if (tex != NULL)
    {
        tex->alphaDirty = 1;
    }

    if (tex->kind == 1 && tex->width == 256 && tex->height == 256 && tex->name[0] != '\0' &&
        strcmp(tex->name, "front.png") == 0 && getenv("NSP_NO_ATLASFILTER") == NULL)
    {
        /* Only the score-label band is filtered: every glyph there is drawn at half
         * scale, so a 2x2 box average reproduces exactly what a 2:1 point sample
         * picks, while the panel tile at (0,224) keeps its dither. */
        NspPrefilterRect2x2(tex, 0, 144, 80, 80);
        NspPrefilterRect2x2(tex, 32, 224, 96, 32);
    }

}

void NspireGfx::SetTextureSubImage(i32 xoffset, i32 yoffset, i32 width, i32 height, const void *data)
{
    u32 id = this->boundTexture.id;
    if (id == 0 || id >= NSPIRE_GFX_MAX_TEXTURES)
    {
        return;
    }
    NspireGfxTexture *tex = &this->textures[id];
    const u8 *src = (const u8 *)data;

    if (tex->srcBytes == 2)
    {
        /* Source is already RGB565 (full screen surface uploads). */
        const u16 *src16 = (const u16 *)data;
        for (i32 y = 0; y < height; y++)
        {
            i32 dy = yoffset + y;
            if (dy < 0 || dy >= tex->height)
            {
                continue;
            }
            const u16 *srow = src16 + (size_t)y * (size_t)width;
            for (i32 x = 0; x < width; x++)
            {
                i32 dx = xoffset + x;
                if (dx < 0 || dx >= tex->width)
                {
                    continue;
                }
                tex->pixels[((size_t)(dx) * (size_t)tex->height + (size_t)(dy))] = srow[x];
            }
        }
        tex->hasAlpha = 0;
        tex->kind = 0;
        return;
    }

    for (i32 y = 0; y < height; y++)
    {
        i32 dy = yoffset + y;
        if (dy < 0 || dy >= tex->height)
        {
            continue;
        }
        for (i32 x = 0; x < width; x++)
        {
            i32 dx = xoffset + x;
            if (dx < 0 || dx >= tex->width)
            {
                continue;
            }
            /* Sub-image uploads are tightly packed 3-byte RGB. */
            const u8 *p = src + ((size_t)y * (size_t)width + (size_t)x) * 3;
            tex->pixels[((size_t)(dx) * (size_t)tex->height + (size_t)(dy))] = rgb_to_565(p[0], p[1], p[2]);
        }
    }
    tex->hasAlpha = 0;
    tex->kind = 0;
    if (tex != NULL)
    {
        tex->alphaDirty = 1;
    }

}

void NspireGfx::SetTextureSubImage4444(GfxTextureHandle handle, i32 xoffset, i32 yoffset, i32 width, i32 height,
                                        const u16 *data)
{
    u32 id = handle.id;
    if (id == 0 || id >= NSPIRE_GFX_MAX_TEXTURES || data == NULL)
    {
        return;
    }
    NspireGfxTexture *tex = &this->textures[id];
    if (tex->pixels == NULL)
    {
        return;
    }
    for (i32 y = 0; y < height; y++)
    {
        const i32 dy = yoffset + y;
        if (dy < 0 || dy >= tex->height)
        {
            continue;
        }
        const u16 *srow = data + (size_t)y * (size_t)width;
        for (i32 x = 0; x < width; x++)
        {
            const i32 dx = xoffset + x;
            if (dx < 0 || dx >= tex->width)
            {
                continue;
            }
            /* Textures are column-major: index = u * height + v. */
            tex->pixels[((size_t)dx * (size_t)tex->height + (size_t)dy)] = srow[x];
        }
    }
    tex->hasAlpha = 1;
    tex->kind = 1;
    tex->alphaDirty = 1;
}

void NspireGfx::ReadPixels(i32 x, i32 y, i32 width, i32 height, const void *pixels)
{
    u8 *dst = (u8 *)pixels;
    for (i32 j = 0; j < height; j++)
    {
        for (i32 i = 0; i < width; i++)
        {
            i32 sx = x + i;
            i32 sy = y + j;
            u16 c = 0;
            if (sx >= 0 && sx < FB_W && sy >= 0 && sy < FB_H)
            {
                c = this->framebuffer[(size_t)sx * FB_H + (size_t)sy];
            }
            u8 *p = dst + ((size_t)j * (size_t)width + (size_t)i) * 4;
            p[0] = (u8)((((c >> 11) & 0x1F) * 255) / 31);
            p[1] = (u8)((((c >> 5) & 0x3F) * 255) / 63);
            p[2] = (u8)(((c & 0x1F) * 255) / 31);
            p[3] = 255;
        }
    }
}

/* -------------------------------------------------------------- rasterizer */

struct NspireRasterVertex
{
    i32 row; /* screenX in 16.16 -- scanline axis of the portrait panel */
    i32 col; /* screenY in 16.16 -- contiguous axis             */
    i32 u;   /* texel coordinate in 16.16                      */
    i32 v;
    i32 z;   /* window depth * 256                             */
    i32 r, g, b, a;
};


/* --------------------------------------------------------------------------
 * Integer-only helpers (modelled on rwillenbacher/nquake's nspire_math.h).
 *
 * The ARM926EJ-S has no FPU and no integer divider: every float op and every
 * division in this file would otherwise become a branch-and-link into libgcc,
 * which is what made the transform and the triangle setup so expensive. The
 * two routines below replace them with pure ALU work:
 *
 *   NspF2F16  - float to 16.16 fixed, using the exponent field directly
 *               (no __aeabi_fmul + __aeabi_f2iz pair per component).
 *   NspRecipMant - 1/den as a mantissa plus a scale, seeded from a 32-entry
 *               table and refined with three Newton steps (the same shape as
 *               nquake's udiv_fast_32_32, which uses a reciprocal table plus
 *               iterations of x = x*(2 - d*x)).
 *
 * With a reciprocal in hand each per-triangle gradient becomes one 64-bit
 * multiply and a shift instead of six libgcc division calls.
 * -------------------------------------------------------------------------- */

static inline i32 NspF2F16(f32 x)
{
    union
    {
        f32 f;
        u32 u;
    } c;
    c.f = x;
    const u32 sign = c.u & 0x80000000u;
    const i32 e = (i32)((c.u >> 23) & 0xFFu) - 127;
    const u32 m = (c.u & 0x7FFFFFu) | 0x800000u;
    const i32 sh = e - 7; /* value * 65536 == m * 2^(e-23+16) */
    if (sh >= 0)
    {
        if (sh > 8)
        {
            return (sign != 0) ? (i32)0x80000000 : (i32)0x7FFFFFFF;
        }
        const i32 r = (i32)(m << sh);
        return (sign != 0) ? -r : r;
    }
    const i32 rs = -sh;
    if (rs > 31)
    {
        return 0;
    }
    const i32 r = (i32)(m >> rs);
    return (sign != 0) ? -r : r;
}

/* A reciprocal that also carries its scale.
 *
 * With (mant, shift) from NspRecipMant, 1/den == mant * 2^-shift to within one
 * part in 2^31, and NspDivMul16 turns that into num/den*65536.
 *
 * The scaling has to be carried separately: a plain 2^31/den integer
 * reciprocal truncates to zero for the triangle area, which reaches ~2^38 for
 * a full-screen quad. Keeping the exponent alongside a 31-bit mantissa works
 * at any size and costs one extra shift.
 *
 * The seed is a 32-entry table, one entry per top-5-bit bucket of the
 * normalised denominator, so the iteration starts within 1% and three Newton
 * steps reach full precision. The usual (2 - d) seed would start at 0.02 here
 * and need five or six steps -- that is the difference between a fast setup
 * and a slow one, and it is why the first version of this was four times more
 * expensive than the libgcc division it replaced. */
static const u32 kRecipSeed[32] = {
    4228890876U, 4102655328U, 3983737782U, 3871519816U,
    3765450780U, 3665038759U, 3569842947U, 3479467177U,
    3393554407U, 3311782011U, 3233857729U, 3159516172U,
    3088515808U, 3020636340U, 2955676419U, 2893451652U,
    2833792855U, 2776544515U, 2721563435U, 2668717543U,
    2617884828U, 2568952401U, 2521815660U, 2476377540U,
    2432547849U, 2390242669U, 2349383820U, 2309898378U,
    2271718239U, 2234779731U, 2199023256U, 2164392968U,
};

static inline i64 NspRecipMant(i64 den, i32 *shiftOut)
{
    if (den <= 0)
    {
        *shiftOut = 46;
        return 0;
    }
    /* Bring den under 2^31, remembering the exponent. */
    i32 e = 0;
    while (den >= 0x7FFFFFFFLL)
    {
        den >>= 1;
        e++;
    }
    const u32 dn = (u32)den;
    /* Normalise the mantissa into [2^30, 2^31). */
    const i32 sh = __builtin_clz(dn) - 1;
    const u32 dq = dn << sh;
    const i32 idx = (i32)((dq - 0x40000000u) >> 25);
    i64 x = (i64)kRecipSeed[idx];
    /* Three Newton steps for 1/dq: x' = x * (2 - dq*x), all in Q31. */
    for (i32 i = 0; i < 3; i++)
    {
        x = (x * (0x100000000LL - ((i64)dq * x >> 31))) >> 31;
    }
    *shiftOut = 62 + e - sh;
    return x;
}

/* num / den * 65536, given den's reciprocal from NspRecipMant above.
 *
 * num is pre-shifted down until the 64-bit product fits, and the shift is
 * reduced by exactly as many bits so the quotient keeps its scale. The
 * discarded low bits are worth less than one unit of the low 16.16 bit --
 * checked over four hundred thousand random triangles in
 * host/test_fixmath.cpp: the worst difference against the old soft-float path
 * is 2 units, i.e. 0.00003 of a pixel. */
static inline i32 NspDivMul16(i64 num, i64 mant, i32 shift)
{
    i32 nsh = 0;
    while ((num > 0x3FFFFFFFLL) || (num < -0x3FFFFFFFLL))
    {
        num >>= 1;
        nsh++;
    }
    const i32 sh = shift - 16 - nsh;
    if (sh >= 62)
    {
        return 0;
    }
    if (sh <= 0)
    {
        return (i32)((num * mant) << (1 - sh));
    }
    return (i32)((num * mant) >> sh);
}

/* Attribute increment per pixel along one axis:
 *   dA/daxis = ((A1-A0)*(C2-C0) - (A2-A0)*(C1-C0)) / area   (for the col axis)
 * area is the signed 32.32 cross product, so the quotient is (16.16 per pixel).
 *
 * The earlier version ended in (f32)num * invDenScaled, i.e. three libgcc
 * soft-float calls (l2f, fmul, f2iz) per attribute -- eighteen per triangle --
 * on a chip with no FPU. */
static inline i32 NspAttrDelta(i32 a0, i32 a1, i32 a2, i32 r0, i32 r1, i32 r2, i32 c0, i32 c1, i32 c2,
                               bool alongRow, i64 recipMant, i32 recipShift)
{
    i64 num;
    if (alongRow)
    {
        num = (i64)(a1 - a0) * (i64)(c2 - c0) - (i64)(a2 - a0) * (i64)(c1 - c0);
    }
    else
    {
        num = (i64)(a2 - a0) * (i64)(r1 - r0) - (i64)(a1 - a0) * (i64)(r2 - r0);
    }
    return NspDivMul16(num, recipMant, recipShift);
}


/* --------------------------------------------------------------------------
 * Span rasterisers.
 *
 * The generic pixel loop inside Draw() is large enough that the compiler runs
 * out of registers: the disassembly reloaded six constants from the stack on
 * every single pixel (measured 599 ns/px on the CX for a plain cut-out copy,
 * versus 91 ns/px for the same load+store in a small standalone loop). Feeding
 * the two most common cases to tiny standalone functions keeps everything in
 * registers.
 * -------------------------------------------------------------------------- */
/* Alpha census: decides whether a texture can be treated as fully opaque
 * (copy path) or fully transparent (skip the whole quad). */
static void NspireClassifyAlpha(NspireGfxTexture *t)
{
    t->alphaDirty = 0;
    if (t->pixels == NULL || t->width <= 0 || t->height <= 0)
    {
        t->alphaClass = 0;
        return;
    }
    if (t->kind == 0)
    {
        t->alphaClass = 1;
        return;
    }
    if (t->kind != 1 && t->kind != 2)
    {
        t->alphaClass = 0;
        return;
    }
    const size_t n = (size_t)t->width * (size_t)t->height;
    i32 anyOpaque = 0;
    i32 anyClear = 0;
    for (size_t i = 0; i < n; i++)
    {
        const u16 s = t->pixels[i];
        const i32 a = (t->kind == 1) ? (i32)((s >> 12) & 0xF) : ((s & 0x8000) != 0 ? 1 : 0);
        if (a != 0)
        {
            anyOpaque = 1;
        }
        if (a != ((t->kind == 1) ? 15 : 1))
        {
            anyClear = 1;
        }
        if (anyOpaque != 0 && anyClear != 0)
        {
            t->alphaClass = 0;
            return;
        }
    }
    t->alphaClass = (anyOpaque != 0) ? 1 : 2;
}

/* Opaque ARGB4444 copy with per-triangle colour tables: the four full-screen
 * background quads spent 22-34 ms each in the general pixel loop; this is the
 * same maths with the two multiplications per channel folded into a table. */
static __attribute__((noinline)) void NspSpanMod4444(u16 *dst, u8 *dep, const u16 *tex, u32 texH, i32 texW,
                                                    u32 su, u32 sv, u32 du, u32 dv, i32 n, const i32 *mR,
                                                    const i32 *mG, const i32 *mB, int testZ, int writeZ, u8 z)
{
    if (testZ == 0)
    {
        for (i32 i = 0; i < n; i++)
        {
            const u32 tu = (su & 0x80000000u) ? 0u : NspMinU(su >> 16, (u32)texW - 1u);
            const u32 tv = (sv & 0x80000000u) ? 0u : NspMinU(sv >> 16, texH - 1u);
            const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
            const i32 r = mR[(texel >> 8) & 0xF];
            const i32 g = mG[(texel >> 4) & 0xF];
            const i32 b = mB[texel & 0xF];
            dst[i] = (u16)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
            su += du;
            sv += dv;
        }
    }
    else
    {
        for (i32 i = 0; i < n; i++)
        {
            const u32 tu = (su & 0x80000000u) ? 0u : NspMinU(su >> 16, (u32)texW - 1u);
            const u32 tv = (sv & 0x80000000u) ? 0u : NspMinU(sv >> 16, texH - 1u);
            const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
            if (z <= dep[i])
            {
                const i32 r = mR[(texel >> 8) & 0xF];
                const i32 g = mG[(texel >> 4) & 0xF];
                const i32 b = mB[texel & 0xF];
                dst[i] = (u16)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
                if (writeZ != 0)
                {
                    dep[i] = z;
                }
            }
            su += du;
            sv += dv;
        }
    }
}


/* ---------------------------------------------------- pre-tinted layers ---- */
/* Big background/anm layers redraw the same texture every frame with the same
 * constant tint.  Tinting once into a scratch buffer collapses the per-pixel
 * work to a masked copy, which is the cheapest stream we have.  The cache is
 * keyed on the texture, its upload generation and the exact tint tables. */
static u32 g_texUploadGen;
u32 g_NspireTintLayers;

static const u16 *s_tintPixels;
static u32 s_tintW, s_tintH;
static u32 s_tintGen;
static i32 s_tintVR, s_tintVG, s_tintVB;
static i32 s_tintFR, s_tintFG, s_tintFB;
static u16 *s_tintBuf;
static u32 s_tintBufN;

static const u16 *NspTintLayer(const u16 *pixels, u32 w, u32 h, i32 vR, i32 vG, i32 vB, i32 tfR, i32 tfG, i32 tfB)
{
    const u32 n = w * h;
    if (pixels == s_tintPixels && w == s_tintW && h == s_tintH && s_tintGen == g_texUploadGen &&
        s_tintVR == vR && s_tintVG == vG && s_tintVB == vB &&
        s_tintFR == tfR && s_tintFG == tfG && s_tintFB == tfB && s_tintBuf != NULL && s_tintBufN == n)
    {
        return s_tintBuf;
    }
    if (s_tintBuf == NULL || s_tintBufN != n)
    {
        free(s_tintBuf);
        s_tintBuf = (u16 *)malloc((size_t)n * sizeof(u16));
        s_tintBufN = (s_tintBuf != NULL) ? n : 0;
    }
    if (s_tintBuf == NULL)
    {
        return NULL;
    }
    u16 oR[32];
    u16 oG[64];
    u16 oB[32];
    for (i32 q = 0; q < 32; q++)
    {
        i32 rr = NspDiv255(NspDiv255((i32)k5to8[q] * vR) * tfR);
        i32 bb = NspDiv255(NspDiv255((i32)k5to8[q] * vB) * tfB);
        oR[q] = (u16)((u16)((rr >> 3) & 0x1F) << 11);
        oB[q] = (u16)((bb >> 3) & 0x1F);
    }
    for (i32 q = 0; q < 64; q++)
    {
        i32 gg = NspDiv255(NspDiv255((i32)k6to8[q] * vG) * tfG);
        oG[q] = (u16)((u16)((gg >> 2) & 0x3F) << 5);
    }
    for (u32 i = 0; i < n; i++)
    {
        const u16 texel = pixels[i];
        s_tintBuf[i] = (u16)((texel & 0x8000u) | oR[(texel >> 11) & 0x1F] |
                             oG[(texel >> 5) & 0x3F] | oB[texel & 0x1F]);
    }
    s_tintPixels = pixels;
    s_tintW = w;
    s_tintH = h;
    s_tintGen = g_texUploadGen;
    s_tintVR = vR; s_tintVG = vG; s_tintVB = vB;
    s_tintFR = tfR; s_tintFG = tfG; s_tintFB = tfB;
    return s_tintBuf;
}

static __attribute__((noinline)) void NspSpanCopy(u16 *dst, u8 *dep, const u16 *tex, u32 texH, i32 texW, u32 su,
                                                 u32 sv, u32 du, u32 dv, i32 n, u16 kclr, int testZ, int writeZ,
                                                 u8 z, int maskSkip)
{
    if (testZ == 0)
    {
        /* Fast path: uv are linear in i, so if both endpoints sit inside the
         * texture the whole span does and every per-pixel clamp is dead weight.
         * That is the common case for the full-screen layers. */
#if !defined(NSP_NO_FASTSPAN_COPY)
        {
            const i64 suEnd = (i64)(i32)su + (i64)(i32)du * (i64)(n - 1);
            const i64 svEnd = (i64)(i32)sv + (i64)(i32)dv * (i64)(n - 1);

            if ((i32)su >= 0 && (i32)sv >= 0 && suEnd >= 0 && suEnd < ((i64)texW << 16) && svEnd >= 0 &&
                svEnd < ((i64)texH << 16))
            {
                const size_t H = (size_t)texH;
                u32 u = (u32)su;
                u32 v = (u32)sv;

                for (i32 i = 0; i < n; i++)
                {
                    const u16 texel = tex[((size_t)(u >> 16) * H) + (size_t)(v >> 16)];

                    u += du;
                    v += dv;
                    if (maskSkip != 0 && (texel & 0x8000u) == 0)
                    {
                        continue;
                    }
                    dst[i] = texel & kclr;
                }
                return;
            }
        }
#endif
        for (i32 i = 0; i < n; i++)
        {
            const u32 tu = (su & 0x80000000u) ? 0u : NspMinU(su >> 16, (u32)texW - 1u);
            const u32 tv = (sv & 0x80000000u) ? 0u : NspMinU(sv >> 16, texH - 1u);
            const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
            if (maskSkip != 0 && (texel & 0x8000u) == 0)
            {
                su += du;
                sv += dv;
                continue;
            }
            dst[i] = texel & kclr;
            su += du;
            sv += dv;
        }
        return;
    }

    if (writeZ == 0)
    {
        for (i32 i = 0; i < n; i++)
        {
            const u32 tu = (su & 0x80000000u) ? 0u : NspMinU(su >> 16, (u32)texW - 1u);
            const u32 tv = (sv & 0x80000000u) ? 0u : NspMinU(sv >> 16, texH - 1u);
            if (dep[i] >= z)
            {
                const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
                if (maskSkip == 0 || (texel & 0x8000u) != 0)
                {
                    dst[i] = texel & kclr;
                }
            }
            su += du;
            sv += dv;
        }
        return;
    }

    for (i32 i = 0; i < n; i++)
    {
        u32 tu = su >> 16;
        u32 tv = sv >> 16;
        if (tu >= (u32)texW) { tu = (u32)texW - 1u; }
        if (tv >= texH) { tv = texH - 1u; }
        if (dep[i] >= z)
        {
            const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
            if (maskSkip == 0 || (texel & 0x8000u) != 0)
            {
                dst[i] = texel & kclr;
            }
            dep[i] = z;
        }
        su += du;
        sv += dv;
    }
}

/* ARGB4444 / ARGB1555 texel with plain MODULATE colour ops and a white vertex
 * colour: only the texel alpha matters, so this is a straight lerp. */
static __attribute__((noinline)) void NspSpanBlend(u16 *dst, const u16 *tex, u32 texH, i32 texW, int texKind,
                                                   u32 su, u32 sv, u32 du, u32 dv, i32 n)
{
    for (i32 i = 0; i < n; i++)
    {
        u32 tu = su >> 16;
        u32 tv = sv >> 16;
        if (tu >= (u32)texW) { tu = (u32)texW - 1u; }
        if (tv >= texH) { tv = texH - 1u; }

        const u16 texel = tex[(size_t)tu * (size_t)texH + (size_t)tv];
        i32 r, g, b, alpha;

        if (texKind == 1)
        {
            alpha = (i32)((texel >> 12) & 0xF) * 17;
            r = (i32)((texel >> 8) & 0xF) * 17;
            g = (i32)((texel >> 4) & 0xF) * 17;
            b = (i32)(texel & 0xF) * 17;
        }
        else
        {
            alpha = (texel & 0x8000) != 0 ? 255 : 0;
            r = (i32)k5to8[(texel >> 10) & 0x1F];
            g = (i32)k5to8[(texel >> 5) & 0x1F];
            b = (i32)k5to8[texel & 0x1F];
        }

        u16 out;

        if (alpha >= 255)
        {
            out = rgb_to_565(r, g, b);
        }
        else if (alpha <= 0)
        {
            su += du;
            sv += dv;
            continue;
        }
        else
        {
            const u16 d = dst[i];
            const i32 dr = (i32)k5to8[(d >> 11) & 0x1F];
            const i32 dg = (i32)k6to8[(d >> 5) & 0x3F];
            const i32 db = (i32)k5to8[d & 0x1F];
            const i32 ia = 255 - alpha;
            out = rgb_to_565(NspDiv255(r * alpha + dr * ia), NspDiv255(g * alpha + dg * ia),
                             NspDiv255(b * alpha + db * ia));
        }

        dst[i] = out;
        su += du;
        sv += dv;
    }
}

/* ---------------------------------------------------------------------------
 * Draw-call signatures.
 *
 * Every Draw() is reduced to a 64-bit hash of everything that can influence
 * its pixels: primitive type, vertex count, bound texture, colour/depth state,
 * the four matrices and the vertex attributes themselves.  Comparing the call
 * list of consecutive frames gives the "common prefix" - the leading run of
 * calls (in practice the still background layers) that is identical frame
 * after frame.  That prefix is what a static-backdrop cache can replace with a
 * single linear copy of a pre-composited image. */

u64 g_NspireCurSig[NSP_SIG_MAX];
u32 g_NspireCurSigN;
u64 g_NspirePrevSig[NSP_SIG_MAX];
u32 g_NspirePrevSigN;
u32 g_NspirePrefixLen;
u32 g_NspireSkipPresent;
u32 g_NspireCallsLast;

/* Rotation-insensitive twin of the per-call signature: it blanks the texture
 * matrix, so a sprite that merely spins still counts as unchanged.  That is
 * what lets the HUD strip and the spinning "Touhou" logo be rasterised once
 * and then reused as a plain image (the "bake it into a fixed texture" trick
 * the PSP/PS1 HUDs used). */
u64 g_NspireCurSigR[NSP_SIG_MAX];
u64 g_NspirePrevSigR[NSP_SIG_MAX];
static u32 g_NspireCurBox[NSP_SIG_MAX][4];
static u32 g_NspireCurRealBox[NSP_SIG_MAX][4];
static u8 g_NspireCurOpaque[NSP_SIG_MAX];

#define NSP_SUF_MAX 8

static u16 *s_suf565;
static u32 s_sufW;
static u32 s_sufH;
static u32 s_sufAlloc;
static i32 s_sufX;
static i32 s_sufY;
static u8 s_sufValid;
static u8 s_sufSkipping;
static u32 s_sufFirst;
static u32 s_sufCount;
static u32 s_sufTotal;
static u64 s_sufSigR[NSP_SUF_MAX];

u32 g_NspireSufHits;
u32 g_NspireSufPxSaved;

static inline bool NspSufEnabled()
{
    /* Off for the same reason as the prefix cache: it blits back a baked block
     * from the previous frame whenever a trailing run of draw calls looks
     * identical, and the game's trailing calls include animated UI. */
    return false;
}

static inline u64 NspSigWords(u64 h, const void *p, u32 words)
{
    const u32 *w = (const u32 *)p;
    for (u32 i = 0; i < words; i++)
    {
        h ^= (u64)w[i];
        h *= 1099511628211ULL;
    }
    return h;
}


/* How often the static-backdrop cache paid off in the frame that just ended,
 * and how many pixels it avoided rasterising.  Reported in the frame
 * heartbeat so a device log shows whether the cache is actually firing. */
u32 g_NspireBgHits;
u32 g_NspireSpanPx;
u32 g_NspireBgPxSaved;

static inline bool NspBgCacheEnabled()
{
    /* Off. The prefix cache replays a snapshot of the first draw calls from an
     * earlier frame; when the game changes what those calls paint without
     * changing their signature, the stale pixels come back as flickering or
     * lingering UI. It saved ~2 ms/frame in menus, which is not worth that. */
    return false;
}


void NspireGfx::Draw(PrimitiveType type, i32 start, i32 count)
{
    const u32 tDraw0 = nsp_millis();
    if (getenv("NSP_DUMP_TEX") != NULL && this->drawCalls < 8)
    {
        const NspireGfxTexture *dt = &this->textures[this->boundTexture.id];
        if (dt->pixels != NULL && dt->width > 0 && dt->height > 0)
        {
            char path[256];
            std::snprintf(path, sizeof(path), "/tmp/ntsim/tex_%u_%dx%d.ppm", this->drawCalls, (int)dt->width,
                          (int)dt->height);
            FILE *f = std::fopen(path, "wb");
            if (f != NULL)
            {
                std::fprintf(f, "P6\n%d %d\n255\n", (int)dt->width, (int)dt->height);
                for (i32 y = 0; y < dt->height; y++)
                {
                    for (i32 x = 0; x < dt->width; x++)
                    {
                        u16 t = dt->pixels[(size_t)x * (size_t)dt->height + (size_t)y];
                        u8 rgb[3];
                        if (dt->hasAlpha)
                        {
                            rgb[0] = (u8)(((t >> 8) & 0xF) * 17);
                            rgb[1] = (u8)(((t >> 4) & 0xF) * 17);
                            rgb[2] = (u8)((t & 0xF) * 17);
                        }
                        else
                        {
                            rgb[0] = (u8)(((t >> 11) & 0x1F) * 255 / 31);
                            rgb[1] = (u8)(((t >> 5) & 0x3F) * 255 / 63);
                            rgb[2] = (u8)((t & 0x1F) * 255 / 31);
                        }
                        std::fwrite(rgb, 1, 3, f);
                    }
                }
                std::fclose(f);
            }
        }
    }

    if (this->posPtr == NULL || count <= 0)
    {
        return;
    }
    const u32 callIdx = (u32)this->drawCalls;

    /* Signature of this draw call, recorded before any state is consumed so a
     * later frame can tell whether the call is byte-for-byte the same work. */
    const bool isBgCall = (this->drawCalls == 0);
    {
        u64 h = 1469598103934665603ULL;
        u64 hR = 1469598103934665603ULL;
        static const u32 s_zeroMat[16] = {0};
        u32 st[11];
        st[0] = (u32)type;
        st[1] = (u32)count;
        st[2] = (u32)this->boundTexture.id;
        st[3] = (u32)this->blendEnabled | ((u32)this->blendMode << 8) |
                ((u32)this->depthTestEnabled << 16) | ((u32)this->depthMask << 24);
        st[4] = (u32)this->colorOpRgb | ((u32)this->colorOpAlpha << 8);
        st[5] = (u32)this->textureFactor;
        st[6] = (u32)this->depthNear;
        st[7] = (u32)this->depthFar;
        st[8] = (u32)this->hasDiffuse | ((u32)this->hasUv << 8);
        st[9] = (u32)this->posStride ^ ((u32)this->uvStride << 16) ^ ((u32)this->diffuseStride << 24);
        st[10] = this->clearColor ^ ((u32)this->depthFunc << 8) ^ ((u32)this->clearDepth << 24);
        h = NspSigWords(h, st, 11);
        hR = NspSigWords(hR, st, 11);
        h = NspSigWords(h, this->textureMatrix.m, 16);
        hR = NspSigWords(hR, s_zeroMat, 16);
        h = NspSigWords(h, this->viewport, 4);
        hR = NspSigWords(hR, this->viewport, 4);
        h = NspSigWords(h, this->model.m, 16);
        hR = NspSigWords(hR, this->model.m, 16);
        h = NspSigWords(h, this->view.m, 16);
        hR = NspSigWords(hR, this->view.m, 16);
        h = NspSigWords(h, this->projection.m, 16);
        hR = NspSigWords(hR, this->projection.m, 16);
        const u8 *p = (const u8 *)this->posPtr + (std::size_t)start * this->posStride;
        for (i32 i = 0; i < count; i++, p += this->posStride)
        {
            h = NspSigWords(h, p, 3);
            hR = NspSigWords(hR, p, 3);
        }
        if (this->hasUv && this->uvPtr != NULL)
        {
            const u8 *u = (const u8 *)this->uvPtr + (std::size_t)start * this->uvStride;
            for (i32 i = 0; i < count; i++, u += this->uvStride)
            {
                h = NspSigWords(h, u, 2);
                hR = NspSigWords(hR, u, 2);
            }
        }
        if (this->hasDiffuse && this->diffusePtr != NULL)
        {
            const u8 *c = (const u8 *)this->diffusePtr + (std::size_t)start * this->diffuseStride;
            for (i32 i = 0; i < count; i++, c += this->diffuseStride)
            {
                h = NspSigWords(h, c, 1);
                hR = NspSigWords(hR, c, 1);
            }
        }
        if (g_NspireCurSigN < NSP_SIG_MAX)
        {
            g_NspireCurSig[g_NspireCurSigN] = h;
            g_NspireCurSigR[g_NspireCurSigN] = hR;
            g_NspireCurRealBox[g_NspireCurSigN][0] = 0xFFFFFFFFu;
            g_NspireCurRealBox[g_NspireCurSigN][1] = 0u;
            g_NspireCurRealBox[g_NspireCurSigN][2] = 0xFFFFFFFFu;
            g_NspireCurRealBox[g_NspireCurSigN][3] = 0u;
            g_NspireCurBox[g_NspireCurSigN][0] = 0xFFFFFFFFu;
            g_NspireCurBox[g_NspireCurSigN][1] = 0xFFFFFFFFu;
            g_NspireCurBox[g_NspireCurSigN][2] = 0xFFFFFFFFu;
            g_NspireCurBox[g_NspireCurSigN][3] = 0xFFFFFFFFu;
            g_NspireCurOpaque[g_NspireCurSigN] = (this->blendEnabled == 0) ? 1 : 0;
            g_NspireCurSigN++;
        }

        /* Static suffix cache: the HUD strip and the spinning "Touhou" logo are
         * redrawn identically every frame, but they sit on top of a moving
         * world, so the prefix cache can never reach them.  Once the trailing
         * run of calls is stable its pixels are baked into a small image and
         * copied back instead of being rasterised again; ignoring the texture
         * matrix in the hash keeps a purely spinning sprite stable, which is
         * exactly the "turn it into a fixed texture" the HUD wants. */
        if (NspSufEnabled() && s_sufValid && callIdx >= s_sufFirst && callIdx < s_sufTotal)
        {
            const u32 o = callIdx - s_sufFirst;
            if (s_sufSkipping)
            {
                if (o < s_sufCount && o < NSP_SUF_MAX && hR == s_sufSigR[o])
                {
                    this->drawCalls++;
                    return;
                }
                s_sufValid = 0;
                s_sufSkipping = 0;
            }
            else if (o == 0 && s_sufCount > 0 && hR == s_sufSigR[0] && s_suf565 != NULL)
            {
                for (i32 rr = 0; rr < (i32)s_sufH; rr++)
                {
                    std::memcpy(this->framebuffer + (size_t)(s_sufX + rr) * FB_H + (size_t)s_sufY,
                                s_suf565 + (size_t)rr * (size_t)s_sufW, (size_t)s_sufW * sizeof(u16));
                }
                s_sufSkipping = 1;
                g_NspireSufHits++;
                g_NspireSufPxSaved += s_sufW * s_sufH;
                this->drawCalls++;
                return;
            }
        }

        /* Skip every leading call whose signature still matches.  The cached
         * composite is only copied back once the first call has proved that it
         * is still the same one: a frame whose first call changed (any scene
         * animation or transition) is drawn from scratch, and restoring first
         * would have burned a whole 153 KB copy for nothing. */
        if (NspBgCacheEnabled() && s_compValid && callIdx < s_compP)
        {
            if (h == s_compSig[callIdx])
            {
                if (callIdx == 0 && s_comp565 != NULL)
                {
                    std::memcpy(this->framebuffer, s_comp565, (size_t)FB_W * FB_H * sizeof(u16));
                    if (s_compHasDepth && this->depthBuffer != NULL && s_compDep != NULL)
                    {
                        std::memcpy(this->depthBuffer, s_compDep, (size_t)FB_W * FB_H);
                    }
                }
                if (g_NspireCallN < NSP_CALL_MAX)
                {
                    g_NspireCallMs[g_NspireCallN] = 0;
                    g_NspireCallPrims[g_NspireCallN] = 0;
                    g_NspireCallPx[g_NspireCallN] = 0;
                    g_NspireCallCount[g_NspireCallN] = count;
                    g_NspireCallLean[g_NspireCallN] = 0;
                    g_NspireCallGen[g_NspireCallN] = 0;
                    g_NspireCallWhy[g_NspireCallN] = 0;
                    g_NspireCallFastPx[g_NspireCallN] = 0;
                    g_NspireCallSt[g_NspireCallN][0] = 0xFFFFFFFFu;
                    for (i32 z = 1; z < 8; z++)
                    {
                        g_NspireCallSt[g_NspireCallN][z] = 0;
                    }
                    g_NspireCallN++;
                }
                g_NspireBgHits++;
                this->drawCalls++;
                return;
            }
            /* First mismatch: the restored image is still what the matched
             * calls produced, so simply stop skipping and draw from here. */
            s_compValid = 0;
        }
    }

    /* ZunMatrix::operator* computes "b * this" in textbook terms, so reading
     * left-to-right gives the order the transform is applied to the vertex.
     * A vertex must go model -> view -> projection, therefore the operands are
     * written projection-first. */
    const ZunMatrix mvp = this->projection * this->view * this->model;

    /* Fixed-point copy of the MVP (16.16) and of the depth range, so the vertex
     * transform is integer maths: the float version calls the soft-float helpers
     * ~20 times per vertex and, with ~1000 triangles per frame, that alone cost
     * more than every pixel operation in the frame put together. */
    i32 fx[4][3];
    for (i32 r = 0; r < 4; r++)
    {
        for (i32 c = 0; c < 3; c++)
        {
            fx[r][c] = (i32)(mvp.m[r][c] * 65536.0f);
        }
    }
    /* The texture matrix is identity for nearly every draw call; evaluating
     * that once per Draw keeps four float compares out of the vertex loop. */
    const bool texMatrixActive = (this->textureMatrix.m[0][0] != 1.0f || this->textureMatrix.m[1][1] != 1.0f ||
                                  this->textureMatrix.m[3][0] != 0.0f || this->textureMatrix.m[3][1] != 0.0f);
    const i32 depthScale16 = (i32)((this->depthFar - this->depthNear) * 65536.0f);
    const i32 depthNear16 = (i32)(this->depthNear * 65536.0f);

    NspireGfxTexture *tex = NULL;
    i32 texW = 1;
    i32 texH = 1;
    if (this->boundTexture.id != 0 && this->boundTexture.id < NSPIRE_GFX_MAX_TEXTURES)
    {
        NspireGfxTexture *cand = &this->textures[this->boundTexture.id];
        if (cand->pixels != NULL)
        {
            tex = cand;
            texW = cand->width;
            texH = cand->height;
        }
    }
    const u8 texHasAlpha = (tex != NULL) ? tex->hasAlpha : 0;
    const u8 texKind = (tex != NULL) ? tex->kind : 0;
    if (tex != NULL && tex->alphaDirty != 0)
    {
        NspireClassifyAlpha(tex);
    }

    /* --- derived state, hoisted out of the pixel loops --- */
    const u8 blend = this->blendEnabled;
    /* This port renders pure 2D where the painter's order already gives the
     * correct result; the depth buffer only costs a read-modify-write per
     * pixel. Set NSP_NO_DEPTH=0 to restore the reference behaviour. */
    /* Depth testing stays on: the reference 16-bit path had it and turning it
     * off swaps a few overlapping sprites (measured 0.2% of pixels). Set
     * NSP_NO_DEPTH=1 to disable it for an A/B run. */
    const u8 doDepthTest = s_nspDepthOn ? this->depthTestEnabled : 0;
    const u8 writeDepth = s_nspDepthOn ? ((this->depthMask != 0) && (this->depthTestEnabled != 0)) : 0;
    if (writeDepth != 0)
    {
        s_frameHasDepth = 1;
    }
    const u8 additive = (this->blendMode == BLEND_ONE) ? 1 : 0;
    const i32 tfR = (i32)((this->textureFactor >> 16) & 0xFF);
    const i32 tfG = (i32)((this->textureFactor >> 8) & 0xFF);
    const i32 tfB = (i32)(this->textureFactor & 0xFF);
    const i32 tfA = (i32)((this->textureFactor >> 24) & 0xFF);
    const ColorOp opRgb = this->colorOpRgb;
    const ColorOp opAlpha = this->colorOpAlpha;

    f32 invWconst = 1.0f;
    const bool wConstant = (mvp.m[0][3] == 0.0f && mvp.m[1][3] == 0.0f && mvp.m[2][3] == 0.0f);
    if (wConstant && mvp.m[3][3] != 0.0f)
    {
        invWconst = 1.0f / mvp.m[3][3];
    }

    i32 primCount = (type == PRIM_TRIANGLE_STRIP) ? (count - 2) : (count / 3);
    /* Screen bounding box of everything this call touches, so the device log can
     * say "a 320x240 layer" instead of only a pixel count. */
    i32 bbMinR = 0x7FFFFFFF;
    i32 bbMaxR = -0x7FFFFFFF;
    i32 bbMinC = 0x7FFFFFFF;
    i32 bbMaxC = -0x7FFFFFFF;
    if (primCount <= 0)
    {
        return;
    }
    const i32 pxAtEntry = this->pixelsRasterized;
    const i32 fastAtEntry = (i32)this->pixelsFast;
    const u32 leanAtEntry = g_leanTris;
    const u32 genAtEntry = g_genTris;
    const u32 whyAtEntry = g_whyBits;
    const u32 stTex = (u32)this->boundTexture.id;
    const u32 stOp = (u32)opRgb | ((u32)opAlpha << 4);
    const u32 stTf = this->textureFactor;
    const u32 stBl = (u32)this->blendMode | ((u32)this->blendEnabled << 8) | ((u32)this->depthMask << 16);
    u32 stV0u = 0, stV0v = 0, stV0r = 0, stV0c = 0;

    if (g_NspireDrawDebug && this->drawCalls < 16)
    {
        const NspireGfxTexture *bt = &this->textures[this->boundTexture.id];
        fprintf(stderr, "[bind] draw %u tex=%u %dx%d alpha=%d uv=%d dif=%d blend=%d/%d depth=%d op=%d/%d tf=%08X clear=%08X\n",
                this->drawCalls, (unsigned)(u32)this->boundTexture, (int)bt->width, (int)bt->height,
                (int)bt->hasAlpha, (int)this->hasUv, (int)this->hasDiffuse, (int)this->blendEnabled,
                (int)this->blendMode, (int)this->depthTestEnabled, (int)this->colorOpRgb, (int)this->colorOpAlpha,
                (unsigned)this->textureFactor, (unsigned)this->clearColor);
    }
    this->drawCalls++;
    const u32 dbgPx0 = this->pixelsRasterized;
    const u32 dbgFast0 = this->pixelsFast;

    for (i32 p = 0; p < primCount; p++)
    {
        i32 idx[3];
        if (type == PRIM_TRIANGLE_STRIP)
        {
            if ((p & 1) != 0)
            {
                idx[0] = start + p + 1;
                idx[1] = start + p;
                idx[2] = start + p + 2;
            }
            else
            {
                idx[0] = start + p;
                idx[1] = start + p + 1;
                idx[2] = start + p + 2;
            }
        }
        else
        {
            idx[0] = start + p * 3 + 0;
            idx[1] = start + p * 3 + 1;
            idx[2] = start + p * 3 + 2;
        }

        /* A texture whose every texel is fully transparent can only ever write
         * nothing under alpha blending, so the whole quad is free to drop. */
        if (tex != NULL && blend != 0 && additive == 0 && tex->alphaClass == 2)
        {
            continue;
        }

        NspireRasterVertex v[3];

        for (i32 k = 0; k < 3; k++)
        {
            i32 index = idx[k];
            const ZunVec4 *pos = (const ZunVec4 *)((const u8 *)this->posPtr + (size_t)index * this->posStride);
            const i32 vqx = NspF2F16(pos->x);
            const i32 vqy = NspF2F16(pos->y);
            const i32 vqz = NspF2F16(pos->z);
            const long long wq = 65536; /* vertex w is always 1.0 here */

            i32 cx16;
            i32 cy16;
            i32 cz16;
            i32 sx16;
            i32 sy16;
            if (wConstant)
            {
                cx16 = (i32)(((long long)vqx * fx[0][0] + (long long)vqy * fx[1][0] +
                              (long long)vqz * fx[2][0] + wq * fx[3][0]) >> 16);
                cy16 = (i32)(((long long)vqx * fx[0][1] + (long long)vqy * fx[1][1] +
                              (long long)vqz * fx[2][1] + wq * fx[3][1]) >> 16);
                cz16 = (i32)(((long long)vqx * fx[0][2] + (long long)vqy * fx[1][2] +
                              (long long)vqz * fx[2][2] + wq * fx[3][2]) >> 16);
            }
            else
            {
                /* Perspective case: keep the float path, it is rare in practice. */
                const f32 px = pos->x;
                const f32 py = pos->y;
                const f32 pz = pos->z;
                const f32 pxw = px * mvp.m[0][3] + py * mvp.m[1][3] + pz * mvp.m[2][3] + 1.0f * mvp.m[3][3];
                const f32 iw = (pxw != 0.0f) ? (1.0f / pxw) : 1.0f;
                const f32 fcx = px * mvp.m[0][0] + py * mvp.m[1][0] + pz * mvp.m[2][0] + mvp.m[3][0];
                const f32 fcy = px * mvp.m[0][1] + py * mvp.m[1][1] + pz * mvp.m[2][1] + mvp.m[3][1];
                const f32 fcz = px * mvp.m[0][2] + py * mvp.m[1][2] + pz * mvp.m[2][2] + mvp.m[3][2];
                cx16 = (i32)(fcx * iw * 65536.0f);
                cy16 = (i32)(fcy * iw * 65536.0f);
                cz16 = (i32)(fcz * iw * 65536.0f);
            }

            sx16 = ((cx16 + 65536) >> 1) * this->viewport[2] + (this->viewport[0] << 16);
            sy16 = (65536 - ((cy16 + 65536) >> 1)) * this->viewport[3] + (this->viewport[1] << 16);

            if (g_NspireDrawDebug && this->drawCalls <= 6)
            {
                fprintf(stderr, "[vert draw %u p %d k %d] scr(%.1f,%.1f) ndc(%.3f,%.3f,%.3f) vp(%d,%d,%d,%d)\n",
                        this->drawCalls, (int)p, (int)k, (f32)sx16 / 65536.0f, (f32)sy16 / 65536.0f,
                        (f32)cx16 / 65536.0f, (f32)cy16 / 65536.0f, (f32)cz16 / 65536.0f,
                        (int)this->viewport[0], (int)this->viewport[1], (int)this->viewport[2],
                        (int)this->viewport[3]);
            }
            v[k].row = sx16;
            v[k].col = sy16;

            {
                const i32 vr = sx16 >> 16;
                const i32 vc = sy16 >> 16;
                if (vr < bbMinR) { bbMinR = vr; }
                if (vr > bbMaxR) { bbMaxR = vr; }
                if (vc < bbMinC) { bbMinC = vc; }
                if (vc > bbMaxC) { bbMaxC = vc; }
            }

            /* window depth, same convention as the reference software backend */
            i32 winZ16 = (cz16 + 65536) >> 1;
            if (winZ16 < 0)
            {
                winZ16 = 0;
            }
            if (winZ16 > 65536)
            {
                winZ16 = 65536;
            }
            i32 depth16 = (i32)(((long long)winZ16 * depthScale16) >> 16) + depthNear16;
            if (depth16 < 0)
            {
                depth16 = 0;
            }
            v[k].z = (i32)(((long long)depth16 * 65535 * 256) >> 16);

            if (this->hasUv != 0 && this->uvPtr != NULL)
            {
                const ZunVec2 *uv = (const ZunVec2 *)((const u8 *)this->uvPtr + (size_t)index * this->uvStride);
                f32 u = uv->x;
                f32 vv = uv->y;
                if (texMatrixActive)
                {
                    f32 tu = u * this->textureMatrix.m[0][0] + vv * this->textureMatrix.m[1][0] +
                             this->textureMatrix.m[3][0];
                    f32 tv = u * this->textureMatrix.m[0][1] + vv * this->textureMatrix.m[1][1] +
                             this->textureMatrix.m[3][1];
                    u = tu;
                    vv = tv;
                }
                /* u is already scaled by 65536 by NspF2F16, so a plain
                 * integer multiply by the texture size finishes the job and
                 * avoids two soft-float multiplies per component. */
                v[k].u = (i32)((long long)NspF2F16(u) * (long long)texW);
                v[k].v = (i32)((long long)NspF2F16(vv) * (long long)texH);
            }
            else
            {
                v[k].u = 0;
                v[k].v = 0;
            }

            if (this->hasDiffuse != 0 && this->diffusePtr != NULL)
            {
                const u8 *d = (const u8 *)this->diffusePtr + (size_t)index * this->diffuseStride;
                v[k].r = d[0];
                v[k].g = d[1];
                v[k].b = d[2];
                v[k].a = d[3];
            }
            else
            {
                v[k].r = 255;
                v[k].g = 255;
                v[k].b = 255;
                v[k].a = 255;
            }

            if ((s_nspFogFar > s_nspFogNear) && (s_nspFogNear > 0.0f) && (v[k].a != 0))
            {
                const f32 winFrac = (f32)winZ16 * (1.0f / 65536.0f);
                const f32 viewZ = winFrac * NspFogZFar();
                f32 fogF = (s_nspFogFar - viewZ) / (s_nspFogFar - s_nspFogNear);
                if (fogF < 0.0f) { fogF = 0.0f; }
                if (fogF > 1.0f) { fogF = 1.0f; }
                v[k].a = (u8)(((i32)v[k].a * (i32)(fogF * 255.0f)) / 255);
            }
        }

        /* signed area doubled, in 16.16*16.16 */
        long long area = (long long)(v[1].row - v[0].row) * (long long)(v[2].col - v[0].col) -
                         (long long)(v[2].row - v[0].row) * (long long)(v[1].col - v[0].col);
        if (area == 0)
        {
            continue;
        }
        if (area < 0)
        {
            NspireRasterVertex tmp = v[1];
            v[1] = v[2];
            v[2] = tmp;
            area = -area;
        }

        /* Identity hoists: with a pure-white vertex colour and texture factor
         * the six /255 modulations below are no-ops, and with vertex alpha 255
         * the alpha product is a no-op too.  Skipping them is bit-exact and
         * removes most of the per-pixel integer divides. */
        const i32 vR = (i32)v[0].r;
        const i32 vG = (i32)v[0].g;
        const i32 vB = (i32)v[0].b;
        const i32 vA = (i32)v[0].a;
        if (p == 0)
        {
            stV0u = (u32)v[0].u;
            stV0v = (u32)v[0].v;
            stV0r = (u32)v[0].row;
            stV0c = (u32)v[0].col;
        }

            /* Vertex alpha zero: every texel's alpha becomes 0 (the vertex alpha
             * multiplies the texture alpha and, for opaque textures, is the alpha
             * itself), so an alpha blend leaves the framebuffer untouched. One of
             * the full-screen overlays is exactly this and used to burn 21 ms per
             * frame in the general pixel loop writing nothing. */
            if (blend != 0 && additive == 0 && vA == 0)
            {
                continue;
            }
        const bool noModRgb = (opRgb == COLOR_OP_MODULATE) && vR == 255 && vG == 255 && vB == 255 && tfR == 255 &&
                              tfG == 255 && tfB == 255;
        const bool noModAlpha = (opAlpha == COLOR_OP_MODULATE) && tfA == 255;

        this->trianglesRasterized++;

        /* ---- fast path test -------------------------------------------------
         * Two shapes of draw call dominate a 2D game like this one:
         *   - an opaque sprite with the default white vertex colour and no
         *     colour modulation, which is just "copy the texel";
         *   - the same thing with cut-out (binary) alpha, which is "copy the
         *     texel, or skip the pixel".
         * Both are handled by a stripped-down loop further down; everything
         * else (additive glows, tinted sprites, real blending) keeps using the
         * general path. The general path costs ~10x more per pixel because of
         * the per-channel 0..255 scaling and the depth/blend stages. */
        const bool flatWhite = (v[0].r == 255) && (v[0].g == 255) && (v[0].b == 255);
        const bool pureModulate = (opRgb == COLOR_OP_MODULATE) && (tfR == 255) && (tfG == 255) && (tfB == 255);
        /* GL_COMBINE_RGB/ALPHA = GL_REPLACE hands the texel through untouched, so a
         * REPLACE quad is just as cheap as an unmodulated MODULATE one. Every
         * full-screen background in this game uses REPLACE. */
        const bool texelPassThrough = pureModulate || (opRgb == COLOR_OP_REPLACE);
        /* A fully opaque vertex colour needs no blend stage even when blending is
         * switched on, and the alpha mod of the texture factor is irrelevant for
         * an opaque or cut-out texture. */
        const bool blendNeeded = (blend != 0) && (v[0].a != 255);
        const bool copyKind = (tex != NULL) && ((texKind == 0) || (texKind == 3));
        const bool alphaOk = (v[0].a == 255) || (blend == 0);
        const bool depthFree = (doDepthTest == 0) && (writeDepth == 0);
        /* The lean span paths ignore the texture factor's alpha, so only use them
         * when that factor cannot change the alpha at all. */
        const bool alphaFactorWhite =
            ((opAlpha == COLOR_OP_MODULATE) && (tfA == 255)) || (opAlpha == COLOR_OP_REPLACE);
        static const bool s_noFast = getenv("NSP_NO_FAST") != NULL;
        static const bool s_noTint = getenv("NSP_NO_TINT") != NULL;
        static const bool s_noCopyTint = getenv("NSP_NO_COPYTINT") != NULL;
        static const bool s_noFlat = getenv("NSP_NO_FLAT") != NULL;
#if !defined(_TINSPIRE)
        static int s_flatDbg = 0;
#endif
        /* The stage background mesh is a closed, screen-covering set of bands
         * drawn before anything else, so its per-pixel depth walk buys nothing
         * visible but costs a read and a write of the depth buffer per pixel.
         * Dropped by default; NSP_BG_DEPTH=1 restores it for A/B runs. */
        static const bool s_bgNoDepth = getenv("NSP_BG_DEPTH") == NULL;

        /* A constant-depth triangle (every sprite quad in this game) can keep the
         * depth test but hoist the comparison out of the pixel loop. */
        const bool constDepth = (v[0].z >> 16) == (v[1].z >> 16) && (v[1].z >> 16) == (v[2].z >> 16);
        /* Window depth of a constant-depth triangle, in 0..255 (same quantisation
         * the general pixel loop uses). */
        i32 spanZraw = v[0].z >> 16;
        if (spanZraw < 0) { spanZraw = 0; }
        else if (spanZraw > 255) { spanZraw = 255; }
        const u8 spanZ = (u8)spanZraw;
        const bool depthSimple = depthFree || (constDepth && this->depthFunc == DEPTH_FUNC_LEQUAL);
        /* The per-pixel-z span kernel needs either no depth interaction at all
         * or a depth test it can walk; a no-op test is free either way. */
        const bool depthSimpleWithZ = depthFree || (doDepthTest != 0);
        /* The span kernels implement the LEQUAL comparison; ALWAYS simply never
         * rejects, so it is the same code with the test switched off. */
        const bool depthFuncSupported =
            (this->depthFunc == DEPTH_FUNC_LEQUAL) || (this->depthFunc == DEPTH_FUNC_ALWAYS);
#ifndef NSP_NO_TEXELCOLOUR
        /* GL_REPLACE takes the colour straight out of the texture, which is the
         * same result as a MODULATE against a white factor -- and the full
         * screen menu layers are exactly this, so they can use the plain copy
         * kernel instead of the tinted one. */
        const bool texelColour = (opRgb == COLOR_OP_REPLACE) &&
                                 ((opAlpha == COLOR_OP_REPLACE) ||
                                  ((opAlpha == COLOR_OP_MODULATE) && (tfA == 255)));
#else
        const bool texelColour = false;
#endif
        bool fastCopy = copyKind && (pureModulate || texelColour) && flatWhite && alphaOk && depthSimple && !s_noFast;
        if (writeDepth != 0)
        {
            this->depthWritten = 1;
        }
        if (getenv("NSP_NO_FAST_COPY") != NULL)
        {
            fastCopy = false;
        }
        static const bool s_noFastArgb = getenv("NSP_NO_FAST_ARGB") != NULL;
        /* Additive draws (glows, lasers) use a completely different blend
         * equation, so they stay on the general path. */
        const bool fastArgb = (tex != NULL) && (texKind == 1) && pureModulate && flatWhite && alphaOk && depthSimple &&
                              (additive == 0) && !s_noFast && !s_noFastArgb;
        (void)fastArgb;

        if (g_NspireDrawDebug && this->drawCalls <= 8 && p == 0)
        {
            static int s_fp;
            if (s_fp < 40)
            {
                s_fp++;
                fprintf(stderr, "[fastdbg] draw=%u copyKind=%d kind=%d pureMod=%d flatWhite=%d(%d,%d,%d,%d) depthSimple=%d(const=%d df=%d) doDepth=%d writeDepth=%d fast=%d\n",
                        this->drawCalls, (int)copyKind, (int)texKind, (int)pureModulate, (int)flatWhite,
                        v[0].r, v[0].g, v[0].b, v[0].a, (int)depthSimple, (int)constDepth, (int)this->depthFunc,
                        (int)doDepthTest, (int)writeDepth, (int)fastCopy);
            }
        }

        /* A constant depth of 0 against a depth buffer cleared to 0 with
         * DEPTH_FUNC_LEQUAL can never reject a pixel, and nothing is written
         * back, so the whole per-pixel depth stage folds away. */
        const bool depthNoop = (this->depthWritten == 0) && constDepth && (writeDepth == 0) && (this->depthFunc == DEPTH_FUNC_LEQUAL) &&
                               (this->clearDepth == 0) && ((v[0].z >> 16) <= 0);

        {
            u32 why = 0;
            const bool depthPerPixelOk = (doDepthTest != 0) && (depthNoop == false) &&
                                          (this->depthFunc == DEPTH_FUNC_LEQUAL);
            const bool depthOk = depthFree || constDepth || depthPerPixelOk;
            if (tex == NULL) { why |= 1u << 0; }
            if (!depthOk) { why |= 1u << 1; }
            if (!pureModulate) { why |= 1u << 2; }
            if (!alphaFactorWhite) { why |= 1u << 3; }
            if (!flatWhite) { why |= 1u << 4; }
            if (additive) { why |= 1u << 5; }
            if (texKind == 1 || texKind == 2)
            {
                if (vA != 255) { why |= 1u << 6; }
            }
            else if (!alphaOk) { why |= 1u << 7; }

            if (why == 0) { g_leanTris++; }
            else { g_genTris++; g_whyBits |= why; }
            static const u32 s_whyFrom = getenv("NSP_WHY_FROM") ? (u32)atoi(getenv("NSP_WHY_FROM")) : 0u;
            g_NspireWhyFrom = s_whyFrom;
            if (g_NspireDrawDebug && why != 0 && g_NspireWhyFrame >= g_NspireWhyFrom)
            {
                fprintf(stderr, "[why] f=%u draw=%u why=%X kind=%d alphaClass=%d blend=%d add=%d vA=%d tf=%08X depth=%d/%d op=%d/%d constZ=%d px=%d\n",
                        (unsigned)g_NspireWhyFrame, this->drawCalls, (unsigned)why, (int)texKind,
                        (int)(tex != NULL ? tex->alphaClass : -1), (int)blend, (int)additive, (int)vA,
                        (unsigned)this->textureFactor, (int)doDepthTest, (int)writeDepth,
                        (int)opRgb, (int)opAlpha, (int)constDepth, (int)(this->pixelsRasterized - dbgPx0));
            }
        }

        /* Skip the per-pixel UV clamp when the whole triangle is inside the
         * texture: bilinear-free interpolation of a convex triangle can never
         * leave the bounding box of its vertices. */
        bool uvInRange = true;
        if (tex != NULL)
        {
            for (i32 k = 0; k < 3; k++)
            {
                const i32 uu = v[k].u >> 16;
                const i32 vv2 = v[k].v >> 16;
                if (uu < 0 || uu >= texW || vv2 < 0 || vv2 >= texH)
                {
                    uvInRange = false;
                }
            }
        }

        /* ---- scanline bounds: for each edge, col as a function of row ---- */
        i32 rowLo = v[0].row;
        i32 rowHi = v[0].row;
        for (i32 k = 1; k < 3; k++)
        {
            if (v[k].row < rowLo)
            {
                rowLo = v[k].row;
            }
            if (v[k].row > rowHi)
            {
                rowHi = v[k].row;
            }
        }
        i32 rowStart = (rowLo + 0xFFFF) >> 16; /* first pixel row whose centre is inside */
        i32 rowEnd = (rowHi >> 16) + 1;        /* exclusive */
        if (rowStart < 0)
        {
            rowStart = 0;
        }
        if (rowEnd > FB_W)
        {
            rowEnd = FB_W;
        }
        if (rowStart >= rowEnd)
        {
            continue;
        }

        struct EdgeBound
        {
            i32 col;  /* current bound, 16.16 */
            i32 step; /* 16.16 per pixel row */
            i32 kind; /* -1 = upper bound, +1 = lower bound, 0 = ignore */
        };
        EdgeBound bounds[3];

        {
            i32 rowpx = (rowStart << 16) + 32768;
            for (i32 e = 0; e < 3; e++)
            {
                const NspireRasterVertex *a = &v[e];
                const NspireRasterVertex *b = &v[(e + 1) % 3];
                i32 dr = b->row - a->row;
                i32 dc = b->col - a->col;
                if (dr == 0)
                {
                    /* edge parallel to the column axis: either always inside or always outside */
                    i32 cross = (i32)(-((long long)dc * (long long)(rowpx - a->row)) >> 16);
                    bounds[e].kind = (cross < 0) ? 2 : 0; /* 2 = reject whole triangle */
                    bounds[e].col = 0;
                    bounds[e].step = 0;
                    continue;
                }
                /* Integer 16.16 col-per-row slope from a reciprocal: the
                 * literal (dc << 16) / dr form is a libgcc 64-bit division,
                 * and this runs three times per triangle on a chip with no
                 * hardware divider at all. */
                const i32 adr = (dr < 0) ? -dr : dr;
                i32 edgeShift = 0;
                const i64 edgeMant = NspRecipMant(adr, &edgeShift);
                long long ratio = NspDivMul16((i64)dc, edgeMant, edgeShift);
                if (dr < 0)
                {
                    ratio = -ratio;
                }
                const long long startCol = (long long)a->col + (((long long)(rowpx - a->row) * ratio) >> 16);
                bounds[e].col = (i32)startCol;
                bounds[e].step = (i32)ratio;
                bounds[e].kind = (dr > 0) ? 1 : -1;
            }
        }

        bool rejectTriangle = false;
        for (i32 e = 0; e < 3; e++)
        {
            if (bounds[e].kind == 2)
            {
                rejectTriangle = true;
            }
        }
        if (rejectTriangle)
        {
            continue;
        }

        /* ---- attribute planes ---- */
        /* One reciprocal for the whole triangle instead of one soft-float
         * divide, and one 64-bit multiply per attribute instead of three
         * soft-float calls. */
        i32 recipShift = 0;
        const i64 recipMant = NspRecipMant(area, &recipShift);
        const i32 duRow = NspAttrDelta(v[0].u, v[1].u, v[2].u, v[0].row, v[1].row, v[2].row, v[0].col, v[1].col,
                                      v[2].col, true, recipMant, recipShift);
        const i32 duCol = NspAttrDelta(v[0].u, v[1].u, v[2].u, v[0].row, v[1].row, v[2].row, v[0].col, v[1].col,
                                      v[2].col, false, recipMant, recipShift);
        const i32 dvRow = NspAttrDelta(v[0].v, v[1].v, v[2].v, v[0].row, v[1].row, v[2].row, v[0].col, v[1].col,
                                      v[2].col, true, recipMant, recipShift);
        const i32 dvCol = NspAttrDelta(v[0].v, v[1].v, v[2].v, v[0].row, v[1].row, v[2].row, v[0].col, v[1].col,
                                      v[2].col, false, recipMant, recipShift);
        const i32 dzRow = NspAttrDelta(v[0].z, v[1].z, v[2].z, v[0].row, v[1].row, v[2].row, v[0].col, v[1].col,
                                      v[2].col, true, recipMant, recipShift);
        const i32 dzCol = NspAttrDelta(v[0].z, v[1].z, v[2].z, v[0].row, v[1].row, v[2].row, v[0].col, v[1].col,
                                      v[2].col, false, recipMant, recipShift);

        /* values at the centre of pixel column 0 on the first scanline */
        const i32 firstRowPx = (rowStart << 16) + 32768;
        const i32 colZeroPx = 32768;
        i32 curU = v[0].u + (i32)(((long long)duRow * (long long)(firstRowPx - v[0].row)) >> 16) +
                   (i32)(((long long)duCol * (long long)(colZeroPx - v[0].col)) >> 16);
        i32 curV = v[0].v + (i32)(((long long)dvRow * (long long)(firstRowPx - v[0].row)) >> 16) +
                   (i32)(((long long)dvCol * (long long)(colZeroPx - v[0].col)) >> 16);
        i32 curZ = v[0].z + (i32)(((long long)dzRow * (long long)(firstRowPx - v[0].row)) >> 16) +
                   (i32)(((long long)dzCol * (long long)(colZeroPx - v[0].col)) >> 16);

        NSP_TR("[t] f=%u rows=%d..%d tex=%dx%d k=%d duR=%d duC=%d dvR=%d dvC=%d dzR=%d dzC=%d rm=%d rs=%d\n",
               (unsigned)g_NspireWhyFrame, (int)rowStart, (int)rowEnd, (int)(tex ? texW : 0),
               (int)(tex ? (i32)texH : 0), (int)texKind, (int)duRow, (int)duCol, (int)dvRow, (int)dvCol,
               (int)dzRow, (int)dzCol, (int)recipMant, (int)recipShift);

        for (i32 row = rowStart; row < rowEnd; row++, curU += duRow, curV += dvRow, curZ += dzRow)
        {
            i32 lo = 0;
            i32 hi = (FB_H << 16) - 1;
            for (i32 e = 0; e < 3; e++)
            {
                const EdgeBound *bnd = &bounds[e];
                if (bnd->kind == 1)
                {
                    if (bnd->col > lo)
                    {
                        lo = bnd->col;
                    }
                }
                else if (bnd->kind == -1)
                {
                    if (bnd->col < hi)
                    {
                        hi = bnd->col;
                    }
                }
                bounds[e].col += bnd->step;
            }

            i32 c0 = (lo + 0xFFFF) >> 16;
            i32 c1 = (hi >> 16) + 1;
            if (c0 < 0)
            {
                c0 = 0;
            }
            if (c1 > FB_H)
            {
                c1 = FB_H;
            }
            if (c0 >= c1)
            {
                continue;
            }
            g_NspireSpanPx += (u32)(c1 - c0);
            /* True painted extent of this call: the bbox of the quad is useless
             * when a full-screen quad only paints a strip (the HUD banner). */
            if (callIdx < NSP_SIG_MAX)
            {
                u32 *rb = g_NspireCurRealBox[callIdx];
                if (row < rb[0]) rb[0] = (u32)row;
                if (row > rb[1]) rb[1] = (u32)row;
                if (c0 < (i32)rb[2]) rb[2] = (u32)c0;
                if (c1 - 1 > (i32)rb[3]) rb[3] = (u32)(c1 - 1);
            }
            NSP_TR("[s] f=%u r=%d c0=%d c1=%d\n", (unsigned)g_NspireWhyFrame, (int)row, (int)c0, (int)c1);

            /* curU/curV/curZ hold the values at pixel column 0 of this scanline */
            i32 su = curU + duCol * c0;
            i32 sv = curV + dvCol * c0;
            i32 sz = curZ + dzCol * c0;

            u16 *dst = this->framebuffer + (size_t)row * FB_H + (size_t)c0;
            u8 *dep = this->depthBuffer + (size_t)row * FB_H + (size_t)c0;

            /* A 1x1 texture (the full-screen fade/smoke overlays) samples the same
             * texel everywhere: resolve its colour once and store it per span. */
            if ((tex != NULL) && (texW == 1) && (texH == 1) && (additive == 0) &&
                (opRgb == COLOR_OP_REPLACE) && (opAlpha == COLOR_OP_REPLACE) && (depthFree || constDepth))
            {
                const u16 texel0 = tex->pixels[0];
                i32 r0;
                i32 g0;
                i32 b0;
                i32 a0;
                if (texKind == 1)
                {
                    a0 = (i32)((texel0 >> 12) & 0xF) * 17;
                    r0 = (i32)((texel0 >> 8) & 0xF) * 17;
                    g0 = (i32)((texel0 >> 4) & 0xF) * 17;
                    b0 = (i32)(texel0 & 0xF) * 17;
                    a0 = (vA == 255) ? a0 : NspDiv255(a0 * vA);
                }
                else if (texKind == 2)
                {
                    const i32 ta = (texel0 & 0x8000) != 0 ? 255 : 0;
                    r0 = (i32)k5to8[(texel0 >> 10) & 0x1F];
                    g0 = (i32)k5to8[(texel0 >> 5) & 0x1F];
                    b0 = (i32)k5to8[texel0 & 0x1F];
                    a0 = (vA == 255) ? ta : NspDiv255(ta * vA);
                }
                else
                {
                    r0 = (i32)k5to8[(texel0 >> 11) & 0x1F];
                    g0 = (i32)k6to8[(texel0 >> 5) & 0x3F];
                    b0 = (i32)k5to8[texel0 & 0x1F];
                    a0 = vA;
                }
                const bool spanTestZ4 = (doDepthTest != 0) && (depthNoop == false);
                const bool spanWriteZ4 = (writeDepth != 0) && (depthNoop == false);
                NSP_TR("[k] const1 f=%u\n", (unsigned)g_NspireWhyFrame);
                NspSpanConst(dst, dep, r0, g0, b0, a0, c1 - c0, spanTestZ4 ? 1 : 0, spanWriteZ4 ? 1 : 0, spanZ);
                this->pixelsRasterized += (u32)(c1 - c0);
                this->pixelsFast += (u32)(c1 - c0);
                g_fastBlend++;
                continue;
            }

            /* ARGB4444 drawn with the texel's own colour and the texel's own
             * alpha scaled by a single factor: either MODULATE with a white
             * vertex colour and a white RGB factor (the factor's alpha then
             * carries the transparency), or REPLACE with any vertex alpha.
             * Both are the stage background: ~450 triangles per frame that used
             * to walk the fully general loop at ~2 us per pixel. */
            const bool colorIsTexel =
                (opRgb == COLOR_OP_REPLACE) ||
                ((opRgb == COLOR_OP_MODULATE) && flatWhite && (tfR == 255) && (tfG == 255) && (tfB == 255));
            i32 alphaScale = -1;
            if (opAlpha == COLOR_OP_REPLACE)
            {
                alphaScale = vA;
            }
            else if (opAlpha == COLOR_OP_MODULATE)
            {
                alphaScale = (vA == 255) ? tfA : NspDiv255(vA * tfA);
            }
            /* Fog turns a vertex alpha into a fractional coverage the two-step
             * GBA path cannot express, so those spans take the exact blender. */
            const bool fogTranslucent = s_nspFogOn && (alphaScale > 0) && (alphaScale < 255);
            if ((tex != NULL) && (texKind == 1) && (blend != 0) && (additive == 0) && colorIsTexel &&
                (alphaScale > 0) && (depthSimpleWithZ || constDepth) && depthFuncSupported &&
                (fogTranslucent == false))
            {
                /* A constant-depth triangle passes dz = 0, which collapses the
                 * per-pixel z walk to the general loop's clamped constant. */
                const bool spanTestZb = (doDepthTest != 0) && (depthNoop == false) &&
                                        (this->depthFunc == DEPTH_FUNC_LEQUAL);
                const bool spanWriteZb = (writeDepth != 0) && (depthNoop == false);
                NSP_TR("[k] b4444 f=%u a=%d\n", (unsigned)g_NspireWhyFrame, (int)alphaScale);
                if (NSP_GBA_ALPHA != 0)
                {
                    NspSpanGba4444Z(dst, dep, tex->pixels, (u32)texH, texW, (i32)su, (i32)sv, (i32)duCol,
                                    (i32)dvCol, c1 - c0, spanTestZb ? 1 : 0, spanWriteZb ? 1 : 0, sz,
                                    constDepth ? 0 : dzCol, (alphaScale < 240) ? 1 : 0);
                    this->pixelsRasterized += (u32)(c1 - c0);
                    this->pixelsFast += (u32)(c1 - c0);
                    g_fastBlend++;
                    continue;
                }
                NspSpanBlend4444Z(dst, dep, tex->pixels, (u32)texH, texW, (i32)su, (i32)sv, (i32)duCol,
                                  (i32)dvCol, c1 - c0, spanTestZb ? 1 : 0, spanWriteZb ? 1 : 0, sz,
                                  constDepth ? 0 : dzCol, alphaScale);
                this->pixelsRasterized += (u32)(c1 - c0);
                this->pixelsFast += (u32)(c1 - c0);
                g_fastBlend++;
                continue;
            }

            /* Colour-keyed / opaque RGB565 at a constant channel scale with a
             * per-pixel depth walk: the stage background mesh (why=0x04). */
            {
                i32 effAlpha = vA;
                if ((opAlpha == COLOR_OP_MODULATE) && !noModAlpha)
                {
                    effAlpha = NspDiv255(effAlpha * tfA);
                }
                const i32 fogR = (i32)((s_nspFogColor >> 16) & 0xFF);
                const i32 fogG = (i32)((s_nspFogColor >> 8) & 0xFF);
                const i32 fogB = (i32)(s_nspFogColor & 0xFF);
                const bool bgDropDepth = s_bgNoDepth && (texKind == 3) && !constDepth &&
                                         (doDepthTest != 0) && (writeDepth != 0) &&
                                         (opRgb == COLOR_OP_MODULATE);
                /* Fogged background: instead of blending, bake
                 * c' = f*c + (1-f)*fogColour into the channel tables so the
                 * span kernel keeps its single-table-lookup per pixel. */
                const bool fogTint = s_nspFogOn && (effAlpha > 0) && (effAlpha < 255);
                if ((tex != NULL) && ((texKind == 0) || (texKind == 3)) &&
                    ((effAlpha == 255) || fogTint) &&
                    (additive == 0) && (bgDropDepth || depthSimpleWithZ || constDepth) &&
                    depthFuncSupported && ((opRgb == COLOR_OP_MODULATE) || (opRgb == COLOR_OP_REPLACE)) &&
                    !s_noCopyTint)
                {
                    u16 oR[32];
                    u16 oG[64];
                    u16 oB[32];
                    for (i32 q = 0; q < 32; q++)
                    {
                        i32 rr = (i32)k5to8[q];
                        i32 bb = rr;
                        if ((opRgb == COLOR_OP_MODULATE) && !noModRgb)
                        {
                            rr = NspDiv255(NspDiv255(rr * vR) * tfR);
                            bb = NspDiv255(NspDiv255(bb * vB) * tfB);
                        }
                        if (fogTint)
                        {
                            rr = NspDiv255(rr * effAlpha + fogR * (255 - effAlpha));
                            bb = NspDiv255(bb * effAlpha + fogB * (255 - effAlpha));
                        }
                        oR[q] = (u16)((u16)((rr >> 3) & 0x1F) << 11);
                        oB[q] = (u16)((bb >> 3) & 0x1F);
                    }
                    for (i32 q = 0; q < 64; q++)
                    {
                        i32 gg = (i32)k6to8[q];
                        if ((opRgb == COLOR_OP_MODULATE) && !noModRgb)
                        {
                            gg = NspDiv255(NspDiv255(gg * vG) * tfG);
                        }
                        if (fogTint)
                        {
                            gg = NspDiv255(gg * effAlpha + fogG * (255 - effAlpha));
                        }
                        oG[q] = (u16)((u16)((gg >> 2) & 0x3F) << 5);
                    }
                    const bool spanTestZc = (doDepthTest != 0) && (depthNoop == false);
                    const bool spanWriteZc = (writeDepth != 0) && (depthNoop == false);
#if !defined(NSP_SKIP_TINTLAYER)
                    /* Only when the depth plane is out of the picture: NspSpanCopy carries a
                     * constant z, so a per-pixel z walk must stay on the tinting kernel. */
                    if (s_noCopyTint == false && (texKind == 3) && (doDepthTest == 0) && (writeDepth == 0) &&
                        (opRgb == COLOR_OP_MODULATE) && !noModRgb && (fogTint == false))
                    {
                        const u16 *tinted = NspTintLayer(tex->pixels, (u32)tex->width,
                                                         (u32)tex->height, vR, vG, vB, tfR, tfG, tfB);
                        if (tinted != NULL)
                        {
                            g_NspireTintLayers++;
                            NSP_TR("[k] tintcpy f=%u\n", (unsigned)g_NspireWhyFrame);
                            NspSpanCopy(dst, dep, tinted, (u32)texH, texW, (u32)su, (u32)sv,
                                        (u32)duCol, (u32)dvCol, c1 - c0, 0x7FFFu, 0, 0,
                                        (u8)NspClamp255(sz >> 16), 1);
                            this->pixelsRasterized += (u32)(c1 - c0);
                            this->pixelsFast += (u32)(c1 - c0);
                            g_fastBlend++;
                            continue;
                        }
                    }
#endif
                    NSP_TR("[k] cptint f=%u kind=%d\n", (unsigned)g_NspireWhyFrame, (int)texKind);
                    NspSpanCopyTintZ(dst, dep, tex->pixels, (u32)texH, texW, (i32)su, (i32)sv,
                                     (i32)duCol, (i32)dvCol, c1 - c0,
                                     (bgDropDepth || !spanTestZc) ? 0 : 1,
                                     (bgDropDepth || !spanWriteZc) ? 0 : 1, sz,
                                     constDepth ? 0 : dzCol, oR, oG, oB, (texKind == 3) ? 1 : 0);
                    this->pixelsRasterized += (u32)(c1 - c0);
                    this->pixelsFast += (u32)(c1 - c0);
                    g_fastBlend++;
                    continue;
                }
            }

            /* Tinted ARGB4444 at a constant vertex colour: the stage background
             * (why=0x5C).  Four bits per channel mean the whole source colour is
             * one of sixteen values, so the per-pixel modulate work collapses to
             * table lookups. */
            {
                const bool flatColor = (v[0].r == v[1].r) && (v[0].g == v[1].g) && (v[0].b == v[1].b) &&
                                       (v[0].a == v[1].a) && (v[0].r == v[2].r) && (v[0].g == v[2].g) &&
                                       (v[0].b == v[2].b) && (v[0].a == v[2].a);
                if ((tex != NULL) && (texKind == 1) && (blend != 0) && (additive == 0) && flatColor &&
                    (vA > 0) && (depthSimpleWithZ || constDepth) && depthFuncSupported && !s_noTint)
                {
                    u8 tR[16];
                    u8 tG[16];
                    u8 tB[16];
                    u8 tA[16];
                    for (i32 q = 0; q < 16; q++)
                    {
                        i32 rr = q * 17;
                        i32 gg = rr;
                        i32 bb = rr;
                        i32 aa = rr;
                        if (opRgb == COLOR_OP_MODULATE)
                        {
                            if (!noModRgb)
                            {
                                rr = NspDiv255(NspDiv255(rr * vR) * tfR);
                                gg = NspDiv255(NspDiv255(gg * vG) * tfG);
                                bb = NspDiv255(NspDiv255(bb * vB) * tfB);
                            }
                        }
                        else if (opRgb == COLOR_OP_ADD)
                        {
                            rr = NspDiv255(rr * vR) + tfR;
                            gg = NspDiv255(gg * vG) + tfG;
                            bb = NspDiv255(bb * vB) + tfB;
                            if (rr > 255) { rr = 255; }
                            if (gg > 255) { gg = 255; }
                            if (bb > 255) { bb = 255; }
                        }
                        if (vA != 255)
                        {
                            aa = NspDiv255(aa * vA);
                        }
                        if ((opAlpha == COLOR_OP_MODULATE) && !noModAlpha)
                        {
                            aa = NspDiv255(aa * tfA);
                        }
                        tR[q] = (u8)rr;
                        tG[q] = (u8)gg;
                        tB[q] = (u8)bb;
                        tA[q] = (u8)aa;
                    }
                    const bool spanTestZt = (doDepthTest != 0) && (depthNoop == false) &&
                                            (this->depthFunc == DEPTH_FUNC_LEQUAL);
                    const bool spanWriteZt = (writeDepth != 0) && (depthNoop == false);
                    NSP_TR("[k] tint f=%u v=%d,%d,%d,%d op=%d\n", (unsigned)g_NspireWhyFrame, (int)vR,
                           (int)vG, (int)vB, (int)vA, (int)opRgb);
                    NspSpanTint4444Z(dst, dep, tex->pixels, (u32)texH, texW, (i32)su, (i32)sv,
                                     (i32)duCol, (i32)dvCol, c1 - c0, spanTestZt ? 1 : 0,
                                     spanWriteZt ? 1 : 0, sz, constDepth ? 0 : dzCol, tR, tG, tB, tA);
                    this->pixelsRasterized += (u32)(c1 - c0);
                    this->pixelsFast += (u32)(c1 - c0);
                    g_fastBlend++;
                    continue;
                }
            }

            /* Opaque or 1-bit-masked RGB565 texture at one constant alpha:
             * REPLACE/REPLACE leaves the vertex alpha as the only alpha, and
             * MODULATE with white vertices and a white texture factor is the
             * same thing.  Both are the full-screen title and smoke layers. */
            if ((tex != NULL) && (blend != 0) && (additive == 0) && (alphaScale > 0) && (vA > 0) &&
                (depthSimpleWithZ || constDepth) && depthFuncSupported &&
                (((texKind == 0) && (opRgb == COLOR_OP_REPLACE) && (opAlpha == COLOR_OP_REPLACE)) ||
                 ((texKind == 2) && (opRgb == COLOR_OP_MODULATE) && flatWhite && (tfR == 255) &&
                  (tfG == 255) && (tfB == 255) && (tfA == 255))))
            {
                const bool spanTestZa = (doDepthTest != 0) && (depthNoop == false) &&
                                        (this->depthFunc == DEPTH_FUNC_LEQUAL);
                const bool spanWriteZa = (writeDepth != 0) && (depthNoop == false);
                NSP_TR("[k] a565 f=%u kind=%d a=%d mask=%d\n", (unsigned)g_NspireWhyFrame, (int)texKind,
                       (int)vA, (texKind == 2) ? 1 : 0);
                NspSpan565AlphaZ(dst, dep, tex->pixels, (u32)texH, texW, (i32)su, (i32)sv, (i32)duCol,
                                 (i32)dvCol, c1 - c0, spanTestZa ? 1 : 0, spanWriteZa ? 1 : 0, sz,
                                 constDepth ? 0 : dzCol, vA, (texKind == 2) ? 1 : 0);
                this->pixelsRasterized += (u32)(c1 - c0);
                this->pixelsFast += (u32)(c1 - c0);
                g_fastBlend++;
                continue;
            }

            /* GL_ADD against a white texture factor saturates every channel,
             * and an opaque RGB565 texture supplies no alpha of its own, so a
             * draw like this is a solid white fill (the screen-flash overlay).
             * 38 400 pixels per frame used to walk the general loop for it. */
            if ((tex != NULL) && (texKind == 0) && (blend != 0) && (vA == 255) && (opRgb == COLOR_OP_ADD) &&
                (tfR == 255) && (tfG == 255) && (tfB == 255) && (tfA == 255) &&
                ((opAlpha == COLOR_OP_MODULATE) || (opAlpha == COLOR_OP_ADD)) && (depthFree || constDepth))
            {
                const bool spanTestZf = (doDepthTest != 0) && (depthNoop == false);
                const bool spanWriteZf = (writeDepth != 0) && (depthNoop == false);
                NSP_TR("[k] whitecnt f=%u\n", (unsigned)g_NspireWhyFrame);
                NspSpanConst(dst, dep, 255, 255, 255, 255, c1 - c0, spanTestZf ? 1 : 0, spanWriteZf ? 1 : 0,
                             spanZ);
                this->pixelsRasterized += (u32)(c1 - c0);
                this->pixelsFast += (u32)(c1 - c0);
                g_fastBlend++;
                continue;
            }

            /* A 1x1 texture pipeline is a constant-colour fill: hoist the texel
             * unpack and the colour ops out of the span instead of repeating
             * them for 76 560 pixels. */
            const bool flatCol = (v[0].r == v[1].r) && (v[0].g == v[1].g) && (v[0].b == v[1].b) &&
                                 (v[0].a == v[1].a) && (v[0].r == v[2].r) && (v[0].g == v[2].g) &&
                                 (v[0].b == v[2].b) && (v[0].a == v[2].a);
#if !defined(_TINSPIRE)
            if ((tex != NULL) && (tex->width == 1) && (s_flatDbg < 6))
            {
                s_flatDbg++;
                fprintf(stderr, "[flatdbg] draw=%u kind=%d blend=%d add=%d flatCol=%d dswz=%d const=%d dfunc=%d op=%d/%d v=%d,%d,%d,%d tf=%08X/%d\n",
                        this->drawCalls, (int)texKind, (int)blend, (int)additive, (int)flatCol, (int)depthSimpleWithZ,
                        (int)constDepth, (int)depthFuncSupported, (int)opRgb, (int)opAlpha, (int)v[0].r, (int)v[0].g,
                        (int)v[0].b, (int)v[0].a, (unsigned)this->textureFactor, (int)tfA);
            }
#endif
            /* Only the plain 565 / ARGB4444 layouts: the binary-mask layouts
             * pack differently and a 1x1 masked texel would change meaning. */
            if ((tex != NULL) && (tex->width == 1) && (tex->height == 1) && ((texKind == 0) || (texKind == 1)) &&
                (blend != 0) && (additive == 0) &&
                flatCol && (depthSimpleWithZ || constDepth) && depthFuncSupported && !s_noFlat &&
                ((opRgb == COLOR_OP_REPLACE) || (opRgb == COLOR_OP_MODULATE)) &&
                ((opAlpha == COLOR_OP_REPLACE) || (opAlpha == COLOR_OP_MODULATE)))
            {
                const u16 t0 = tex->pixels[0];
                i32 fr;
                i32 fg;
                i32 fb;
                i32 fa;
                if (texKind == 1)
                {
                    fr = (i32)((t0 >> 8) & 0xF) * 17;
                    fg = (i32)((t0 >> 4) & 0xF) * 17;
                    fb = (i32)(t0 & 0xF) * 17;
                    fa = (i32)((t0 >> 12) & 0xF) * 17;
                    fa = (vA == 255) ? fa : NspDiv255(fa * vA);
                }
                else if (texKind == 2)
                {
                    fr = (i32)k5to8[(t0 >> 10) & 0x1F];
                    fg = (i32)k5to8[(t0 >> 5) & 0x1F];
                    fb = (i32)k5to8[t0 & 0x1F];
                    fa = ((t0 & 0x8000u) != 0) ? 255 : 0;
                    fa = (vA == 255) ? fa : NspDiv255(fa * vA);
                }
                else
                {
                    fr = (i32)k5to8[(t0 >> 11) & 0x1F];
                    fg = (i32)k6to8[(t0 >> 5) & 0x3F];
                    fb = (i32)k5to8[t0 & 0x1F];
                    fa = vA;
                }
                if ((opRgb == COLOR_OP_MODULATE) && !noModRgb)
                {
                    fr = NspDiv255(NspDiv255(fr * vR) * tfR);
                    fg = NspDiv255(NspDiv255(fg * vG) * tfG);
                    fb = NspDiv255(NspDiv255(fb * vB) * tfB);
                }
                if ((opAlpha == COLOR_OP_MODULATE) && !noModAlpha)
                {
                    fa = NspDiv255(fa * tfA);
                }
                const bool spanTestZl = (doDepthTest != 0) && (depthNoop == false);
                const bool spanWriteZl = (writeDepth != 0) && (depthNoop == false);
                NSP_TR("[k] flat1 f=%u a=%d\n", (unsigned)g_NspireWhyFrame, (int)fa);
                NspSpanFlatZ(dst, dep, fr, fg, fb, fa, c1 - c0, sz, constDepth ? 0 : dzCol,
                             spanTestZl ? 1 : 0, spanWriteZl ? 1 : 0);
                this->pixelsRasterized += (u32)(c1 - c0);
                this->pixelsFast += (u32)(c1 - c0);
                g_fastBlend++;
                continue;
            }

            /* Additive white: GL_ADD against a white texture factor saturates
             * every channel, so the texel's colour never reaches the
             * framebuffer and the draw is "blend toward white by the texel's
             * alpha". That is the stage-background glow layers, which used to
             * cost ~2 us per pixel in the general loop. */
            if ((tex != NULL) && (texKind == 1) && (blend != 0) && (additive != 0) && (vA == 255) &&
                (opRgb == COLOR_OP_ADD) && (opAlpha == COLOR_OP_MODULATE) && flatWhite && (tfR == 255) &&
                (tfG == 255) && (tfB == 255) && (tfA == 255) && (depthFree || constDepth))
            {
                NspireBuildWhiteBlendTables();
                const bool spanTestZw = (doDepthTest != 0) && (depthNoop == false);
                const bool spanWriteZw = (writeDepth != 0) && (depthNoop == false);
                NSP_TR("[k] white4444 f=%u\n", (unsigned)g_NspireWhyFrame);
                NspSpanWhite4444(dst, dep, tex->pixels, (u32)texH, texW, (i32)su, (i32)sv, (i32)duCol,
                                 (i32)dvCol, c1 - c0, spanTestZw ? 1 : 0, spanWriteZw ? 1 : 0, spanZ);
                this->pixelsRasterized += (u32)(c1 - c0);
                this->pixelsFast += (u32)(c1 - c0);
                g_fastBlend++;
                continue;
            }

            /* Lean span paths: in-range UVs, no depth interaction, plain
             * MODULATE with white vertex colour, no additive blend. */
            /* The helpers below clamp UVs, so an out-of-range triangle is fine
             * here. Constant depth lets the depth compare/write be hoisted to a
             * per-span loop selector instead of living inside the pixel body. */
            if (texelPassThrough && alphaFactorWhite && !additive && tex != NULL &&
                (depthFree || constDepth) && (flatWhite || opRgb == COLOR_OP_REPLACE))
            {
                const bool spanTestZ = (doDepthTest != 0) && (depthNoop == false);
                const bool spanWriteZ = (writeDepth != 0) && (depthNoop == false);

                if (alphaOk && (texKind == 0 || texKind == 3))
                {
                    const u16 kclr = (texKind == 3) ? (u16)0x7FFF : (u16)0xFFFF;
                    NSP_TR("[k] copy f=%u\n", (unsigned)g_NspireWhyFrame);
                    NspSpanCopy(dst, dep, tex->pixels, (u32)texH, texW, (u32)su, (u32)sv, (u32)duCol,
                                (u32)dvCol, c1 - c0, kclr, spanTestZ ? 1 : 0, spanWriteZ ? 1 : 0, spanZ,
                                (texKind == 3) ? 1 : 0);
                    this->pixelsRasterized += (u32)(c1 - c0);
                    this->pixelsFast += (u32)(c1 - c0);
                    g_fastCopy++;
                    continue;
                }
                if ((vA == 255) && (texKind == 1 || texKind == 2))
                {
                    NSP_TR("[k] b565 f=%u\n", (unsigned)g_NspireWhyFrame);
                    NspSpanBlend565(dst, dep, tex->pixels, (u32)texH, texW, texKind, (u32)su, (u32)sv,
                                    (u32)duCol, (u32)dvCol, c1 - c0, spanTestZ ? 1 : 0,
                                    spanWriteZ ? 1 : 0, spanZ);
                    this->pixelsRasterized += (u32)(c1 - c0);
                    this->pixelsFast += (u32)(c1 - c0);
                    g_fastBlend++;
                    continue;
                }
            }

            /* Opaque ARGB4444 quad with vertex-colour modulation: two multiplies
             * per channel become one table lookup, which is what the four
             * full-screen background layers need. */
            if ((tex != NULL) && (texKind == 1) && (tex->alphaClass == 1) && (additive == 0) &&
                (vA == 255) && (opRgb == COLOR_OP_MODULATE) && (opAlpha == COLOR_OP_MODULATE) &&
                (tfR == 255) && (tfG == 255) && (tfB == 255) && (tfA == 255) &&
                (depthFree || constDepth))
            {
                i32 mR[16];
                i32 mG[16];
                i32 mB[16];
                for (i32 i2 = 0; i2 < 16; i2++)
                {
                    mR[i2] = NspDiv255(i2 * 17 * vR);
                    mG[i2] = NspDiv255(i2 * 17 * vG);
                    mB[i2] = NspDiv255(i2 * 17 * vB);
                }
                const bool spanTestZ3 = (doDepthTest != 0) && (depthNoop == false);
                const bool spanWriteZ3 = (writeDepth != 0) && (depthNoop == false);
                NSP_TR("[k] mod4444 f=%u\n", (unsigned)g_NspireWhyFrame);
                NspSpanMod4444(dst, dep, tex->pixels, (u32)texH, texW, (u32)su, (u32)sv, (u32)duCol,
                               (u32)dvCol, c1 - c0, mR, mG, mB, spanTestZ3 ? 1 : 0, spanWriteZ3 ? 1 : 0, spanZ);
                this->pixelsRasterized += (u32)(c1 - c0);
                this->pixelsFast += (u32)(c1 - c0);
                g_fastCopy++;
                continue;
            }

            if (fastCopy)
            {
                /* texel copy / cut-out: no colour math, no depth, no blending */
                const u16 *tpix = tex->pixels;
                const i32 tw = texW;
                const i32 th = texH;
                const bool mask = (texKind == 3);
                const u16 kclr = mask ? (u16)0x7FFF : (u16)0xFFFF;

                i32 zd8 = v[0].z >> 16;
                if (zd8 < 0)
                {
                    zd8 = 0;
                }
                else if (zd8 > 255)
                {
                    zd8 = 255;
                }
                const bool testZ = (doDepthTest != 0);
                const bool writeZ = (writeDepth != 0);
                u8 zc = (u8)zd8;

                if (uvInRange)
                {
                    u32 su2 = (u32)su;
                    u32 sv2 = (u32)sv;
                    const u32 sud = (u32)duCol;
                    const u32 svd = (u32)dvCol;
                    for (i32 col = c0; col < c1; col++)
                    {
                        const u16 texel = tpix[(size_t)(su2 >> 16) * (size_t)th + (size_t)(sv2 >> 16)];
                        if (!mask || (texel & 0x8000) != 0)
                        {
                            if (!testZ || zc <= dep[col - c0])
                            {
                                dst[col - c0] = (u16)(texel & kclr);
                                if (writeZ)
                                {
                                    dep[col - c0] = zc;
                                }
                            }
                        }
                        su2 += sud;
                        sv2 += svd;
                    }
                }
                else
                {
                    for (i32 col = c0; col < c1; col++, su += duCol, sv += dvCol)
                    {
                        i32 tu = su >> 16;
                        i32 tv = sv >> 16;
                        if (tu < 0)
                        {
                            tu = 0;
                        }
                        else if (tu >= tw)
                        {
                            tu = tw - 1;
                        }
                        if (tv < 0)
                        {
                            tv = 0;
                        }
                        else if (tv >= th)
                        {
                            tv = th - 1;
                        }
                        const u16 texel = tpix[(size_t)tu * (size_t)th + (size_t)tv];
                        if (!mask || (texel & 0x8000) != 0)
                        {
                            if (!testZ || zc <= dep[col - c0])
                            {
                                dst[col - c0] = (u16)(texel & kclr);
                                if (writeZ)
                                {
                                    dep[col - c0] = zc;
                                }
                            }
                        }
                    }
                }

                this->pixelsRasterized += (u32)(c1 - c0);
                this->pixelsFast += (u32)(c1 - c0);
                continue;
            }

            /* Fast path for the state the game uses for nearly every sprite:
             * an ARGB4444 texture with no vertex-colour / texture-factor
             * modulation.  Texel expansion and blending both stay in 565
             * space, so there is no 888 round trip, no table gather for the
             * destination and no division per pixel. */
            if (false && texKind == 1 && noModRgb && noModAlpha && vA == 255 && !additive && tex != NULL)
            {
                const u16 *tpix = tex->pixels;
                const i32 th = texH;
                const bool blendPix = (blend != 0);
                const bool depthOn = (doDepthTest != 0);
                const bool depthLequal = (this->depthFunc == DEPTH_FUNC_LEQUAL);
                const bool depthWrite = (writeDepth != 0);
                for (i32 col = c0; col < c1;
                     col++, dst++, dep++, su += duCol, sv += dvCol, sz += dzCol)
                {
                    i32 tu = su >> 16;
                    i32 tv = sv >> 16;
                    if (tu < 0)
                    {
                        tu = 0;
                    }
                    else if (tu >= texW)
                    {
                        tu = texW - 1;
                    }
                    if (tv < 0)
                    {
                        tv = 0;
                    }
                    else if (tv >= texH)
                    {
                        tv = texH - 1;
                    }
                    const u16 texel = tpix[(size_t)tu * (size_t)th + (size_t)tv];
                    const u32 ta = (u32)((texel >> 12) & 0xF);

                    if (depthOn)
                    {
                        i32 z = sz >> 16;
                        if (z < 0)
                        {
                            z = 0;
                        }
                        else if (z > 255)
                        {
                            z = 255;
                        }
                        if (depthLequal && (u8)z > *dep)
                        {
                            g_fastDepthSkip++;
                            continue;
                        }
                        if (depthWrite)
                        {
                            *dep = (u8)z;
                        }
                    }

                    if (!blendPix || ta == 15)
                    {
                        *dst = k4444To565[texel];
                        g_fastCopy++;
                    }
                    else if (ta == 0)
                    {
                        g_fastSkip++;
                        continue;
                    }
                    else
                    {
                        /* Same arithmetic as the generic path, but with the three
                         * divisions by 255 replaced by the shift/add sequence
                         * that NspDiv255 expands to. */
                        const i32 a = (i32)ta * 17;
                        const i32 ia = 255 - a;
                        const u16 d = *dst;
                        const i32 sr = (i32)((texel >> 8) & 0xF) * 17;
                        const i32 sg = (i32)((texel >> 4) & 0xF) * 17;
                        const i32 sb = (i32)(texel & 0xF) * 17;
                        i32 dr = (i32)k5to8[(d >> 11) & 0x1F];
                        i32 dg = (i32)k6to8[(d >> 5) & 0x3F];
                        i32 db = (i32)k5to8[d & 0x1F];
                        dr = NspDiv255(sr * a + dr * ia);
                        dg = NspDiv255(sg * a + dg * ia);
                        db = NspDiv255(sb * a + db * ia);
                        if (dr > 255)
                        {
                            dr = 255;
                        }
                        if (dg > 255)
                        {
                            dg = 255;
                        }
                        if (db > 255)
                        {
                            db = 255;
                        }
                        *dst = rgb_to_565(dr, dg, db);
                        g_fastBlend++;
                    }
                    this->pixelsRasterized++;
                }
                this->pixelsFast += (u32)(c1 - c0);
                continue;
            }

            g_iterCount += (u64)(c1 - c0);
            g_rowCount++;
            for (i32 col = c0; col < c1; col++, dst++, dep++, su += duCol, sv += dvCol, sz += dzCol)
            {
                i32 r;
                i32 g;
                i32 b;
                i32 alpha;

                if (tex != NULL)
                {
                    i32 tu = su >> 16;
                    i32 tv = sv >> 16;
                    if (tu < 0)
                    {
                        tu = 0;
                    }
                    else if (tu >= texW)
                    {
                        tu = texW - 1;
                    }
                    if (tv < 0)
                    {
                        tv = 0;
                    }
                    else if (tv >= texH)
                    {
                        tv = texH - 1;
                    }
                    u16 texel = tex->pixels[(size_t)tu * (size_t)texH + (size_t)tv];
                    if (texKind == 1)
                    {
                        const i32 ta = (i32)((texel >> 12) & 0xF) * 17;
                        r = (i32)((texel >> 8) & 0xF) * 17;
                        g = (i32)((texel >> 4) & 0xF) * 17;
                        b = (i32)(texel & 0xF) * 17;
                        alpha = (vA == 255) ? ta : NspDiv255(ta * vA);
                    }
                    else if (texKind == 2)
                    {
                        const i32 ta = (texel & 0x8000) != 0 ? 255 : 0;
                        r = (i32)k5to8[(texel >> 10) & 0x1F];
                        g = (i32)k5to8[(texel >> 5) & 0x1F];
                        b = (i32)k5to8[texel & 0x1F];
                        alpha = (vA == 255) ? ta : NspDiv255(ta * vA);
                    }
                    else
                    {
                        r = (i32)k5to8[(texel >> 11) & 0x1F];
                        g = (i32)k6to8[(texel >> 5) & 0x3F];
                        b = (i32)k5to8[texel & 0x1F];
                        alpha = vA;
                    }

                    if (opRgb == COLOR_OP_MODULATE)
                    {
                        if (!noModRgb)
                        {
                            r = NspDiv255(r * vR);
                            g = NspDiv255(g * vG);
                            b = NspDiv255(b * vB);
                            r = NspDiv255(r * tfR);
                            g = NspDiv255(g * tfG);
                            b = NspDiv255(b * tfB);
                        }
                    }
                    else if (opRgb == COLOR_OP_ADD)
                    {
                        /* GL_COMBINE_RGB = GL_ADD with the default sources is
                         * Arg0*Arg1 + Arg2 = (texel * vertex) + textureFactor.
                         * Adding the vertex color unscaled made every sprite of
                         * an additive ANM script saturate to white. */
                        r = NspDiv255(r * vR) + tfR;
                        g = NspDiv255(g * vG) + tfG;
                        b = NspDiv255(b * vB) + tfB;
                        if (r > 255)
                        {
                            r = 255;
                        }
                        if (g > 255)
                        {
                            g = 255;
                        }
                        if (b > 255)
                        {
                            b = 255;
                        }
                    }
                    if (opAlpha == COLOR_OP_MODULATE)
                    {
                        if (!noModAlpha)
                        {
                            alpha = NspDiv255(alpha * tfA);
                        }
                    }
                }
                else
                {
                    r = vR;
                    g = vG;
                    b = vB;
                    alpha = vA;
                    if (opRgb == COLOR_OP_MODULATE)
                    {
                        r = NspDiv255(r * tfR);
                        g = NspDiv255(g * tfG);
                        b = NspDiv255(b * tfB);
                    }
                }

                if (doDepthTest && !depthNoop)
                {
                    i32 z = sz >> 16;
                    if (z < 0)
                    {
                        z = 0;
                    }
                    else if (z > 255)
                    {
                        z = 255;
                    }
                    const u8 cur = *dep;
                    if (this->depthFunc == DEPTH_FUNC_LEQUAL)
                    {
                        if ((u8)z > cur)
                        {
                            continue;
                        }
                    }
                    if (writeDepth)
                    {
                        *dep = (u8)z;
                    }
                }

                if (blend && alpha < 255)
                {
                    if (alpha <= 0)
                    {
                        if (!additive)
                        {
                            continue;
                        }
                    }
                    i32 dr = (i32)k5to8[(*dst >> 11) & 0x1F];
                    i32 dg = (i32)k6to8[(*dst >> 5) & 0x3F];
                    i32 db = (i32)k5to8[*dst & 0x1F];
                    if (additive)
                    {
                        dr += NspDiv255(r * alpha);
                        dg += NspDiv255(g * alpha);
                        db += NspDiv255(b * alpha);
                    }
                    else
                    {
                        dr = NspDiv255(r * alpha + dr * (255 - alpha));
                        dg = NspDiv255(g * alpha + dg * (255 - alpha));
                        db = NspDiv255(b * alpha + db * (255 - alpha));
                    }
                    if (dr > 255)
                    {
                        dr = 255;
                    }
                    if (dg > 255)
                    {
                        dg = 255;
                    }
                    if (db > 255)
                    {
                        db = 255;
                    }
                    *dst = rgb_to_565(dr, dg, db);
                }
                else
                {
                    *dst = rgb_to_565(r, g, b);
                }
                this->pixelsRasterized++;
            }
        }
    }

    /* Composite snapshot: taken once, at the end of the call that completes
     * the prefix measured on the previous frame. */
    if (NspBgCacheEnabled() && s_prepP > 0 && callIdx + 1 == s_prepP && this->framebuffer != NULL)
    {
        if (s_comp565 == NULL)
        {
            s_comp565 = (u16 *)malloc((size_t)FB_W * FB_H * sizeof(u16));
        }
        if (s_frameHasDepth && s_compDep == NULL)
        {
            s_compDep = (u8 *)malloc((size_t)FB_W * FB_H);
        }
        if (s_comp565 != NULL)
        {
            std::memcpy(s_comp565, this->framebuffer, (size_t)FB_W * FB_H * sizeof(u16));
            s_compHasDepth = (u8)(s_frameHasDepth ? 1 : 0);
            if (s_compHasDepth && s_compDep != NULL && this->depthBuffer != NULL)
            {
                std::memcpy(s_compDep, this->depthBuffer, (size_t)FB_W * FB_H);
            }
            for (u32 k = 0; k < s_prepP && k < NSP_SIG_MAX; k++)
            {
                s_compSig[k] = g_NspireCurSig[k];
            }
            s_compP = s_prepP;
            s_compValid = 1;
            s_prepP = 0;
        }
    }

    {
        const u32 callMs = nsp_millis() - tDraw0;
        g_NspireDrawMs += callMs;
        if (g_NspireCallN < NSP_CALL_MAX)
        {
            g_NspireCallMs[g_NspireCallN] = callMs;
            g_NspireCallPrims[g_NspireCallN] = primCount;
            g_NspireCallPx[g_NspireCallN] = this->pixelsRasterized - pxAtEntry;
            g_NspireCallCount[g_NspireCallN] = count;
            g_NspireCallLean[g_NspireCallN] = (i32)g_leanTris - leanAtEntry;
            g_NspireCallGen[g_NspireCallN] = (i32)g_genTris - genAtEntry;
            g_NspireCallWhy[g_NspireCallN] = (i32)(g_whyBits & ~whyAtEntry);
            g_NspireCallFastPx[g_NspireCallN] = (i32)(this->pixelsFast - fastAtEntry);
            g_NspireCallSt[g_NspireCallN][0] = stTex;
            g_NspireCallSt[g_NspireCallN][1] = stOp;
            g_NspireCallSt[g_NspireCallN][2] = stTf;
            g_NspireCallSt[g_NspireCallN][3] = stBl;
            g_NspireCallSt[g_NspireCallN][4] = stV0u;
            g_NspireCallSt[g_NspireCallN][5] = stV0v;
            g_NspireCallSt[g_NspireCallN][6] = stV0r;
            g_NspireCallSt[g_NspireCallN][7] = stV0c;
            {
                const char *nm = (tex != NULL) ? tex->name : "";
                i32 q = 0;
                while (q < (i32)sizeof(g_NspireCallName[0]) - 1 && nm[q] != '\0')
                {
                    g_NspireCallName[g_NspireCallN][q] = nm[q];
                    q++;
                }
                g_NspireCallName[g_NspireCallN][q] = '\0';
            }
            if (bbMaxR >= bbMinR && bbMaxC >= bbMinC && callIdx < NSP_SIG_MAX)
            {
                g_NspireCurBox[callIdx][0] = (u32)bbMinR;
                g_NspireCurBox[callIdx][1] = (u32)bbMaxR;
                g_NspireCurBox[callIdx][2] = (u32)bbMinC;
                g_NspireCurBox[callIdx][3] = (u32)bbMaxC;
            }
            if (bbMaxR >= bbMinR && bbMaxC >= bbMinC)
            {
                g_NspireCallSt[g_NspireCallN][8] = (u32)bbMinR;
                g_NspireCallSt[g_NspireCallN][9] = (u32)bbMaxR;
                g_NspireCallSt[g_NspireCallN][10] = (u32)bbMinC;
                g_NspireCallSt[g_NspireCallN][11] = (u32)bbMaxC;
            }
            else
            {
                g_NspireCallSt[g_NspireCallN][8] = 0xFFFFFFFFu;
                g_NspireCallSt[g_NspireCallN][9] = 0xFFFFFFFFu;
                g_NspireCallSt[g_NspireCallN][10] = 0xFFFFFFFFu;
                g_NspireCallSt[g_NspireCallN][11] = 0xFFFFFFFFu;
            }
            g_NspireCallN++;
        }
    }
    if (g_NspireDrawDebug && this->drawCalls <= 12)
    {
        nsp_log("[dp] call=%u texKind=%d blend=%d iters=%u rows=%u\n", (unsigned)this->drawCalls,
                (int)texKind, (int)blend, (unsigned)g_iterCount, (unsigned)g_rowCount);
    }
    g_fastCopy = g_fastBlend = g_fastSkip = g_fastDepthSkip = 0;
    if (g_NspireDrawDebug)
    {
        nsp_log("[cls] lean=%u gen=%u why=%08X\n", (unsigned)g_leanTris, (unsigned)g_genTris,
                (unsigned)g_whyBits);
    }
    g_iterCount = 0;
    g_rowCount = 0;
}

/* One-shot device-side benchmark of the real rasteriser.  The synthetic blit
 * benchmarks in the platform layer only measure raw memory traffic; this runs
 * the actual pixel loops with the exact state the game uses, so the numbers
 * are directly comparable with the [frame] draw= figure in the log. */
void NspireGfx::SelfBench()
{
    struct BenchVertex
    {
        f32 x, y, z, w;
        f32 u, v;
        u8 r, g, b, a;
        u8 pad[4];
    };
    static BenchVertex vb[4];

    const u16 corners[4][2] = {{0, 0}, {FB_W, 0}, {0, FB_H}, {FB_W, FB_H}};
    const f32 uvs[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}};
    for (i32 i = 0; i < 4; i++)
    {
        vb[i].x = (f32)corners[i][0];
        vb[i].y = (f32)corners[i][1];
        vb[i].z = 0.0f;
        vb[i].w = 1.0f;
        vb[i].u = uvs[i][0];
        vb[i].v = uvs[i][1];
        vb[i].r = 255;
        vb[i].g = 255;
        vb[i].b = 255;
        vb[i].a = 255;
    }

    const i32 texW = 128;
    const i32 texH = 128;
    u16 *tex565 = (u16 *)malloc((size_t)texW * texH * 2);
    u16 *tex4444opaque = (u16 *)malloc((size_t)texW * texH * 2);
    u16 *tex4444half = (u16 *)malloc((size_t)texW * texH * 2);
    if (tex565 == NULL || tex4444opaque == NULL || tex4444half == NULL)
    {
        free(tex565);
        free(tex4444opaque);
        free(tex4444half);
        return;
    }
    for (i32 y = 0; y < texH; y++)
    {
        for (i32 x = 0; x < texW; x++)
        {
            const u32 r5 = (u32)(x * 31 / texW);
            const u32 g6 = (u32)(y * 63 / texH);
            const u32 b5 = (u32)(((x + y) * 31) / (texW + texH));
            const size_t i = (size_t)y * texW + x;
            tex565[i] = (u16)((r5 << 11) | (g6 << 5) | b5);
            tex4444opaque[i] = (u16)(0xF000 | (r5 >> 1 << 8) | ((g6 >> 2) << 4) | (b5 >> 1));
            tex4444half[i] = (u16)(0x8000 | (r5 >> 1 << 8) | ((g6 >> 2) << 4) | (b5 >> 1));
        }
    }

    ZunMatrix ident;
    ident.Identity();
    ZunMatrix proj;
    proj.Identity();
    proj.m[0][0] = 2.0f / (f32)FB_W;
    proj.m[3][0] = -1.0f;
    proj.m[1][1] = -2.0f / (f32)FB_H;
    proj.m[3][1] = 1.0f;
    proj.m[2][2] = 0.0f;
    proj.m[3][2] = -1.0f;

    this->SetTransformMatrix(MATRIX_MODEL, ident);
    this->SetTransformMatrix(MATRIX_VIEW, ident);
    this->SetTransformMatrix(MATRIX_PROJECTION, proj);
    this->SetViewport(0, 0, FB_W, FB_H);
    this->SetDepthRange(0.0f, 1.0f);
    this->SetDepthFunc(DEPTH_FUNC_LEQUAL);
    this->SetDepthMask(0);
    this->SetClearDepth(0.0f);
    this->SetColorOp(COMPONENT_RGB, COLOR_OP_MODULATE);
    this->SetColorOp(COMPONENT_ALPHA, COLOR_OP_MODULATE);
    this->SetTextureFactor(0xFFFFFFFF);
    this->SetBlendMode(BLEND_INV_SRC_ALPHA);
    this->Enable(CAPS_BLEND);
    this->Enable(CAPS_DEPTH_TEST);
    this->ToggleVertexAttribute(VERTEX_ATTR_TEX_COORD, true);
    this->ToggleVertexAttribute(VERTEX_ATTR_DIFFUSE, true);
    this->SetAttributePointer(VERTEX_ARRAY_POSITION, sizeof(BenchVertex), vb);
    this->SetAttributePointer(VERTEX_ARRAY_TEX_COORD, sizeof(BenchVertex), &vb[0].u);
    this->SetAttributePointer(VERTEX_ARRAY_DIFFUSE, sizeof(BenchVertex), &vb[0].r);

    /* 565 transparent-copy loop */
    this->BindTexture(this->CreateTexture());
    this->SetTextureImage((u32)texW, (u32)texH, PIXEL_RGB, PIXEL_UNSIGNED_SHORT_5_6_5, tex565);
    u32 t0 = nsp_millis();
    this->Draw(PRIM_TRIANGLE_STRIP, 0, 4);
    u32 t1 = nsp_millis();
    nsp_log("[dbd] 565copy %u ms px=%u fast=%u\n", (unsigned)(t1 - t0), (unsigned)this->pixelsRasterized,
            (unsigned)this->pixelsFast);

    /* 4444 opaque (table expand) */
    this->BindTexture(this->CreateTexture());
    this->SetTextureImage((u32)texW, (u32)texH, PIXEL_RGBA, PIXEL_UNSIGNED_SHORT_4_4_4_4, tex4444opaque);
    t0 = nsp_millis();
    this->Draw(PRIM_TRIANGLE_STRIP, 0, 4);
    t1 = nsp_millis();
    nsp_log("[dbd] 4444opaque %u ms px=%u fast=%u\n", (unsigned)(t1 - t0), (unsigned)this->pixelsRasterized,
            (unsigned)this->pixelsFast);

    /* 4444 half alpha (blend) */
    this->BindTexture(this->CreateTexture());
    this->SetTextureImage((u32)texW, (u32)texH, PIXEL_RGBA, PIXEL_UNSIGNED_SHORT_4_4_4_4, tex4444half);
    t0 = nsp_millis();
    this->Draw(PRIM_TRIANGLE_STRIP, 0, 4);
    t1 = nsp_millis();
    nsp_log("[dbd] 4444blend %u ms px=%u fast=%u\n", (unsigned)(t1 - t0), (unsigned)this->pixelsRasterized,
            (unsigned)this->pixelsFast);

    /* ---- per-triangle overhead probe ----
     * The 160x120 build rasterises only ~34k pixels per frame, yet draw still
     * costs ~137 ms -- so the cost is per triangle, not per pixel. 1020
     * degenerate triangles (zero area: the rasteriser bails out right after the
     * vertex transform) isolate the transform from the raster work. */
    {
        const i32 tris = 1020;
        BenchVertex *vbuf = (BenchVertex *)malloc((size_t)tris * 3 * sizeof(BenchVertex));
        if (vbuf != NULL)
        {
            for (i32 t = 0; t < tris; t++)
            {
                for (i32 k = 0; k < 3; k++)
                {
                    BenchVertex *b = &vbuf[t * 3 + k];
                    b->x = 40.0f;
                    b->y = 40.0f;
                    b->z = 0.0f;
                    b->w = 1.0f;
                    b->u = 0.0f;
                    b->v = 0.0f;
                    b->r = 255;
                    b->g = 255;
                    b->b = 255;
                    b->a = 255;
                }
            }
            this->BindTexture(this->CreateTexture());
            this->SetTextureImage((u32)texW, (u32)texH, PIXEL_RGB, PIXEL_UNSIGNED_SHORT_5_6_5, tex565);
            this->SetAttributePointer(VERTEX_ARRAY_POSITION, sizeof(BenchVertex), vbuf);
            this->SetAttributePointer(VERTEX_ARRAY_TEX_COORD, sizeof(BenchVertex), &vbuf[0].u);
            this->SetAttributePointer(VERTEX_ARRAY_DIFFUSE, sizeof(BenchVertex), &vbuf[0].r);

            this->pixelsRasterized = 0;
            const u32 d0 = nsp_millis();
            this->Draw(PRIM_TRIANGLES, 0, tris * 3);
            const u32 d1 = nsp_millis();
            nsp_log("[dbd2] 1020 degenerate tris %u ms px=%u\n", (unsigned)(d1 - d0),
                    (unsigned)this->pixelsRasterized);

            /* same triangle count, each covering ~4x4 pixels */
            for (i32 t = 0; t < tris; t++)
            {
                const f32 bx = (f32)((t % 40) * 4);
                const f32 by = (f32)((t / 40) * 4);
                const f32 cx[3] = {bx, bx + 4.0f, bx};
                const f32 cy[3] = {by, by, by + 4.0f};
                const f32 cu[3] = {0.0f, 1.0f, 0.0f};
                const f32 cv[3] = {0.0f, 0.0f, 1.0f};
                for (i32 k = 0; k < 3; k++)
                {
                    BenchVertex *b = &vbuf[t * 3 + k];
                    b->x = cx[k];
                    b->y = cy[k];
                    b->z = 0.0f;
                    b->w = 1.0f;
                    b->u = cu[k];
                    b->v = cv[k];
                    b->r = 255;
                    b->g = 255;
                    b->b = 255;
                    b->a = 255;
                }
            }
            this->pixelsRasterized = 0;
            const u32 e0 = nsp_millis();
            this->Draw(PRIM_TRIANGLES, 0, tris * 3);
            const u32 e1 = nsp_millis();
            nsp_log("[dbd2] 1020 tiny4x4 tris %u ms px=%u\n", (unsigned)(e1 - e0),
                    (unsigned)this->pixelsRasterized);
            free(vbuf);
        }
    }

    free(tex565);
    free(tex4444opaque);
    free(tex4444half);

    /* Clear() dominates the transition frames in the device log, so time one of
     * each kind in isolation instead of trusting the per-frame accumulator. */
    {
        const u32 c0 = nsp_millis();
        this->Clear(CLEAR_COLOR_BUFFER);
        const u32 c1 = nsp_millis();
        this->Clear(CLEAR_DEPTH_BUFFER);
        const u32 c2 = nsp_millis();
        this->Clear(CLEAR_COLOR_BUFFER | CLEAR_DEPTH_BUFFER);
        const u32 c3 = nsp_millis();
        nsp_log("[dbd4] clear col %u ms / dep %u ms / both %u ms (fb=%dx%d)\n", (unsigned)(c1 - c0),
                (unsigned)(c2 - c1), (unsigned)(c3 - c2), (int)FB_W, (int)FB_H);
    }
    this->pixelsRasterized = 0;
    this->pixelsFast = 0;
    this->drawCalls = 0;
    this->Clear(CLEAR_COLOR_BUFFER | CLEAR_DEPTH_BUFFER);
}

void NspireGfx::SwapBuffers()
{
    /* The 640-wide scene reaches x = 319.5 after the half scale projection, so
     * every span stops at column 318 and column 319 keeps whatever the clear
     * colour was: a one pixel stripe down the right edge of the screen.
     * Replicate the last drawn column into it. */
    if (this->framebuffer != NULL)
    {
        for (i32 y = 0; y < FB_H; y++)
        {
            this->framebuffer[(size_t)(FB_W - 1) * FB_H + (size_t)y] =
                this->framebuffer[(size_t)(FB_W - 2) * FB_H + (size_t)y];
        }
    }

    static bool s_benchDone = false;
    if (!s_benchDone)
    {
        s_benchDone = true;
        this->SelfBench();
#if !defined(_TINSPIRE)
        /* Host-only probe: the game itself reacts to where its allocations
         * land, so this lets a build be compared against itself with a
         * different heap shape. */
        const char *shift = getenv("NSP_HEAP_SHIFT");
        if (shift != NULL)
        {
            const size_t n = (size_t)atol(shift);
            void *p = malloc(n);
            if (p != NULL)
            {
                free(p);
            }
        }
#endif
    }

    /* The per-frame statistics are handed to the presenter (the platform layer
     * logs them as a heartbeat) and then reset for the next frame. */
    /* PS1-style "no redraw for a static screen": if every draw call of this
     * frame did bit-identical work to the previous frame, the framebuffer is
     * unchanged, so the LCD already shows it and the blit can be skipped. */
    {
        u32 k = 0;
        const u32 n = (g_NspireCurSigN < g_NspirePrevSigN) ? g_NspireCurSigN : g_NspirePrevSigN;
        while (k < n && g_NspireCurSig[k] == g_NspirePrevSig[k])
        {
            k++;
        }
        g_NspirePrefixLen = k;
        g_NspireSkipPresent = (g_NspireCurSigN > 0 && g_NspireCurSigN == g_NspirePrevSigN &&
                               k == g_NspireCurSigN)
                                  ? 1
                                  : 0;

        /* Composite cache bookkeeping: keep the cached image only while it
         * still covers the whole stable prefix, otherwise schedule a fresh
         * snapshot for the next frame. */
        if (NspBgCacheEnabled())
        {
            if (s_compValid)
            {
                if (k < s_compP)
                {
                    s_compValid = 0;
                    s_prepP = (k >= 2) ? k : 0;
                }
            }
            else if (k >= 2)
            {
                s_prepP = k;
            }
        }
        /* Static suffix detection: longest trailing run of draw calls that
         * repeats once the texture matrix is ignored (a spinning logo still
         * counts as static).  Its pixels are baked so later frames can just
         * copy them back. */
        if (NspSufEnabled())
        {
            s_sufSkipping = 0;
            const u32 curN = g_NspireCurSigN;
            const u32 prevN = g_NspirePrevSigN;
            u32 t = 0;
            if (curN > 0 && curN == prevN)
            {
                while (t < curN && t < NSP_SUF_MAX &&
                       g_NspireCurSigR[curN - 1 - t] == g_NspirePrevSigR[prevN - 1 - t])
                {
                    t++;
                }
            }
            if (getenv("NSP_SUFDBG") != NULL)
            {
                fprintf(stderr, "[sufdbg] cur=%u prev=%u t=%u lastbox=%u,%u,%u,%u\n", (unsigned)curN,
                        (unsigned)prevN, (unsigned)t, g_NspireCurBox[curN ? curN - 1 : 0][0],
                        g_NspireCurBox[curN ? curN - 1 : 0][1], g_NspireCurBox[curN ? curN - 1 : 0][2],
                        g_NspireCurBox[curN ? curN - 1 : 0][3]);
            }
            u32 okN = 0;
            i32 mnR = 0x7FFFFFFF;
            i32 mxR = -1;
            i32 mnC = 0x7FFFFFFF;
            i32 mxC = -1;
            for (u32 i = 0; i < t; i++)
            {
                const u32 ci = curN - 1 - i;
                const u32 *b = g_NspireCurRealBox[ci];
                if (b[0] == 0xFFFFFFFFu || b[1] == 0xFFFFFFFFu)
                {
                    /* Draws that painted nothing never record a box; they cost
                     * nothing to include and nothing to skip. */
                    okN = i + 1;
                    continue;
                }
                const i32 w = (i32)b[1] - (i32)b[0] + 1;
                const i32 hh = (i32)b[3] - (i32)b[2] + 1;
                if (w <= 0 || hh <= 0)
                {
                    break;
                }
                if (getenv("NSP_SUFDBG") != NULL)
                {
                    fprintf(stderr, "[sufbox] ci=%u box=%u,%u,%u,%u opaque=%u\n", (unsigned)ci,
                            b[0], b[1], b[2], b[3], (unsigned)g_NspireCurOpaque[ci]);
                }
                /* Grow the union one call at a time and stop before it gets
                 * big: a full-screen quad that only paints a few thousand
                 * pixels would otherwise drag the whole screen in. */
                i32 nR0 = ((i32)b[0] < mnR) ? (i32)b[0] : mnR;
                i32 nR1 = ((i32)b[1] > mxR) ? (i32)b[1] : mxR;
                i32 nC0 = ((i32)b[2] < mnC) ? (i32)b[2] : mnC;
                i32 nC1 = ((i32)b[3] > mxC) ? (i32)b[3] : mxC;
                if ((u32)(nR1 - nR0 + 1) * (u32)(nC1 - nC0 + 1) > 24576u)
                {
                    break;
                }
                mnR = nR0;
                mxR = nR1;
                mnC = nC0;
                mxC = nC1;
                okN = i + 1;
            }
            if (getenv("NSP_SUFDBG2") != NULL)
            {
                for (u32 q = 0; q < curN; q++)
                {
                    fprintf(stderr, "[sufall] %u box=%u,%u,%u,%u\n", (unsigned)q, g_NspireCurBox[q][0],
                            g_NspireCurBox[q][1], g_NspireCurBox[q][2], g_NspireCurBox[q][3]);
                }
            }
            if (getenv("NSP_SUFDBG") != NULL)
            {
                fprintf(stderr, "[sufsum] okN=%u mn=%d,%d mx=%d,%d\n", (unsigned)okN, (int)mnR, (int)mnC,
                        (int)mxR, (int)mxC);
            }
            if (okN > 0 && mxR >= mnR && mxC >= mnC)
            {
                const u32 w = (u32)(mxR - mnR + 1);
                const u32 hh = (u32)(mxC - mnC + 1);
                if ((u32)w * hh <= 24576u)
                {
                    if (s_suf565 == NULL || (u32)w * hh > s_sufAlloc)
                    {
                        free(s_suf565);
                        s_suf565 = (u16 *)malloc((size_t)w * (size_t)hh * sizeof(u16));
                        s_sufAlloc = (s_suf565 != NULL) ? ((u32)w * hh) : 0;
                    }
                    if (s_suf565 != NULL)
                    {
                        for (u32 r = 0; r < hh; r++)
                        {
                            memcpy(s_suf565 + (size_t)r * (size_t)w,
                                   this->framebuffer + (size_t)(mnR + (i32)r) * FB_H + (size_t)mnC,
                                   (size_t)w * sizeof(u16));
                        }
                        s_sufW = w;
                        s_sufH = hh;
                        s_sufX = mnR;
                        s_sufY = mnC;
                        s_sufFirst = curN - okN;
                        s_sufCount = okN;
                        s_sufTotal = curN;
                        for (u32 i = 0; i < okN && i < NSP_SUF_MAX; i++)
                        {
                            s_sufSigR[i] = g_NspireCurSigR[s_sufFirst + i];
                        }
                        s_sufValid = 1;
                        if (getenv("NSP_SUFDBG") != NULL)
                        {
                            fprintf(stderr, "[sufbake] first=%u n=%u rect=%d,%d %ux%u\n",
                                    (unsigned)s_sufFirst, (unsigned)okN, (int)s_sufX, (int)s_sufY,
                                    (unsigned)w, (unsigned)hh);
                        }
                    }
                }
            }
        }
        s_frameHasDepth = 0;
    }

    NspirePresentFramebuffer(this->framebuffer, FB_W, FB_H);

    if (g_NspireDrawDebug)
    {
        fprintf(stderr, "[frame] draws=%u tris=%u px=%u fast=%u bgr=%u/%u pfx=%u\n", this->drawCalls,
                this->trianglesRasterized, this->pixelsRasterized, this->pixelsFast,
                (unsigned)g_NspireBgHits, (unsigned)g_NspireBgPxSaved, (unsigned)g_NspirePrefixLen);
    }

    g_NspireWhyFrame++;
    g_NspireDrawCallsLast = this->drawCalls;
    g_NspirePixelsLast = this->pixelsRasterized;
    g_NspirePixelsFastLast = this->pixelsFast;

    /* Common prefix with the previous frame: how many leading draw calls did
     * exactly the same work.  That prefix is what a static-backdrop cache can
     * replace with a single linear copy. */
    {
        g_NspireCallsLast = g_NspireCurSigN;
        for (u32 i = 0; i < g_NspireCurSigN; i++)
        {
            g_NspirePrevSig[i] = g_NspireCurSig[i];
            g_NspirePrevSigR[i] = g_NspireCurSigR[i];
        }
        g_NspirePrevSigN = g_NspireCurSigN;
        g_NspireCurSigN = 0;
    }
#if !defined(_TINSPIRE)
    {
        static const bool s_sigDebug = getenv("NSP_SIG") != NULL;
        if (s_sigDebug)
        {
            fprintf(stderr, "[pfx] f=%u calls=%u prefix=%u\n", (unsigned)g_NspireWhyFrame,
                    (unsigned)g_NspireCallsLast, (unsigned)g_NspirePrefixLen);
        }
    }
#endif

#if !defined(_TINSPIRE)
    {
        static const bool s_callDump = getenv("NSP_CALL_DUMP") != NULL;
        static const u32 s_callF0 = getenv("NSP_CALL_F0") ? (u32)atoi(getenv("NSP_CALL_F0")) : 149u;
        static const u32 s_callF1 = getenv("NSP_CALL_F1") ? (u32)atoi(getenv("NSP_CALL_F1")) : 152u;
        if (s_callDump && g_NspireWhyFrame >= s_callF0 && g_NspireWhyFrame <= s_callF1)
        {
            for (u32 i = 0; i < g_NspireCallsLast || i < g_NspirePrevSigN; i++)
            {
                fprintf(stderr, "[csg] f=%u i=%u prev=%016llX cur=%016llX\n",
                        (unsigned)g_NspireWhyFrame, (unsigned)i,
                        (unsigned long long)g_NspirePrevSig[i],
                        (unsigned long long)((i < g_NspireCallsLast) ? g_NspireCurSig[i] : 0ULL));
            }
        }
        if (s_callDump && g_NspireWhyFrame >= s_callF0 && g_NspireWhyFrame <= s_callF1)
        {
            for (i32 i = 0; i < g_NspireCallN && i < 16; i++)
            {
                fprintf(stderr, "[cst] f=%u i=%d tex=%u op=%u tf=%08X bl=%u ms=%u px=%d cnt=%d "
                                "u=%d v=%d r=%d c=%d\n",
                        (unsigned)g_NspireWhyFrame, (int)i, (unsigned)g_NspireCallSt[i][0],
                        (unsigned)g_NspireCallSt[i][1], (unsigned)g_NspireCallSt[i][2],
                        (unsigned)g_NspireCallSt[i][3], (unsigned)g_NspireCallMs[i],
                        (int)g_NspireCallPx[i], (int)g_NspireCallCount[i],
                        (int)g_NspireCallSt[i][4], (int)g_NspireCallSt[i][5],
                        (int)g_NspireCallSt[i][6], (int)g_NspireCallSt[i][7]);
            }
        }
    }
#endif

    this->drawCalls = 0;
    this->trianglesRasterized = 0;
    this->pixelsRasterized = 0;
    this->pixelsFast = 0;
    g_leanTris = g_genTris = g_whyBits = 0;
    g_NspireCallN = 0;
    g_NspireClearMs = 0;
    g_NspireDrawMs = 0;
    g_NspireClearN = 0;
    g_NspireBgHits = 0;
    g_NspireSpanPx = 0;
    g_NspireBgPxSaved = 0;
    g_NspireSufHits = 0;
    g_NspireSufPxSaved = 0;
}

/* ------------------------------------------------------------------ shared */

u16 *NspireGetFramebuffer(void)
{
    return (g_NspireGfx != NULL) ? g_NspireGfx->framebuffer : NULL;
}

void NspireReleaseCaches(void)
{
    if (s_comp565 != NULL)
    {
        free(s_comp565);
        s_comp565 = NULL;
    }
    if (s_compDep != NULL)
    {
        free(s_compDep);
        s_compDep = NULL;
    }
    s_compValid = 0;
    s_compP = 0;
    s_prepP = 0;

    if (s_suf565 != NULL)
    {
        free(s_suf565);
        s_suf565 = NULL;
        s_sufAlloc = 0;
    }
    s_sufValid = 0;
    s_sufSkipping = 0;

    if (s_tintBuf != NULL)
    {
        free(s_tintBuf);
        s_tintBuf = NULL;
        s_tintBufN = 0;
        s_tintPixels = NULL;
    }
}
