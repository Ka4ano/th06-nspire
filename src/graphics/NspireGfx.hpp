#pragma once

/* TI-Nspire CX software rasterizer backend for th06's GfxInterface.
 *
 * Display geometry: the CX CAS panel is 240x320 portrait and ndless hands us a
 * 153600-byte (240*320*2) buffer whose linear order is
 *       index = screenX * 240 + screenY
 * i.e. screenX is the "row" and screenY is the "column". The game itself is
 * 320x240 landscape, so the framebuffer here is exactly that layout and no
 * transpose pass is ever needed: the rasterizer walks scanlines along screenX
 * and writes contiguous runs along screenY.
 */

#include "GfxInterface.hpp"
#include "inttypes.hpp"

#define NSPIRE_GFX_MAX_TEXTURES 320 /* TH06 uses ~140 texture slots; leave headroom */

/* Per-frame draw call stats: a stage frame issues 60+ calls, so 32 was
 * truncating the profile before the interesting layers. */
#ifndef NSP_CALL_MAX
#define NSP_CALL_MAX 96
#endif

struct NspireGfxTexture
{
    u16 *pixels;
    i32 width;
    i32 height;
    u8 hasAlpha;
    u8 kind;     /* 0 = RGB565, 1 = ARGB4444, 2 = ARGB1555 */
    u8 srcBytes; /* bytes per source pixel of the last SetTextureImage (2 = RGB565) */
    u8 used;
    /* Alpha census of the current pixel data: 0 = mixed/unknown, 1 = every texel
     * fully opaque, 2 = every texel fully transparent. Recomputed lazily after
     * an upload, so the rasteriser can drop invisible quads and send opaque ones
     * down a two-table copy path instead of the general pixel loop. */
    u8 alphaClass;
    u8 alphaDirty;
    /* Asset that produced this texture, purely so a device log can name what a
     * draw call paints instead of showing a bare texture id. */
    char name[20];
};

struct NspireGfx : GfxInterface
{
    static GfxInterface *Init();

    ~NspireGfx();

    void SetFogRange(f32 nearPlane, f32 farPlane);
    void SetFogColor(ZunColor color);
    void ToggleVertexAttribute(u8 attr, bool enable);
    void SetAttributePointer(VertexAttributeArrays attr, std::size_t stride, void *ptr);
    void SetColorOp(TextureOpComponent component, ColorOp op);
    void SetTextureFactor(ZunColor factor);
    void SetTransformMatrix(TransformMatrix type, const ZunMatrix &matrix);

    void SetTextureFilter();

    void GetViewport(u32 *viewport);
    void GetDepthRange(f32 *depthRange);
    void SetViewport(i32 x, i32 y, i32 width, i32 height);
    void SetDepthRange(f32 nearPlane, f32 farPlane);

    void Enable(Capabilities cap);

    bool HasError();

    void SetBlendMode(BlendMode mode);
    void SetDepthMask(bool enable);
    void SetDepthFunc(DepthFunc func);

    void SetClearDepth(f32 depth);
    void SetClearColor(f32 r, f32 g, f32 b, f32 a);
    void Clear(u32 clearBits);

    GfxTextureHandle CreateTexture();
    void BindTexture(GfxTextureHandle handle);
    void DeleteTexture(GfxTextureHandle handle);
    void SetTextureImage(u32 width, u32 height, PixelFormat fmt, PixelDataType type, const void *data);
    void SetTextureSubImage(i32 xoffset, i32 yoffset, i32 width, i32 height, const void *data);

    /* Port helper: write an A4R4G4B4 sub-image straight into an existing
     * texture, keeping its alpha. TextHelper rasterises glyphs into a scratch
     * buffer and pushes them here; the generic sub-image path forces the
     * texture opaque, which turned dialogue text into a black bar. */
    void SetTextureSubImage4444(GfxTextureHandle handle, i32 xoffset, i32 yoffset, i32 width, i32 height,
                                const u16 *data);

    void ReadPixels(i32 x, i32 y, i32 width, i32 height, const void *pixels);

    void Draw(PrimitiveType type, i32 start, i32 count);
    void SwapBuffers();
    void SelfBench();

    /* --- state --- */
    u16 *framebuffer;   /* 320*240 RGB565, index = screenX*240 + screenY */
    u8 *depthBuffer;    /* same layout, 0 = farthest, 255 = nearest */

    ZunMatrix model;
    ZunMatrix view;
    ZunMatrix projection;
    ZunMatrix textureMatrix;

    i32 viewport[4];
    i32 depthNear;
    i32 depthFar;

    void *posPtr;
    std::size_t posStride;
    void *uvPtr;
    std::size_t uvStride;
    void *diffusePtr;
    std::size_t diffuseStride;
    u8 hasDiffuse;
    u8 hasUv;

    ColorOp colorOpRgb;
    ColorOp colorOpAlpha;
    ZunColor textureFactor;

    BlendMode blendMode;
    u8 blendEnabled;
    u8 depthTestEnabled;
    u8 depthMask;
    DepthFunc depthFunc;

    ZunColor clearColor;
    u8 clearDepth;
    /* Set as soon as any triangle writes depth this frame: the "LEQUAL never
     * fails" shortcut is only valid while nothing has written depth. */
    u8 depthWritten;

    NspireGfxTexture textures[NSPIRE_GFX_MAX_TEXTURES];
    GfxTextureHandle boundTexture;

    u32 drawCalls;
    u32 pixelsFast;
    /* 1 = framebuffer is our own allocation (host sim / no direct panel buffer) */
    u8 ownsFramebuffer;
    u32 pixelsRasterized;
    u32 trianglesRasterized;
};

extern NspireGfx *g_NspireGfx;

/* Colour buffer the rasterizer draws into (index = x*240 + y), or NULL. */
u16 *NspireGetFramebuffer(void);
/* Set when the whole frame is identical to the previous one: the presenter
 * may skip the blit. */
extern u32 g_NspireSkipPresent;

/* Free the per-frame caches (static composite snapshot, pre-tinted layer).
 * Called from the shutdown path so a force-quit leaves no heap behind. */
void NspireReleaseCaches(void);

/* per-frame cost breakdown in milliseconds (whole ms, sampled via nsp_millis) */
extern u32 g_NspireClearMs;
extern u32 g_NspireDrawMs;
