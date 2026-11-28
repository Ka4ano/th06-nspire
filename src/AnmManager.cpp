#include "AnmManager.hpp"

#include <cstdarg>
#include "FileSystem.hpp"
#include "GameErrorContext.hpp"
#include "Rng.hpp"
#include "Supervisor.hpp"
#include "TextHelper.hpp"
#include "ZunMath.hpp"
#include "i18n.hpp"
#include "platform/nsp_platform.h"
#include "utils.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include <SDL2/SDL_image.h>
#include <SDL2/SDL_rwops.h>

/* Defined by the software rasterizer: names the texture the next upload creates. */
extern const char *g_NspireTexNameHint;
#include <SDL2/SDL_surface.h>

static VertexTex1Xyzrhw g_PrimitivesToDrawVertexBuf[4];
static VertexTex1DiffuseXyzrhw g_PrimitivesToDrawNoVertexBuf[4];
static VertexTex1DiffuseXyz g_PrimitivesToDrawUnknown[4];
AnmManager *g_AnmManager;

static const SDL_PixelFormatEnum g_TextureFormatSDLMapping[6] = {SDL_PIXELFORMAT_UNKNOWN,  SDL_PIXELFORMAT_RGBA32,
                                                                 SDL_PIXELFORMAT_RGBA5551, SDL_PIXELFORMAT_RGB565,
                                                                 SDL_PIXELFORMAT_RGB24,    SDL_PIXELFORMAT_RGBA4444};

static const PixelFormat g_TextureFormatTypeGfxMapping[6] = {
    static_cast<PixelFormat>(0), PIXEL_RGBA, PIXEL_RGBA, PIXEL_RGB, PIXEL_RGB, PIXEL_RGBA};

static const PixelDataType g_TextureFormatTypeMapping[6] = {static_cast<PixelDataType>(0), // ugh
                                                            PIXEL_UNSIGNED_BYTE,           PIXEL_UNSIGNED_SHORT_5_5_5_1,
                                                            PIXEL_UNSIGNED_SHORT_5_6_5,    PIXEL_UNSIGNED_BYTE,
                                                            PIXEL_UNSIGNED_SHORT_4_4_4_4};

static const u8 g_TextureFormatBytesPerPixel[6] = {0, 4, 2, 2, 3, 2};

static u32 s_surfaceFallbackLogged;

/* --- Nspire: no SDL_image yet -------------------------------------------------
 * Until the offline texture pack (PNG -> raw 565/4444 at runtime resolution) is
 * installed, every ANM texture becomes a recognizable placeholder so the
 * engine, the rasterizer and the present path can be validated on hardware. */
static SDL_Surface *NspireMakePlaceholderSurface(i32 width, i32 height, SDL_PixelFormatEnum format)
{
    static u32 s_placeholderCounter;

    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, (Uint32)format);
    if (surface == NULL)
    {
        return NULL;
    }

    u32 idx = s_placeholderCounter++;
    u8 r = (u8)(64 + ((idx * 67) % 160));
    u8 g = (u8)(64 + ((idx * 131) % 160));
    u8 b = (u8)(64 + ((idx * 193) % 160));

    if (surface->format->BytesPerPixel == 2)
    {
        for (i32 y = 0; y < height; y++)
        {
            u16 *row = (u16 *)((u8 *)surface->pixels + (size_t)y * surface->pitch);
            for (i32 x = 0; x < width; x++)
            {
                bool checker = (((x >> 3) + (y >> 3)) & 1) != 0;
                u8 rr = checker ? r : (u8)(r / 3);
                u8 gg = checker ? g : (u8)(g / 3);
                u8 bb = checker ? b : (u8)(b / 3);
                u16 px;
                if (format == SDL_PIXELFORMAT_RGB565)
                {
                    px = (u16)(((rr >> 3) << 11) | ((gg >> 2) << 5) | (bb >> 3));
                }
                else
                {
                    px = (u16)(0xF000 | ((rr >> 4) << 8) | ((gg >> 4) << 4) | (bb >> 4));
                }
                row[x] = px;
            }
        }
    }
    else
    {
        i32 bpp = surface->format->BytesPerPixel;
        for (i32 y = 0; y < height; y++)
        {
            for (i32 x = 0; x < width; x++)
            {
                bool checker = (((x >> 3) + (y >> 3)) & 1) != 0;
                u8 *px = (u8 *)surface->pixels + (size_t)y * surface->pitch + (size_t)x * bpp;
                px[0] = checker ? r : (u8)(r / 3);
                px[1] = checker ? g : (u8)(g / 3);
                px[2] = checker ? b : (u8)(b / 3);
                if (bpp == 4)
                {
                    px[3] = 0xFF;
                }
            }
        }
    }

    return surface;
}

void AnmManager::CreateTextureObject()
{
    this->currentTextureHandle = g_GfxBackend->CreateTexture();
    g_GfxBackend->BindTexture(this->currentTextureHandle);

    g_GfxBackend->SetTextureFilter();
}

/* Pre-processed asset produced by tools/prep_assets.py:
 *   'N','S','R','X', u16 width, u16 height, u8 format, u8 pad[3], pixels
 * with format 0 = RGB565 and 1 = ARGB4444, both little endian, row major.
 * Building a surface out of one is a per-row memcpy, so the device no longer
 * runs a JPEG/PNG decode or a 2x downscale for the big paintings. */
static SDL_Surface *NspireLoadRawSurface(const u8 *data, u32 size, SDL_PixelFormatEnum format)
{
    if (data == NULL || size < 12u)
    {
        return NULL;
    }
    if (data[0] != 'N' || data[1] != 'S' || data[2] != 'R' || data[3] != 'X')
    {
        return NULL;
    }

    const u32 w = (u32)data[4] | ((u32)data[5] << 8);
    const u32 h = (u32)data[6] | ((u32)data[7] << 8);
    const u32 fmt = (u32)data[8];
    if (w == 0 || h == 0 || w > 4096u || h > 4096u)
    {
        return NULL;
    }
    if ((size_t)size < 12u + (size_t)w * (size_t)h * 2u)
    {
        return NULL;
    }

    const SDL_PixelFormatEnum srcFormat =
        (fmt == 1u) ? SDL_PIXELFORMAT_ARGB4444 : SDL_PIXELFORMAT_RGB565;
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormat(0, (i32)w, (i32)h, 16, srcFormat);
    if (surf == NULL)
    {
        return NULL;
    }

    SDL_LockSurface(surf);
    for (u32 y = 0; y < h; y++)
    {
        std::memcpy((u8 *)surf->pixels + (size_t)y * surf->pitch, data + 12u + (size_t)y * w * 2u,
                    (size_t)w * 2u);
    }
    SDL_UnlockSurface(surf);

    if (format != srcFormat)
    {
        SDL_Surface *conv = SDL_ConvertSurfaceFormat(surf, format, 0);
        SDL_FreeSurface(surf);
        return conv;
    }
    return surf;
}

SDL_Surface *AnmManager::LoadToSurfaceWithFormat(const char *filename, SDL_PixelFormatEnum format, u8 **fileData)
{
    u8 *data;
    SDL_Surface *imageSrcSurface;
    SDL_Surface *imageTargetSurface;
    SDL_RWops *rwData;

    data = FileSystem::OpenPath(filename, 0);

    if (data == NULL)
    {
        return NULL;
    }

    imageTargetSurface = NspireLoadRawSurface(data, g_LastFileSize, format);
    if (imageTargetSurface != NULL)
    {
        if (fileData != NULL)
        {
            *fileData = data;
        }
        else
        {
            std::free(data);
        }
        return imageTargetSurface;
    }

    rwData = SDL_RWFromConstMem(data, g_LastFileSize);

    if (rwData == NULL)
    {
        std::free(data);
        return NULL;
    }

    imageSrcSurface = IMG_Load_RW(rwData, 1);

    if (imageSrcSurface == NULL)
    {
        std::free(data);
        return NULL;
    }

    imageTargetSurface = SDL_ConvertSurfaceFormat(imageSrcSurface, format, 0);

    SDL_FreeSurface(imageSrcSurface);

    if (imageTargetSurface != NULL && fileData != NULL)
    {
        *fileData = data;
    }
    else
    {
        std::free(data);
    }

    return imageTargetSurface;
}

u8 *AnmManager::ExtractSurfacePixels(SDL_Surface *src, u8 pixelDepth)
{
    SDL_LockSurface(src);

    const i32 dstPitch = src->w * pixelDepth;
    const i32 srcPitch = src->pitch;

    u8 *pixelData = new u8[dstPitch * src->h];
    u8 *dstPtr = pixelData;
    const u8 *srcPtr = (u8 *)src->pixels;

    for (int i = 0; i < src->h; i++)
    {
        std::memcpy(dstPtr, srcPtr, dstPitch);
        dstPtr += dstPitch;
        srcPtr += srcPitch;
    }

    SDL_UnlockSurface(src);

    return pixelData;
}

void AnmManager::FlipSurface(SDL_Surface *surface)
{
    u8 *copyBuf;
    u8 *highPtr;
    u32 lowIndex;

    if (surface->h < 2)
    {
        return;
    }

    SDL_LockSurface(surface);

    copyBuf = new u8[surface->h / 2 * surface->pitch];

    lowIndex = 0;
    highPtr = ((u8 *)surface->pixels) + (surface->h - 1) * surface->pitch;

    std::memcpy(copyBuf, surface->pixels, surface->h / 2 * surface->pitch);

    for (int i = 0; i < surface->h / 2; i++)
    {
        std::memcpy(((u8 *)surface->pixels) + lowIndex, highPtr, surface->pitch);
        std::memcpy(highPtr, copyBuf + lowIndex, surface->pitch);

        lowIndex += surface->pitch;
        highPtr -= surface->pitch;
    }

    SDL_UnlockSurface(surface);

    delete[] copyBuf;
}

void AnmManager::ReleaseSurfaces(void)
{
    for (i32 idx = 0; idx < ARRAY_SIZE_SIGNED(this->surfaces); idx++)
    {
        if (this->surfaces[idx] != NULL)
        {
            SDL_FreeSurface(this->surfaces[idx]);
            this->surfaces[idx] = NULL;
        }
    }
}

void AnmManager::TakeScreenshotIfRequested()
{
    if (this->screenshotTextureId >= 0)
    {
        this->TakeScreenshot(this->screenshotTextureId, this->screenshotLeft, this->screenshotTop,
                             this->screenshotWidth, this->screenshotHeight);
        this->screenshotTextureId = -1;
    }
    return;
}

AnmManager::~AnmManager()
{
    if (this->dummyTextureHandle != 0)
    {
        g_GfxBackend->DeleteTexture(this->dummyTextureHandle);
        this->dummyTextureHandle = 0;
    }

    IMG_Quit();
}

// void AnmManager::ReleaseVertexBuffer()
// {
//     if (this->vertexBuffer != NULL)
//     {
//         this->vertexBuffer->Release();
//         this->vertexBuffer = NULL;
//     }
// }

AnmManager::AnmManager()
{
    IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG);

    this->maybeLoadedSpriteCount = 0;

    std::memset(this, 0, sizeof(AnmManager));
    ClearVertexBuffer();

    for (i32 spriteIndex = 0; spriteIndex < ARRAY_SIZE_SIGNED(this->sprites); spriteIndex++)
    {
        this->sprites[spriteIndex].sourceFileIndex = -1;
    }

    g_PrimitivesToDrawVertexBuf[3].position.w = 1.0;
    g_PrimitivesToDrawVertexBuf[2].position.w = g_PrimitivesToDrawVertexBuf[3].position.w;
    g_PrimitivesToDrawVertexBuf[1].position.w = g_PrimitivesToDrawVertexBuf[2].position.w;
    g_PrimitivesToDrawVertexBuf[0].position.w = g_PrimitivesToDrawVertexBuf[1].position.w;
    g_PrimitivesToDrawVertexBuf[0].textureUV.x = 0.0;
    g_PrimitivesToDrawVertexBuf[0].textureUV.y = 0.0;
    g_PrimitivesToDrawVertexBuf[1].textureUV.x = 1.0;
    g_PrimitivesToDrawVertexBuf[1].textureUV.y = 0.0;
    g_PrimitivesToDrawVertexBuf[2].textureUV.x = 0.0;
    g_PrimitivesToDrawVertexBuf[2].textureUV.y = 1.0;
    g_PrimitivesToDrawVertexBuf[3].textureUV.x = 1.0;
    g_PrimitivesToDrawVertexBuf[3].textureUV.y = 1.0;

    g_PrimitivesToDrawNoVertexBuf[3].position.w = 1.0;
    g_PrimitivesToDrawNoVertexBuf[2].position.w = g_PrimitivesToDrawNoVertexBuf[3].position.w;
    g_PrimitivesToDrawNoVertexBuf[1].position.w = g_PrimitivesToDrawNoVertexBuf[2].position.w;
    g_PrimitivesToDrawNoVertexBuf[0].position.w = g_PrimitivesToDrawNoVertexBuf[1].position.w;
    g_PrimitivesToDrawNoVertexBuf[0].textureUV.x = 0.0;
    g_PrimitivesToDrawNoVertexBuf[0].textureUV.y = 0.0;
    g_PrimitivesToDrawNoVertexBuf[1].textureUV.x = 1.0;
    g_PrimitivesToDrawNoVertexBuf[1].textureUV.y = 0.0;
    g_PrimitivesToDrawNoVertexBuf[2].textureUV.x = 0.0;
    g_PrimitivesToDrawNoVertexBuf[2].textureUV.y = 1.0;
    g_PrimitivesToDrawNoVertexBuf[3].textureUV.x = 1.0;
    g_PrimitivesToDrawNoVertexBuf[3].textureUV.y = 1.0;

    //    this->vertexBuffer = NULL;
    this->currentBlendMode = 0;
    this->screenshotTextureId = -1;
    this->projectionMode = PROJECTION_MODE_PERSPECTIVE;

    this->dirtyFlags = 0;

    for (u32 i = 0; i < ARRAY_SIZE_SIGNED(this->transformMatrices); i++)
    {
        transformMatrices[i].Identity();
        dirtyTransformMatrices[i].Identity();
    }
}

void AnmManager::SetupVertexBuffer()
{
    this->vertexBufferContents[2].position.x = -128;
    this->vertexBufferContents[0].position.x = -128;
    this->vertexBufferContents[3].position.x = 128;
    this->vertexBufferContents[1].position.x = 128;

    this->vertexBufferContents[1].position.y = -128;
    this->vertexBufferContents[0].position.y = -128;
    this->vertexBufferContents[3].position.y = 128;
    this->vertexBufferContents[2].position.y = 128;

    this->vertexBufferContents[3].position.z = 0;
    this->vertexBufferContents[2].position.z = 0;
    this->vertexBufferContents[1].position.z = 0;
    this->vertexBufferContents[0].position.z = 0;

    this->vertexBufferContents[2].textureUV.x = 0;
    this->vertexBufferContents[0].textureUV.x = 0;
    this->vertexBufferContents[3].textureUV.x = 1;
    this->vertexBufferContents[1].textureUV.x = 1;
    this->vertexBufferContents[1].textureUV.y = 0;
    this->vertexBufferContents[0].textureUV.y = 0;
    this->vertexBufferContents[3].textureUV.y = 1;
    this->vertexBufferContents[2].textureUV.y = 1;

    g_PrimitivesToDrawUnknown[0].position = this->vertexBufferContents[0].position;
    g_PrimitivesToDrawUnknown[1].position = this->vertexBufferContents[1].position;
    g_PrimitivesToDrawUnknown[2].position = this->vertexBufferContents[2].position;
    g_PrimitivesToDrawUnknown[3].position = this->vertexBufferContents[3].position;

    g_PrimitivesToDrawUnknown[0].textureUV.x = this->vertexBufferContents[0].textureUV.x;
    g_PrimitivesToDrawUnknown[0].textureUV.y = this->vertexBufferContents[0].textureUV.y;
    g_PrimitivesToDrawUnknown[1].textureUV.x = this->vertexBufferContents[1].textureUV.x;
    g_PrimitivesToDrawUnknown[1].textureUV.y = this->vertexBufferContents[1].textureUV.y;
    g_PrimitivesToDrawUnknown[2].textureUV.x = this->vertexBufferContents[2].textureUV.x;
    g_PrimitivesToDrawUnknown[2].textureUV.y = this->vertexBufferContents[2].textureUV.y;
    g_PrimitivesToDrawUnknown[3].textureUV.x = this->vertexBufferContents[3].textureUV.x;
    g_PrimitivesToDrawUnknown[3].textureUV.y = this->vertexBufferContents[3].textureUV.y;

    //    RenderVertexInfo *buffer;

    if (((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF) & 1) == 0)
    {
        //        g_Supervisor.d3dDevice->CreateVertexBuffer(sizeof(this->vertexBufferContents), 0, D3DFVF_TEX1 |
        //        D3DFVF_XYZ,
        //                                                   D3DPOOL_MANAGED, &this->vertexBuffer);
        //
        //        this->vertexBuffer->Lock(0, 0, (BYTE **)&buffer, 0);
        //        memcpy(buffer, this->vertexBufferContents, sizeof(this->vertexBufferContents));
        //        this->vertexBuffer->Unlock();
        //
        //        g_Supervisor.d3dDevice->SetStreamSource(0, g_AnmManager->vertexBuffer, sizeof(RenderVertexInfo));
        this->SetAttributePointer(VERTEX_ARRAY_POSITION, sizeof(*vertexBufferContents),
                                  &this->vertexBufferContents[0].position);
        this->SetAttributePointer(VERTEX_ARRAY_TEX_COORD, sizeof(*vertexBufferContents),
                                  &this->vertexBufferContents[0].textureUV);
    }
}


/* Nspire: the generic PixelFormat/PixelDataType pair in GfxInterface cannot express
 * "the bytes I already have", so pick the pair that matches g_TextureFormatBytesPerPixel.
 * Our SDL shim converts to the same in-memory layouts (565, ARGB4444, ARGB1555, RGBA8). */
static void NspireUploadTexture(i32 textureFormat, u32 width, u32 height, const void *data)
{
    PixelFormat fmt = PIXEL_RGBA;
    PixelDataType type = PIXEL_UNSIGNED_BYTE;
    const int bpp = g_TextureFormatBytesPerPixel[textureFormat];

    if (bpp == 3)
    {
        fmt = PIXEL_RGB;
    }
    else if (bpp == 2)
    {
        if (textureFormat == TEX_FMT_R5G6B5)
        {
            fmt = PIXEL_RGB;
            type = PIXEL_UNSIGNED_SHORT_5_6_5;
        }
        else if (textureFormat == TEX_FMT_A1R5G5B5)
        {
            type = PIXEL_UNSIGNED_SHORT_5_5_5_1;
        }
        else
        {
            type = PIXEL_UNSIGNED_SHORT_4_4_4_4;
        }
    }

    g_GfxBackend->SetTextureImage(width, height, fmt, type, data);
}

ZunResult AnmManager::LoadTexture(i32 textureIdx, const char *textureName, i32 textureFormat, ZunColor colorKey)
{
    u8 *rawTextureData;
    SDL_Surface *textureSurface;

    ReleaseTexture(textureIdx);

    if (((g_Supervisor.cfg.opts >> GCOS_FORCE_16BIT_COLOR_MODE) & 1) != 0)
    {
        if (g_TextureFormatSDLMapping[textureFormat] == SDL_PIXELFORMAT_RGBA32 ||
            g_TextureFormatSDLMapping[textureFormat] == SDL_PIXELFORMAT_UNKNOWN)
        {
            textureFormat = TEX_FMT_A4R4G4B4;
        }
        else if (g_TextureFormatSDLMapping[textureFormat] == SDL_PIXELFORMAT_RGB24)
        {
            textureFormat = TEX_FMT_R5G6B5;
        }
    }

    textureSurface = LoadToSurfaceWithFormat(textureName, g_TextureFormatSDLMapping[textureFormat],
                                             (u8 **)&this->textures[textureIdx].fileData);

    // Hideous hack to account for ANM entries that report a different texture size than the actual size
    const AnmRawEntry *entry = this->anmFiles[textureIdx];

    if (textureSurface == NULL)
    {
        /* Nspire: the decoder for the real PNG data is not in place yet. */
        textureSurface = NspireMakePlaceholderSurface(entry->width, entry->height,
                                                      g_TextureFormatSDLMapping[textureFormat]);
        if (textureSurface == NULL)
        {
            return ZUN_ERROR;
        }
    }
    else if (textureSurface->w != entry->width || textureSurface->h != entry->height)
    {
        SDL_Surface *textureSurface2 = SDL_CreateRGBSurfaceWithFormat(0, entry->width, entry->height,
                                                                      g_TextureFormatBytesPerPixel[textureFormat] * 8,
                                                                      g_TextureFormatSDLMapping[textureFormat]);
        SDL_Rect srcRect = {0, 0, textureSurface->w, textureSurface->h};
        SDL_Rect dstRect = {0, 0, entry->width, entry->height};
        SDL_BlitScaled(textureSurface, &srcRect, textureSurface2, &dstRect);
        SDL_FreeSurface(textureSurface);
        textureSurface = textureSurface2;
    }

    CreateTextureObject();

    // Clear any errors that might be pending
    while (g_GfxBackend->HasError())
    {
    }

    rawTextureData = ExtractSurfacePixels(textureSurface, g_TextureFormatBytesPerPixel[textureFormat]);

    this->textures[textureIdx].handle = this->currentTextureHandle;
    this->textures[textureIdx].textureData = rawTextureData;
    this->textures[textureIdx].width = textureSurface->w;
    this->textures[textureIdx].height = textureSurface->h;
    this->textures[textureIdx].format = textureFormat;

    // Note that the original D3DX call here used D3DX_FILTER_NONE | D3DX_FILTER_POINT for the filter args, which is
    // illegal I'm not sure what filtering mode that ends up using in practice MIP filtering used D3DX_FILTER_BOX Both
    // of those should be globally disabled for the texture unit anyway This also drops colorKey (an equivalent doesn't
    // exist in OpenGL). I'm not sure its use ever matters anyway

    // g_glFuncTable.glTexImage2D(GL_TEXTURE_2D, 0, g_TextureFormatTypeGfxMapping[textureFormat], textureSurface->w,
    //                            textureSurface->h, 0, g_TextureFormatTypeGfxMapping[textureFormat],
    //                            g_TextureFormatTypeMapping[textureFormat], rawTextureData);
    /* Diagnostics only: lets the rasteriser tag the texture with the asset it
     * came from, so a device log can name what a draw call paints. */
    g_NspireTexNameHint = textureName;
    NspireUploadTexture(textureFormat, textureSurface->w, textureSurface->h, rawTextureData);
    g_NspireTexNameHint = NULL;

    SDL_FreeSurface(textureSurface);

    if (g_GfxBackend->HasError())
    {
        ReleaseTexture(textureIdx);

        return ZUN_ERROR;
    }

    return ZUN_SUCCESS;
}

/* Nspire: read the luminance of an alpha map pixel.
 *
 * The upstream code assumed the alpha map surface was already in the same
 * packed layout as the destination texture (D3D8 A4R4G4B4 / A1R5G5B5), and
 * grabbed the top bit/nibble of the 16-bit word. Our SDL shim stores 16-bit
 * pixels as ARGB (alpha in the top bits) and our PNG decoder fills the alpha
 * map's R/G/B with the mask luminance, so the top nibble is always 15 and the
 * whole sprite ends up opaque. Read the red channel instead, honouring the
 * surface's real pixel format. */
static u8 NspAlphaMapPixel(const SDL_Surface *surface, u32 x, u32 y)
{
    const u8 *row = (const u8 *)surface->pixels + (std::size_t)surface->pitch * y;

    switch (surface->format->format)
    {
    case SDL_PIXELFORMAT_RGBA32:
    case SDL_PIXELFORMAT_ARGB8888:
    case SDL_PIXELFORMAT_RGBA8888:
    case SDL_PIXELFORMAT_BGRA8888:
        return row[x * 4 + 0];

    case SDL_PIXELFORMAT_RGB24:
    case SDL_PIXELFORMAT_BGR24:
        return row[x * 3 + 0];

    case SDL_PIXELFORMAT_ARGB4444:
    case SDL_PIXELFORMAT_RGBA4444:
    case SDL_PIXELFORMAT_ABGR4444:
    case SDL_PIXELFORMAT_BGRA4444:
    {
        const u16 v = (u16)(row[x * 2] | (row[x * 2 + 1] << 8));
        return (u8)(((v >> 8) & 0xF) * 17);
    }

    case SDL_PIXELFORMAT_ARGB1555:
    case SDL_PIXELFORMAT_RGBA5551:
    case SDL_PIXELFORMAT_ABGR1555:
    case SDL_PIXELFORMAT_BGRA5551:
    {
        const u16 v = (u16)(row[x * 2] | (row[x * 2 + 1] << 8));
        return (u8)(((v >> 10) & 0x1F) * 255 / 31);
    }

    case SDL_PIXELFORMAT_RGB565:
    case SDL_PIXELFORMAT_BGR565:
    {
        const u16 v = (u16)(row[x * 2] | (row[x * 2 + 1] << 8));
        return (u8)(((v >> 11) & 0x1F) * 255 / 31);
    }

    default:
        return 255;
    }
}

ZunResult AnmManager::LoadTextureAlphaChannel(i32 textureIdx, const char *textureName, i32 textureFormat,
                                              ZunColor colorKey)
{
    SDL_Surface *alphaSurface;
    TextureData *textureDesc;

    u8 *dstData;
    const u8 *srcData;
    u8 *dstData8;
    const u8 *srcData8;
    u16 *dstData16;
    const u16 *srcData16;
    u32 x;
    u32 y;

    textureDesc = this->textures + textureIdx;

    if (textureDesc->format != TEX_FMT_A8R8G8B8 && textureDesc->format != TEX_FMT_A4R4G4B4 &&
        textureDesc->format != TEX_FMT_A1R5G5B5)
    {
        g_GameErrorContext.Fatal(TH_ERR_ANMMANAGER_UNK_TEX_FORMAT);
        return ZUN_ERROR;
    }

    alphaSurface = LoadToSurfaceWithFormat(textureName, g_TextureFormatSDLMapping[textureFormat], NULL);

    if (alphaSurface == NULL)
    {
        /* Nspire: no alpha map until the texture decoder exists; keep the base texture opaque. */
        return ZUN_SUCCESS;
    }

    if (alphaSurface->pixels == NULL || textureDesc->textureData == NULL)
    {
        g_GameErrorContext.Log("ntouhou: alpha map unusable for '%s' (%ux%u pitch %u, dst %s)\n", textureName,
                               (unsigned)alphaSurface->w, (unsigned)alphaSurface->h, (unsigned)alphaSurface->pitch,
                               textureDesc->textureData == NULL ? "null" : "ok");
        SDL_FreeSurface(alphaSurface);
        return ZUN_SUCCESS;
    }

    SDL_LockSurface(alphaSurface);

    dstData = (u8 *)textureDesc->textureData;
    srcData = (u8 *)alphaSurface->pixels;

    // Copy the alpha map's luminance into the destination texture's alpha bits.
    {
        const u32 width = alphaSurface->w < textureDesc->width ? alphaSurface->w : textureDesc->width;
        const u32 height = alphaSurface->h < textureDesc->height ? alphaSurface->h : textureDesc->height;

        for (y = 0; y < height; y++)
        {
            for (x = 0; x < width; x++)
            {
                const u8 alpha = NspAlphaMapPixel(alphaSurface, x, y);

                switch (textureDesc->format)
                {
                case TEX_FMT_A8R8G8B8:
                    dstData[(std::size_t)y * textureDesc->width * 4 + (std::size_t)x * 4 + 3] = alpha;
                    break;

                case TEX_FMT_A1R5G5B5:
                {
                    u16 *px = (u16 *)dstData + (std::size_t)y * textureDesc->width + x;
                    *px = (u16)((*px & 0x7FFF) | (alpha >= 128 ? 0x8000 : 0));
                    break;
                }

                case TEX_FMT_A4R4G4B4:
                {
                    u16 *px = (u16 *)dstData + (std::size_t)y * textureDesc->width + x;
                    *px = (u16)((*px & 0x0FFF) | ((alpha >> 4) << 12));
                    break;
                }
                }
            }
        }
    }

    SDL_UnlockSurface(alphaSurface);
    SDL_FreeSurface(alphaSurface);

    this->SetCurrentTexture(this->textures[textureIdx].handle);
    NspireUploadTexture(textureDesc->format, textureDesc->width, textureDesc->height, textureDesc->textureData);

    return ZUN_SUCCESS;
}

ZunResult AnmManager::CreateEmptyTexture(i32 textureIdx, u32 width, u32 height, i32 textureFormat)
{
    CreateTextureObject();

    this->textures[textureIdx].handle = this->currentTextureHandle;
    this->textures[textureIdx].width = BitCeil(width);
    this->textures[textureIdx].height = BitCeil(height);
    this->textures[textureIdx].format = textureFormat;

    g_GfxBackend->SetTextureImage(textures[textureIdx].width, textures[textureIdx].height,
                                  g_TextureFormatTypeGfxMapping[textureFormat],
                                  g_TextureFormatTypeMapping[textureFormat], NULL);

    return ZUN_SUCCESS;
}

ZunResult AnmManager::LoadAnm(i32 anmIdx, const char *path, i32 spriteIdxOffset)
{
    this->ReleaseAnm(anmIdx);
    this->anmFiles[anmIdx] = (AnmRawEntry *)FileSystem::OpenPath(path, 0);

    AnmRawEntry *anm = this->anmFiles[anmIdx];

    if (anm == NULL)
    {
        g_GameErrorContext.Fatal(TH_ERR_ANMMANAGER_SPRITE_CORRUPTED, path);
        return ZUN_ERROR;
    }

    anm->textureIdx = anmIdx;

    const char *anmName = (char *)((u8 *)anm + anm->nameOffset);

    // D3D seems to treat unknown texture format as a wildcard, but SDL treats it as an error
    //   This is a hack to avoid that for now
    if (anm->format == TEX_FMT_UNKNOWN)
    {
        anm->format = TEX_FMT_A8R8G8B8;
    }

    if (*anmName == '@')
    {
        nsp_log("[anm] '%s' idx=%d empty-tex %ux%u fmt=%d\n", (const char *)path, (int)anmIdx,
                (unsigned)anm->width, (unsigned)anm->height, (int)anm->format);
        this->CreateEmptyTexture(anm->textureIdx, anm->width, anm->height, anm->format);
    }
    else if (this->LoadTexture(anm->textureIdx, anmName, anm->format, anm->colorKey) != ZUN_SUCCESS)
    {
        g_GameErrorContext.Fatal(TH_ERR_ANMMANAGER_TEXTURE_CORRUPTED, anmName);
        return ZUN_ERROR;
    }

    if (anm->alphaNameOffset != 0)
    {
        anmName = (char *)((u8 *)anm + anm->alphaNameOffset);
        if (this->LoadTextureAlphaChannel(anm->textureIdx, anmName, anm->format, anm->colorKey) != ZUN_SUCCESS)
        {
            g_GameErrorContext.Fatal(TH_ERR_ANMMANAGER_TEXTURE_CORRUPTED, anmName);
            return ZUN_ERROR;
        }
    }

    anm->spriteIdxOffset = spriteIdxOffset;

    const LE<u32> *curSpriteOffset = anm->spriteOffsets;

    i32 index;
    const AnmRawSprite *rawSprite;

    for (index = 0; index < this->anmFiles[anmIdx]->numSprites; index++, curSpriteOffset++)
    {
        rawSprite = (AnmRawSprite *)((u8 *)anm + *curSpriteOffset);

        AnmLoadedSprite loadedSprite;
        loadedSprite.sourceFileIndex = this->anmFiles[anmIdx]->textureIdx;
        loadedSprite.startPixelInclusive.x = rawSprite->offset.x;
        loadedSprite.startPixelInclusive.y = rawSprite->offset.y;
        loadedSprite.endPixelInclusive.x = rawSprite->offset.x + rawSprite->size.x;
        loadedSprite.endPixelInclusive.y = rawSprite->offset.y + rawSprite->size.y;
        loadedSprite.textureWidth = (float)anm->width;
        loadedSprite.textureHeight = (float)anm->height;
        this->LoadSprite(rawSprite->id + spriteIdxOffset, &loadedSprite);
    }

    for (index = 0; index < anm->numScripts; index++, curSpriteOffset += 2)
    {
        this->scripts[curSpriteOffset[0] + spriteIdxOffset] = (AnmRawInstr *)((u8 *)anm + curSpriteOffset[1]);
        this->spriteIndices[curSpriteOffset[0] + spriteIdxOffset] = spriteIdxOffset;
    }

    this->anmFilesSpriteIndexOffsets[anmIdx] = spriteIdxOffset;

    return ZUN_SUCCESS;
}

void AnmManager::ReleaseAnm(i32 anmIdx)
{
    if (this->anmFiles[anmIdx] != NULL)
    {
        const LE<i32> *spriteIdx;
        i32 i;
        i32 spriteIdxOffset = this->anmFilesSpriteIndexOffsets[anmIdx];
        const LE<u32> *byteOffset = this->anmFiles[anmIdx]->spriteOffsets;
        for (i = 0; i < this->anmFiles[anmIdx]->numSprites; i++, byteOffset++)
        {
            spriteIdx = (LE<i32> *)((u8 *)this->anmFiles[anmIdx] + *byteOffset);
            memset(&this->sprites[*spriteIdx + spriteIdxOffset], 0,
                   sizeof(this->sprites[*spriteIdx + spriteIdxOffset]));
            this->sprites[*spriteIdx + spriteIdxOffset].sourceFileIndex = -1;
        }

        for (i = 0; i < this->anmFiles[anmIdx]->numScripts; i++, byteOffset += 2)
        {
            this->scripts[*byteOffset + spriteIdxOffset] = NULL;
            this->spriteIndices[*byteOffset + spriteIdxOffset] = 0;
        }
        this->anmFilesSpriteIndexOffsets[anmIdx] = 0;
        const AnmRawEntry *entry = this->anmFiles[anmIdx];
        this->ReleaseTexture(entry->textureIdx);
        AnmRawEntry *anmFilePtr = this->anmFiles[anmIdx];
        free(anmFilePtr);
        this->anmFiles[anmIdx] = 0;
        this->currentBlendMode = 0xff;
        this->currentTextureHandle = 0;
    }
}

void AnmManager::ReleaseTexture(i32 textureIdx)
{
    if (this->textures[textureIdx].handle != 0)
    {
        if (this->currentTextureHandle == this->textures[textureIdx].handle)
        {
            this->currentTextureHandle = 0;
        }

        g_GfxBackend->DeleteTexture(this->textures[textureIdx].handle);

        this->textures[textureIdx].handle = 0;
    }

    free((void *)this->textures[textureIdx].fileData);
    this->textures[textureIdx].fileData = NULL;

    delete[] this->textures[textureIdx].textureData;
    this->textures[textureIdx].textureData = NULL;
}

void AnmManager::LoadSprite(u32 spriteIdx, const AnmLoadedSprite *sprite)
{
    this->sprites[spriteIdx] = *sprite;
    this->sprites[spriteIdx].spriteId = this->maybeLoadedSpriteCount++;

    // OpenGL texel centers are located at half coordinates and EoSD uses whole number-aligned UVs
    //   With linear filtering, a whole-numbered UV will pull equally from from the intended texel
    //   and the next one, which can cause very obvious visual artifacts and gaps on the edges of sprites.
    //   This prevents that, at the cost of flattening the sprite a tiny amount. If the option were added
    //   to use nearest filtering for textures, this offsetting would be able to be disabled.
    // Note that this is a quick and dirty fix and I have no idea if it breaks some assumption somewhere
    //   else in the ANM code, but it causes orthographic draws to look visually correct, so ¯\_(ツ)_/¯
    this->sprites[spriteIdx].uvStart.x =
        (this->sprites[spriteIdx].startPixelInclusive.x + 0.5f) / this->sprites[spriteIdx].textureWidth;
    this->sprites[spriteIdx].uvEnd.x =
        (this->sprites[spriteIdx].endPixelInclusive.x - 0.5f) / this->sprites[spriteIdx].textureWidth;
    this->sprites[spriteIdx].uvStart.y =
        (this->sprites[spriteIdx].startPixelInclusive.y + 0.5f) / this->sprites[spriteIdx].textureHeight;
    this->sprites[spriteIdx].uvEnd.y =
        (this->sprites[spriteIdx].endPixelInclusive.y - 0.5f) / this->sprites[spriteIdx].textureHeight;

    this->sprites[spriteIdx].widthPx =
        this->sprites[spriteIdx].endPixelInclusive.x - this->sprites[spriteIdx].startPixelInclusive.x;
    this->sprites[spriteIdx].heightPx =
        this->sprites[spriteIdx].endPixelInclusive.y - this->sprites[spriteIdx].startPixelInclusive.y;
}

ZunResult AnmManager::SetActiveSprite(AnmVm *vm, u32 sprite_index)
{
    if (this->sprites[sprite_index].sourceFileIndex < 0)
    {
        return ZUN_ERROR;
    }

    vm->activeSpriteIndex = (i16)sprite_index;
    vm->sprite = this->sprites + sprite_index;
    vm->matrix.Identity();
    vm->matrix.m[0][0] = vm->sprite->widthPx / vm->sprite->textureWidth;
    vm->matrix.m[1][1] = vm->sprite->heightPx / vm->sprite->textureHeight;

    return ZUN_SUCCESS;
}

void AnmManager::SetAndExecuteScript(AnmVm *vm, const AnmRawInstr *beginingOfScript)
{
    ZunTimer *timer;

    vm->flags.flip = 0;
    vm->Initialize();
    vm->beginingOfScript = beginingOfScript;
    vm->currentInstruction = vm->beginingOfScript;

    timer = &(vm->currentTimeInScript);
    timer->current = 0;
    timer->subFrame = 0.0;
    timer->previous = -999;

    vm->flags.isVisible = 0;
    if (beginingOfScript)
    {
        this->ExecuteScript(vm);
    }
}

void AnmManager::SetRenderStateForVm(const AnmVm *vm)
{
    if (this->currentBlendMode != vm->flags.blendMode)
    {
        this->FlushVertexBuffer();
        this->currentBlendMode = vm->flags.blendMode;
        if (this->currentBlendMode == AnmVmBlendMode_InvSrcAlpha)
        {
            g_GfxBackend->SetBlendMode(BLEND_INV_SRC_ALPHA);
            //            g_Supervisor.d3dDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        }
        else
        {
            g_GfxBackend->SetBlendMode(BLEND_ONE);
            //            g_Supervisor.d3dDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
        }
    }

    if (((g_Supervisor.cfg.opts >> GCOS_USE_D3D_HW_TEXTURE_BLENDING) & 1) == 0)
    {
        this->SetColorOp(COMPONENT_RGB, (ColorOp)vm->flags.colorOp);
    }

    if (((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF) & 1) == 0)
    {
        this->SetTextureFactor(vm->color);
    }
    else
    {
        g_PrimitivesToDrawNoVertexBuf[0].diffuse = vm->color;
        g_PrimitivesToDrawNoVertexBuf[1].diffuse = vm->color;
        g_PrimitivesToDrawNoVertexBuf[2].diffuse = vm->color;
        g_PrimitivesToDrawNoVertexBuf[3].diffuse = vm->color;
        g_PrimitivesToDrawUnknown[0].diffuse = vm->color;
        g_PrimitivesToDrawUnknown[1].diffuse = vm->color;
        g_PrimitivesToDrawUnknown[2].diffuse = vm->color;
        g_PrimitivesToDrawUnknown[3].diffuse = vm->color;
    }

    this->SetDepthMask(!vm->flags.zWriteDisable);

    return;
}

void AnmManager::UpdateDirtyStates()
{
    while (this->dirtyFlags != 0)
    {
        u32 currFlagIndex = CountrZero(this->dirtyFlags);
        this->dirtyFlags &= ~(1 << currFlagIndex);

        // This would all be nicer if the enum was flag values rather than indices,
        //   but compilers just aren't able to deal with that in the switch statement :/
        switch (currFlagIndex)
        {
        case DIRTY_FOG:
            if (this->dirtyFogNear != this->fogNear || this->dirtyFogFar != this->fogFar)
            {
                this->fogNear = this->dirtyFogNear;
                this->fogFar = this->dirtyFogFar;
                g_GfxBackend->SetFogRange(this->fogNear, this->fogFar);
            }

            if (this->dirtyFogColor != this->fogColor)
            {
                this->fogColor = this->dirtyFogColor;
                g_GfxBackend->SetFogColor(this->fogColor);
            }

            break;
        case DIRTY_DEPTH_CONFIG:
            if (this->dirtyDepthMask != this->depthMask)
            {
                this->depthMask = this->dirtyDepthMask;
                g_GfxBackend->SetDepthMask(this->depthMask);
            }

            if (this->dirtyDepthFunc != this->depthFunc)
            {
                this->depthFunc = this->dirtyDepthFunc;

                g_GfxBackend->SetDepthFunc(this->depthFunc);
            }

            break;
        case DIRTY_VERTEX_ATTRIBUTE_ENABLE: {
            u8 changedAttributes = this->dirtyEnabledVertexAttributes ^ this->enabledVertexAttributes;
            this->enabledVertexAttributes = this->dirtyEnabledVertexAttributes;

            while (changedAttributes != 0)
            {
                u8 currBit = CountrZero(changedAttributes);
                g_GfxBackend->ToggleVertexAttribute(changedAttributes & (1 << currBit),
                                                    this->enabledVertexAttributes & (1 << currBit));
                changedAttributes &= ~(1 << currBit);
            }

            break;
        }
        case DIRTY_VERTEX_ATTRIBUTE_ARRAY:
            for (u32 i = 0; i < 3; i++)
            {
                if (!std::memcmp(&this->attribArrays[i], &this->dirtyAttribArrays[i], sizeof(*this->attribArrays)))
                {
                    continue;
                }

                this->attribArrays[i] = this->dirtyAttribArrays[i];

                g_GfxBackend->SetAttributePointer((VertexAttributeArrays)i, this->attribArrays[i].stride,
                                                  this->attribArrays[i].ptr);
            }

            break;
        case DIRTY_COLOR_OP:
            for (u32 i = 0; i < 2; i++)
            {
                if (this->colorOps[i] == this->dirtyColorOps[i])
                {
                    continue;
                }

                this->colorOps[i] = this->dirtyColorOps[i];

                g_GfxBackend->SetColorOp((TextureOpComponent)i, this->colorOps[i]);
            }

            break;
        case DIRTY_TEXTURE_FACTOR:
            this->textureFactor = this->dirtytTextureFactor;
            g_GfxBackend->SetTextureFactor(this->textureFactor);
            break;
        case DIRTY_MODEL_MATRIX:
        case DIRTY_VIEW_MATRIX:
        case DIRTY_PROJECTION_MATRIX:
        case DIRTY_TEXTURE_MATRIX:
            std::memcpy(&this->transformMatrices[currFlagIndex - DIRTY_MODEL_MATRIX],
                        &this->dirtyTransformMatrices[currFlagIndex - DIRTY_MODEL_MATRIX],
                        sizeof(*this->transformMatrices));
            g_GfxBackend->SetTransformMatrix((TransformMatrix)(currFlagIndex - DIRTY_MODEL_MATRIX),
                                             this->transformMatrices[currFlagIndex - DIRTY_MODEL_MATRIX]);
        }
    }
}

ZunResult AnmManager::DrawOrthographic(const AnmVm *vm, bool roundToPixel)
{
    float triangleX1, triangleX2, triangleY1, triangleY2;
    if (roundToPixel)
    {
        // In the original D3D code, 0.5 was subtracted from the final position here to center on D3D
        //   pixels. This has been changed to round to OpenGL pixels. See comment in inverseViewportMatrix()
        //   for a more detailed explanation and porting notes.

        g_PrimitivesToDrawVertexBuf[0].position.x = rintf(g_PrimitivesToDrawVertexBuf[0].position.x);
        g_PrimitivesToDrawVertexBuf[2].position.x = g_PrimitivesToDrawVertexBuf[0].position.x;
        g_PrimitivesToDrawVertexBuf[1].position.x = rintf(g_PrimitivesToDrawVertexBuf[1].position.x);
        g_PrimitivesToDrawVertexBuf[3].position.x = g_PrimitivesToDrawVertexBuf[1].position.x;
        g_PrimitivesToDrawVertexBuf[0].position.y = rintf(g_PrimitivesToDrawVertexBuf[0].position.y);
        g_PrimitivesToDrawVertexBuf[1].position.y = g_PrimitivesToDrawVertexBuf[0].position.y;
        g_PrimitivesToDrawVertexBuf[2].position.y = rintf(g_PrimitivesToDrawVertexBuf[2].position.y);
        g_PrimitivesToDrawVertexBuf[3].position.y = g_PrimitivesToDrawVertexBuf[2].position.y;
    }
    g_PrimitivesToDrawVertexBuf[0].position.z = g_PrimitivesToDrawVertexBuf[1].position.z =
        g_PrimitivesToDrawVertexBuf[2].position.z = g_PrimitivesToDrawVertexBuf[3].position.z = vm->pos.z;

    triangleX1 = ZUN_MAX(g_PrimitivesToDrawVertexBuf[0].position.x, g_PrimitivesToDrawVertexBuf[1].position.x);
    triangleX1 = ZUN_MAX(g_PrimitivesToDrawVertexBuf[2].position.x, triangleX1);
    triangleX1 = ZUN_MAX(g_PrimitivesToDrawVertexBuf[3].position.x, triangleX1);

    triangleY1 = ZUN_MAX(g_PrimitivesToDrawVertexBuf[0].position.y, g_PrimitivesToDrawVertexBuf[1].position.y);
    triangleY1 = ZUN_MAX(g_PrimitivesToDrawVertexBuf[2].position.y, triangleY1);
    triangleY1 = ZUN_MAX(g_PrimitivesToDrawVertexBuf[3].position.y, triangleY1);

    triangleX2 = ZUN_MIN(g_PrimitivesToDrawVertexBuf[0].position.x, g_PrimitivesToDrawVertexBuf[1].position.x);
    triangleX2 = ZUN_MIN(g_PrimitivesToDrawVertexBuf[2].position.x, triangleX2);
    triangleX2 = ZUN_MIN(g_PrimitivesToDrawVertexBuf[3].position.x, triangleX2);

    triangleY2 = ZUN_MIN(g_PrimitivesToDrawVertexBuf[0].position.y, g_PrimitivesToDrawVertexBuf[1].position.y);
    triangleY2 = ZUN_MIN(g_PrimitivesToDrawVertexBuf[2].position.y, triangleY2);
    triangleY2 = ZUN_MIN(g_PrimitivesToDrawVertexBuf[3].position.y, triangleY2);

    if (triangleX1 < g_Supervisor.viewport.x || triangleY1 < g_Supervisor.viewport.y ||
        triangleX2 > (g_Supervisor.viewport.x + g_Supervisor.viewport.width) ||
        triangleY2 > (g_Supervisor.viewport.y + g_Supervisor.viewport.height))
    {
        return ZUN_SUCCESS;
    }

    if (this->currentSprite != vm->sprite)
    {
        this->currentSprite = vm->sprite;
        g_PrimitivesToDrawVertexBuf[0].textureUV.x = g_PrimitivesToDrawVertexBuf[2].textureUV.x =
            vm->sprite->uvStart.x + vm->uvScrollPos.x;
        g_PrimitivesToDrawVertexBuf[1].textureUV.x = g_PrimitivesToDrawVertexBuf[3].textureUV.x =
            vm->sprite->uvEnd.x + vm->uvScrollPos.x;
        g_PrimitivesToDrawVertexBuf[0].textureUV.y = g_PrimitivesToDrawVertexBuf[1].textureUV.y =
            vm->sprite->uvStart.y + vm->uvScrollPos.y;
        g_PrimitivesToDrawVertexBuf[2].textureUV.y = g_PrimitivesToDrawVertexBuf[3].textureUV.y =
            vm->sprite->uvEnd.y + vm->uvScrollPos.y;

        this->SetCurrentTexture(this->textures[vm->sprite->sourceFileIndex].handle);
    }

    if (((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF) & 1) == 0)
    {
        this->SetVertexAttributes(VERTEX_ATTR_TEX_COORD);
    }
    else
    {
        this->SetVertexAttributes(VERTEX_ATTR_TEX_COORD | VERTEX_ATTR_DIFFUSE);
    }

    this->SetRenderStateForVm(vm);

    this->SetProjectionMode(PROJECTION_MODE_ORTHOGRAPHIC);

    //    if (roundToPixel)
    //    {
    //        g_glFuncTable.glMatrixMode(GL_MODELVIEW);
    //        g_glFuncTable.glTranslatef(0.5f, 0.5f, 0.0f);
    //    }

    if (((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF) & 1) == 0)
    {
        this->AddSpriteToDrawBuffer(g_PrimitivesToDrawVertexBuf);
        /*this->SetAttributePointer(VERTEX_ARRAY_POSITION, sizeof(*g_PrimitivesToDrawVertexBuf),
                                  &g_PrimitivesToDrawVertexBuf[0].position);
        this->SetAttributePointer(VERTEX_ARRAY_TEX_COORD, sizeof(*g_PrimitivesToDrawVertexBuf),
                                  &g_PrimitivesToDrawVertexBuf[0].textureUV);*/

        //        g_Supervisor.d3dDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, g_PrimitivesToDrawVertexBuf, 0x18);
    }
    else
    {
        g_PrimitivesToDrawNoVertexBuf[0].position.x = g_PrimitivesToDrawVertexBuf[0].position.x;
        g_PrimitivesToDrawNoVertexBuf[0].position.y = g_PrimitivesToDrawVertexBuf[0].position.y;
        g_PrimitivesToDrawNoVertexBuf[0].position.z = g_PrimitivesToDrawVertexBuf[0].position.z;
        g_PrimitivesToDrawNoVertexBuf[1].position.x = g_PrimitivesToDrawVertexBuf[1].position.x;
        g_PrimitivesToDrawNoVertexBuf[1].position.y = g_PrimitivesToDrawVertexBuf[1].position.y;
        g_PrimitivesToDrawNoVertexBuf[1].position.z = g_PrimitivesToDrawVertexBuf[1].position.z;
        g_PrimitivesToDrawNoVertexBuf[2].position.x = g_PrimitivesToDrawVertexBuf[2].position.x;
        g_PrimitivesToDrawNoVertexBuf[2].position.y = g_PrimitivesToDrawVertexBuf[2].position.y;
        g_PrimitivesToDrawNoVertexBuf[2].position.z = g_PrimitivesToDrawVertexBuf[2].position.z;
        g_PrimitivesToDrawNoVertexBuf[3].position.x = g_PrimitivesToDrawVertexBuf[3].position.x;
        g_PrimitivesToDrawNoVertexBuf[3].position.y = g_PrimitivesToDrawVertexBuf[3].position.y;
        g_PrimitivesToDrawNoVertexBuf[3].position.z = g_PrimitivesToDrawVertexBuf[3].position.z;
        g_PrimitivesToDrawNoVertexBuf[0].textureUV.x = g_PrimitivesToDrawNoVertexBuf[2].textureUV.x =
            vm->sprite->uvStart.x + vm->uvScrollPos.x;
        g_PrimitivesToDrawNoVertexBuf[1].textureUV.x = g_PrimitivesToDrawNoVertexBuf[3].textureUV.x =
            vm->sprite->uvEnd.x + vm->uvScrollPos.x;
        g_PrimitivesToDrawNoVertexBuf[0].textureUV.y = g_PrimitivesToDrawNoVertexBuf[1].textureUV.y =
            vm->sprite->uvStart.y + vm->uvScrollPos.y;
        g_PrimitivesToDrawNoVertexBuf[2].textureUV.y = g_PrimitivesToDrawNoVertexBuf[3].textureUV.y =
            vm->sprite->uvEnd.y + vm->uvScrollPos.y;

        this->SetAttributePointer(VERTEX_ARRAY_POSITION, sizeof(*g_PrimitivesToDrawNoVertexBuf),
                                  &g_PrimitivesToDrawNoVertexBuf[0].position);
        this->SetAttributePointer(VERTEX_ARRAY_TEX_COORD, sizeof(*g_PrimitivesToDrawNoVertexBuf),
                                  &g_PrimitivesToDrawNoVertexBuf[0].textureUV);
        this->SetAttributePointer(VERTEX_ARRAY_DIFFUSE, sizeof(*g_PrimitivesToDrawNoVertexBuf),
                                  &g_PrimitivesToDrawNoVertexBuf[0].diffuse);
        //        g_Supervisor.d3dDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, g_PrimitivesToDrawNoVertexBuf, 0x1c);
        this->BackendDrawCall();
    }

    return ZUN_SUCCESS;
}

void AnmManager::ClearVertexBuffer()
{
    if (((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF) & 1) != 0)
    {
        return;
    }
    this->spritesToDraw = 0;
    this->vertexBufferStartPtr = this->vertexBufferEndPtr = this->vertexBuffer;
}

void AnmManager::FlushVertexBuffer()
{
    if (((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF) & 1) != 0)
        return;
    if (spritesToDraw == 0)
        return;

    this->SetVertexAttributes(VERTEX_ATTR_TEX_COORD);

    this->SetAttributePointer(VERTEX_ARRAY_POSITION, sizeof(VertexTex1Xyzrhw), &vertexBufferStartPtr->position);
    this->SetAttributePointer(VERTEX_ARRAY_TEX_COORD, sizeof(VertexTex1Xyzrhw), &vertexBufferStartPtr->textureUV);
    this->UpdateDirtyStates();

    g_GfxBackend->Draw(PRIM_TRIANGLES, 0, spritesToDraw * 6);

    this->ClearVertexBuffer();
    flushesThisFrame++;
}

/* This function copies 4 vertices creating a quad into 6 vertices
 * (2 triangles) for rendering.
 */

ZunResult AnmManager::AddSpriteToDrawBuffer(VertexTex1Xyzrhw *vertices)
{
    this->vertexBufferEndPtr[0] = vertices[0];
    this->vertexBufferEndPtr[1] = vertices[1];
    this->vertexBufferEndPtr[2] = vertices[2];
    this->vertexBufferEndPtr[3] = vertices[1];
    this->vertexBufferEndPtr[4] = vertices[2];
    this->vertexBufferEndPtr[5] = vertices[3];

    this->vertexBufferEndPtr += 6;
    this->spritesToDraw++;

    return ZUN_SUCCESS;
}

ZunResult AnmManager::DrawNoRotation(const AnmVm *vm)
{
    float fVar2;
    float fVar3;

    if (vm->flags.isVisible == 0)
    {
        return ZUN_ERROR;
    }
    if (vm->flags.flag1 == 0)
    {
        return ZUN_ERROR;
    }
    if (vm->color == 0)
    {
        return ZUN_ERROR;
    }
    fVar2 = (vm->sprite->widthPx * vm->scaleX) / 2.0f;
    fVar3 = (vm->sprite->heightPx * vm->scaleY) / 2.0f;
    if ((vm->flags.anchor & AnmVmAnchor_Left) == 0)
    {
        g_PrimitivesToDrawVertexBuf[0].position.x = g_PrimitivesToDrawVertexBuf[2].position.x = vm->pos.x - fVar2;
        g_PrimitivesToDrawVertexBuf[1].position.x = g_PrimitivesToDrawVertexBuf[3].position.x = fVar2 + vm->pos.x;
    }
    else
    {
        g_PrimitivesToDrawVertexBuf[0].position.x = g_PrimitivesToDrawVertexBuf[2].position.x = vm->pos.x;
        g_PrimitivesToDrawVertexBuf[1].position.x = g_PrimitivesToDrawVertexBuf[3].position.x =
            fVar2 + vm->pos.x + fVar2;
    }
    if ((vm->flags.anchor & AnmVmAnchor_Top) == 0)
    {
        g_PrimitivesToDrawVertexBuf[0].position.y = g_PrimitivesToDrawVertexBuf[1].position.y = vm->pos.y - fVar3;
        g_PrimitivesToDrawVertexBuf[2].position.y = g_PrimitivesToDrawVertexBuf[3].position.y = fVar3 + vm->pos.y;
    }
    else
    {
        g_PrimitivesToDrawVertexBuf[0].position.y = g_PrimitivesToDrawVertexBuf[1].position.y = vm->pos.y;
        g_PrimitivesToDrawVertexBuf[2].position.y = g_PrimitivesToDrawVertexBuf[3].position.y =
            fVar3 + vm->pos.y + fVar3;
    }
    return this->DrawOrthographic(vm, true);
}

void AnmManager::TranslateRotation(VertexTex1Xyzrhw *param_1, f32 x, f32 y, f32 sine, f32 cosine, f32 xOffset,
                                   f32 yOffset)
{
    param_1->position.x = x * cosine + y * sine + xOffset;
    param_1->position.y = -x * sine + y * cosine + yOffset;
    return;
}

ZunResult AnmManager::Draw(const AnmVm *vm)
{
    f32 zSine;
    f32 zCosine;
    f32 spriteXCenter;
    f32 spriteYCenter;
    f32 xOffset;
    f32 yOffset;
    f32 z;

    if (vm->rotation.z == 0.0f)
    {
        return this->DrawNoRotation(vm);
    }
    if (vm->flags.isVisible == 0)
    {
        return ZUN_ERROR;
    }
    if (vm->flags.flag1 == 0)
    {
        return ZUN_ERROR;
    }
    if (vm->color == 0)
    {
        return ZUN_ERROR;
    }
    z = vm->rotation.z;
    fsincos_wrapper(&zSine, &zCosine, z);
    xOffset = rintf(vm->pos.x);
    yOffset = rintf(vm->pos.y);
    spriteXCenter = rintf((vm->sprite->widthPx * vm->scaleX) / 2.0f);
    spriteYCenter = rintf((vm->sprite->heightPx * vm->scaleY) / 2.0f);
    this->TranslateRotation(&g_PrimitivesToDrawVertexBuf[0], -spriteXCenter - 0.5f, -spriteYCenter - 0.5f, zSine,
                            zCosine, xOffset, yOffset);
    this->TranslateRotation(&g_PrimitivesToDrawVertexBuf[1], spriteXCenter - 0.5f, -spriteYCenter - 0.5f, zSine,
                            zCosine, xOffset, yOffset);
    this->TranslateRotation(&g_PrimitivesToDrawVertexBuf[2], -spriteXCenter - 0.5f, spriteYCenter - 0.5f, zSine,
                            zCosine, xOffset, yOffset);
    this->TranslateRotation(&g_PrimitivesToDrawVertexBuf[3], spriteXCenter - 0.5f, spriteYCenter - 0.5f, zSine, zCosine,
                            xOffset, yOffset);
    g_PrimitivesToDrawVertexBuf[0].position.z = g_PrimitivesToDrawVertexBuf[1].position.z =
        g_PrimitivesToDrawVertexBuf[2].position.z = g_PrimitivesToDrawVertexBuf[3].position.z = vm->pos.z;
    if ((vm->flags.anchor & AnmVmAnchor_Left) != 0)
    {
        g_PrimitivesToDrawVertexBuf[0].position.x += spriteXCenter;
        g_PrimitivesToDrawVertexBuf[1].position.x += spriteXCenter;
        g_PrimitivesToDrawVertexBuf[2].position.x += spriteXCenter;
        g_PrimitivesToDrawVertexBuf[3].position.x += spriteXCenter;
    }
    if ((vm->flags.anchor & AnmVmAnchor_Top) != 0)
    {
        g_PrimitivesToDrawVertexBuf[0].position.y += spriteYCenter;
        g_PrimitivesToDrawVertexBuf[1].position.y += spriteYCenter;
        g_PrimitivesToDrawVertexBuf[2].position.y += spriteYCenter;
        g_PrimitivesToDrawVertexBuf[3].position.y += spriteYCenter;
    }
    return this->DrawOrthographic(vm, false);
}

ZunResult AnmManager::DrawFacingCamera(const AnmVm *vm)
{
    f32 centerX;
    f32 centerY;

    if (!vm->flags.isVisible)
    {
        return ZUN_ERROR;
    }
    if (!vm->flags.flag1)
    {
        return ZUN_ERROR;
    }
    if (vm->color == 0)
    {
        return ZUN_ERROR;
    }

    centerX = vm->sprite->widthPx * vm->scaleX / 2.0f;
    centerY = vm->sprite->heightPx * vm->scaleY / 2.0f;
    if ((vm->flags.anchor & AnmVmAnchor_Left) == 0)
    {
        g_PrimitivesToDrawVertexBuf[0].position.x = g_PrimitivesToDrawVertexBuf[2].position.x = vm->pos.x - centerX;
        g_PrimitivesToDrawVertexBuf[1].position.x = g_PrimitivesToDrawVertexBuf[3].position.x = vm->pos.x + centerX;
    }
    else
    {
        g_PrimitivesToDrawVertexBuf[0].position.x = g_PrimitivesToDrawVertexBuf[2].position.x = vm->pos.x;
        g_PrimitivesToDrawVertexBuf[1].position.x = g_PrimitivesToDrawVertexBuf[3].position.x =
            vm->pos.x + centerX + centerX;
    }
    if ((vm->flags.anchor & AnmVmAnchor_Top) == 0)
    {
        g_PrimitivesToDrawVertexBuf[0].position.y = g_PrimitivesToDrawVertexBuf[1].position.y = vm->pos.y - centerY;
        g_PrimitivesToDrawVertexBuf[2].position.y = g_PrimitivesToDrawVertexBuf[3].position.y = vm->pos.y + centerY;
    }
    else
    {
        g_PrimitivesToDrawVertexBuf[0].position.y = g_PrimitivesToDrawVertexBuf[1].position.y = vm->pos.y;
        g_PrimitivesToDrawVertexBuf[2].position.y = g_PrimitivesToDrawVertexBuf[3].position.y =
            vm->pos.y + centerY + centerY;
    }
    return this->DrawOrthographic(vm, false);
}

ZunResult AnmManager::Draw3(const AnmVm *vm)
{
    ZunMatrix worldTransformMatrix;
    ZunMatrix rotationMatrix;
    ZunMatrix textureMatrix;
    f32 scaledXCenter;
    f32 scaledYCenter;

    if (!vm->flags.isVisible)
    {
        return ZUN_ERROR;
    }
    if (!vm->flags.flag1)
    {
        return ZUN_ERROR;
    }
    if (vm->color == 0)
    {
        return ZUN_ERROR;
    }

    this->SetProjectionMode(PROJECTION_MODE_PERSPECTIVE);

    ZunMatrix originalView = this->dirtyTransformMatrices[MATRIX_VIEW];

    worldTransformMatrix = vm->matrix;
    worldTransformMatrix.m[0][0] *= vm->scaleX;
    worldTransformMatrix.m[1][1] *= -vm->scaleY;

    if (vm->rotation.x != 0.0)
    {
        //        D3DXMatrixRotationX(&rotationMatrix, vm->rotation.x);
        //        D3DXMatrixMultiply(&worldTransformMatrix, &worldTransformMatrix, &rotationMatrix);

        worldTransformMatrix.Rotate(vm->rotation.x, 1.0f, 0.0f, 0.0f);
    }

    if (vm->rotation.y != 0.0)
    {
        //        D3DXMatrixRotationY(&rotationMatrix, vm->rotation.y);
        //        D3DXMatrixMultiply(&worldTransformMatrix, &worldTransformMatrix, &rotationMatrix);

        worldTransformMatrix.Rotate(vm->rotation.y, 0.0f, 1.0f, 0.0f);
    }

    if (vm->rotation.z != 0.0)
    {
        //        D3DXMatrixRotationZ(&rotationMatrix, vm->rotation.z);
        //        D3DXMatrixMultiply(&worldTransformMatrix, &worldTransformMatrix, &rotationMatrix);

        worldTransformMatrix.Rotate(vm->rotation.z, 0.0f, 0.0f, 1.0f);
    }

    if ((vm->flags.anchor & AnmVmAnchor_Left) == 0)
    {
        worldTransformMatrix.m[3][0] = vm->pos.x;
    }
    else
    {
        scaledXCenter = vm->sprite->widthPx * vm->scaleX / 2.0f;
        worldTransformMatrix.m[3][0] = ZUN_FABSF(scaledXCenter) + vm->pos.x;
    }

    if ((vm->flags.anchor & AnmVmAnchor_Top) == 0)
    {
        worldTransformMatrix.m[3][1] = -vm->pos.y;
    }
    else
    {
        scaledYCenter = vm->sprite->heightPx * vm->scaleY / 2.0f;
        worldTransformMatrix.m[3][1] = -vm->pos.y - ZUN_FABSF(scaledYCenter);
    }

    worldTransformMatrix.m[3][2] = vm->pos.z;

    // Now, set transform matrix.
    ZunMatrix modelView;
    if ((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF & 1) != 0)
    {
        modelView = originalView * worldTransformMatrix;
        this->SetTransformMatrix(MATRIX_VIEW, modelView);
    }
    else
    {
        const ZunVec3 v0 =
            ZunVec3(worldTransformMatrix.m[0][0], worldTransformMatrix.m[0][1], worldTransformMatrix.m[0][2]) * 128.0f;
        const ZunVec3 v1 =
            ZunVec3(worldTransformMatrix.m[1][0], worldTransformMatrix.m[1][1], worldTransformMatrix.m[1][2]) * 128.0f;
        const ZunVec3 base2 =
            ZunVec3(worldTransformMatrix.m[3][0], worldTransformMatrix.m[3][1], worldTransformMatrix.m[3][2]);

        g_PrimitivesToDrawVertexBuf[0].position = ZunVec4(base2 - v0 - v1, 1.0f);
        g_PrimitivesToDrawVertexBuf[1].position = ZunVec4(base2 + v0 - v1, 1.0f);
        g_PrimitivesToDrawVertexBuf[2].position = ZunVec4(base2 - v0 + v1, 1.0f);
        g_PrimitivesToDrawVertexBuf[3].position = ZunVec4(base2 + v0 + v1, 1.0f);

        g_PrimitivesToDrawVertexBuf[0].textureUV.x = g_PrimitivesToDrawVertexBuf[2].textureUV.x =
            vm->sprite->uvStart.x + vm->uvScrollPos.x;
        g_PrimitivesToDrawVertexBuf[1].textureUV.x = g_PrimitivesToDrawVertexBuf[3].textureUV.x =
            vm->sprite->uvEnd.x + vm->uvScrollPos.x;
        g_PrimitivesToDrawVertexBuf[0].textureUV.y = g_PrimitivesToDrawVertexBuf[1].textureUV.y =
            vm->sprite->uvStart.y + vm->uvScrollPos.y;
        g_PrimitivesToDrawVertexBuf[2].textureUV.y = g_PrimitivesToDrawVertexBuf[3].textureUV.y =
            vm->sprite->uvEnd.y + vm->uvScrollPos.y;
    }

    // Load sprite if vm->sprite is not the same as current sprite.
    if (this->currentSprite != vm->sprite)
    {
        this->currentSprite = vm->sprite;
        if ((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF & 1) != 0)
        {
            textureMatrix = vm->matrix;
            textureMatrix.m[3][0] = vm->sprite->uvStart.x + vm->uvScrollPos.x;
            textureMatrix.m[3][1] = vm->sprite->uvStart.y + vm->uvScrollPos.y;

            this->SetTransformMatrix(MATRIX_TEXTURE, textureMatrix);
        }

        this->SetCurrentTexture(this->textures[vm->sprite->sourceFileIndex].handle);
    }

    if (((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF) & 1) == 0)
    {
        this->SetVertexAttributes(VERTEX_ATTR_TEX_COORD);
    }
    else
    {
        this->SetVertexAttributes(VERTEX_ATTR_TEX_COORD | VERTEX_ATTR_DIFFUSE);
    }

    // Reset the render state based on the settings fo the given VM.
    this->SetRenderStateForVm(vm);

    // Draw the VM.
    if ((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF & 1) == 0)
    {

        this->AddSpriteToDrawBuffer(g_PrimitivesToDrawVertexBuf);
    }
    else
    {
        this->SetAttributePointer(VERTEX_ARRAY_POSITION, sizeof(*g_PrimitivesToDrawUnknown),
                                  &g_PrimitivesToDrawUnknown[0].position);
        this->SetAttributePointer(VERTEX_ARRAY_TEX_COORD, sizeof(*g_PrimitivesToDrawUnknown),
                                  &g_PrimitivesToDrawUnknown[0].textureUV);
        this->SetAttributePointer(VERTEX_ARRAY_DIFFUSE, sizeof(*g_PrimitivesToDrawUnknown),
                                  &g_PrimitivesToDrawUnknown[0].diffuse);

        this->BackendDrawCall();
        this->SetTransformMatrix(MATRIX_VIEW, originalView);
    }

    return ZUN_SUCCESS;
}

ZunResult AnmManager::Draw2(const AnmVm *vm)
{
    ZunMatrix worldTransformMatrix;
    ZunMatrix unusedMatrix;
    ZunMatrix textureMatrix;

    if (!vm->flags.isVisible)
    {
        return ZUN_ERROR;
    }
    if (!vm->flags.flag1)
    {
        return ZUN_ERROR;
    }

    if (vm->rotation.x != 0 || vm->rotation.y != 0 || vm->rotation.z != 0)
    {
        return this->Draw3(vm);
    }

    if (vm->color == 0)
    {
        return ZUN_ERROR;
    }

    SetProjectionMode(PROJECTION_MODE_PERSPECTIVE);

    worldTransformMatrix = vm->matrix;
    worldTransformMatrix.m[3][0] = rintf(vm->pos.x) - 0.5f;
    worldTransformMatrix.m[3][1] = -rintf(vm->pos.y) + 0.5f;
    if ((vm->flags.anchor & AnmVmAnchor_Left) != 0)
    {
        worldTransformMatrix.m[3][0] += (vm->sprite->widthPx * vm->scaleX) / 2.0f;
    }
    if ((vm->flags.anchor & AnmVmAnchor_Top) != 0)
    {
        worldTransformMatrix.m[3][1] -= (vm->sprite->heightPx * vm->scaleY) / 2.0f;
    }
    worldTransformMatrix.m[3][2] = vm->pos.z;
    worldTransformMatrix.m[0][0] *= vm->scaleX;
    worldTransformMatrix.m[1][1] *= -vm->scaleY;

    ZunMatrix originalView = this->dirtyTransformMatrices[MATRIX_VIEW];
    ZunMatrix modelView;

    if ((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF & 1) != 0)
    {
        modelView = originalView * worldTransformMatrix;
        this->SetTransformMatrix(MATRIX_VIEW, modelView);
    }
    else
    {
        for (int i = 0; i < 4; i++)
            g_PrimitivesToDrawVertexBuf[i].position =
                ZunVec4(worldTransformMatrix * this->vertexBufferContents[i].position, 1.0f);

        g_PrimitivesToDrawVertexBuf[0].textureUV.x = g_PrimitivesToDrawVertexBuf[2].textureUV.x =
            vm->sprite->uvStart.x + vm->uvScrollPos.x;
        g_PrimitivesToDrawVertexBuf[1].textureUV.x = g_PrimitivesToDrawVertexBuf[3].textureUV.x =
            vm->sprite->uvEnd.x + vm->uvScrollPos.x;
        g_PrimitivesToDrawVertexBuf[0].textureUV.y = g_PrimitivesToDrawVertexBuf[1].textureUV.y =
            vm->sprite->uvStart.y + vm->uvScrollPos.y;
        g_PrimitivesToDrawVertexBuf[2].textureUV.y = g_PrimitivesToDrawVertexBuf[3].textureUV.y =
            vm->sprite->uvEnd.y + vm->uvScrollPos.y;
    }
    if (this->currentSprite != vm->sprite)
    {
        this->currentSprite = vm->sprite;
        if ((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF & 1) != 0)
        {
            textureMatrix = vm->matrix;
            textureMatrix.m[3][0] = vm->sprite->uvStart.x + vm->uvScrollPos.x;
            textureMatrix.m[3][1] = vm->sprite->uvStart.y + vm->uvScrollPos.y;

            this->SetTransformMatrix(MATRIX_TEXTURE, textureMatrix);
        }

        //        if (this->currentTextureHandle != this->textures[vm->sprite->sourceFileIndex].handle)
        //        {
        //            this->currentTexture = this->textures[vm->sprite->sourceFileIndex];
        //            g_Supervisor.d3dDevice->SetTexture(0, this->currentTexture);
        //        }

        this->SetCurrentTexture(this->textures[vm->sprite->sourceFileIndex].handle);

        if (((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF) & 1) == 0)
        {
            this->SetVertexAttributes(VERTEX_ATTR_TEX_COORD);
        }
        else
        {
            this->SetVertexAttributes(VERTEX_ATTR_TEX_COORD | VERTEX_ATTR_DIFFUSE);
        }
    }

    this->SetRenderStateForVm(vm);

    if ((g_Supervisor.cfg.opts >> GCOS_DONT_USE_VERTEX_BUF & 1) == 0)
    {
        this->AddSpriteToDrawBuffer(g_PrimitivesToDrawVertexBuf);
    }
    else
    {
        this->SetAttributePointer(VERTEX_ARRAY_POSITION, sizeof(*g_PrimitivesToDrawUnknown),
                                  &g_PrimitivesToDrawUnknown[0].position);
        this->SetAttributePointer(VERTEX_ARRAY_TEX_COORD, sizeof(*g_PrimitivesToDrawUnknown),
                                  &g_PrimitivesToDrawUnknown[0].textureUV);
        this->SetAttributePointer(VERTEX_ARRAY_DIFFUSE, sizeof(*g_PrimitivesToDrawUnknown),
                                  &g_PrimitivesToDrawUnknown[0].diffuse);

        //        g_Supervisor.d3dDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, , 0x18);

        this->BackendDrawCall();

        this->SetTransformMatrix(MATRIX_VIEW, originalView);
    }

    return ZUN_SUCCESS;
}

#define AnmF32Arg(index) (*(LE<f32> *)&curInstr->args[index])
#define AnmI32Arg(index) (*(LE<i32> *)&curInstr->args[index])
#define AnmU32Arg(index) (*(LE<u32> *)&curInstr->args[index])
#define AnmI16Arg(index) (*(LE<i16> *)&curInstr->args[index])

i32 AnmManager::ExecuteScript(AnmVm *vm)
{
    const AnmRawInstr *curInstr;
    const AnmRawInstr *nextInstr;
    ZunColor local_28;
    ZunColor local_2c;
    f32 local_30;
    i32 local_34;
    i32 local_38;
    f32 local_3c;

    if (vm->currentInstruction == NULL)
    {
        return 1;
    }

    if (vm->pendingInterrupt != 0)
    {
        goto yolo;
    }

    while (curInstr = vm->currentInstruction, curInstr->time <= vm->currentTimeInScript.AsFrames())
    {
        switch (curInstr->opcode)
        {
        case AnmOpcode_Exit:
            vm->flags.isVisible = 0;
        case AnmOpcode_ExitHide:
            vm->currentInstruction = NULL;
            return 1;
        case AnmOpcode_SetActiveSprite:
            vm->flags.isVisible = 1;
            this->SetActiveSprite(vm, AnmI32Arg(0) + this->spriteIndices[vm->anmFileIndex]);
            vm->timeOfLastSpriteSet = vm->currentTimeInScript.AsFrames();
            break;
        case AnmOpcode_SetRandomSprite:
            vm->flags.isVisible = 1;
            this->SetActiveSprite(vm, AnmI32Arg(0) + g_Rng.GetRandomU16InRange(AnmI32Arg(1)) +
                                          this->spriteIndices[vm->anmFileIndex]);
            vm->timeOfLastSpriteSet = vm->currentTimeInScript.AsFrames();
            break;
        case AnmOpcode_SetScale:
            vm->scaleX = AnmF32Arg(0);
            vm->scaleY = AnmF32Arg(1);
            break;
        case AnmOpcode_SetAlpha:
            COLOR_SET_COMPONENT(vm->color, COLOR_ALPHA_BYTE_IDX, AnmI32Arg(0) & 0xff);
            break;
        case AnmOpcode_SetColor:
            vm->color = COLOR_COMBINE_ALPHA(AnmI32Arg(0), vm->color);
            break;
        case AnmOpcode_Jump:
            vm->currentInstruction = (AnmRawInstr *)(((u8 *)vm->beginingOfScript->args) + AnmI32Arg(0) - 4);
            vm->currentTimeInScript.current = vm->currentInstruction->time;
            continue;
        case AnmOpcode_FlipX:
            vm->flags.flip ^= 1;
            vm->scaleX *= -1.f;
            break;
        case AnmOpcode_UsePosOffset:
            vm->flags.usePosOffset = AnmI32Arg(0);
            break;
        case AnmOpcode_FlipY:
            vm->flags.flip ^= 2;
            vm->scaleY *= -1.f;
            break;
        case AnmOpcode_SetRotation:
            vm->rotation.x = AnmF32Arg(0);
            vm->rotation.y = AnmF32Arg(1);
            vm->rotation.z = AnmF32Arg(2);
            break;
        case AnmOpcode_SetAngleVel:
            vm->angleVel.x = AnmF32Arg(0);
            vm->angleVel.y = AnmF32Arg(1);
            vm->angleVel.z = AnmF32Arg(2);
            break;
        case AnmOpcode_SetScaleSpeed:
            vm->scaleInterpFinalX = AnmF32Arg(0);
            vm->scaleInterpFinalY = AnmF32Arg(1);
            vm->scaleInterpEndTime = 0;
            break;
        case AnmOpcode_ScaleTime:
            vm->scaleInterpFinalX = AnmF32Arg(0);
            vm->scaleInterpFinalY = AnmF32Arg(1);

            vm->scaleInterpEndTime = AnmI16Arg(2);
            vm->scaleInterpTime.InitializeForPopup();

            vm->scaleInterpInitialX = vm->scaleX;
            vm->scaleInterpInitialY = vm->scaleY;
            break;
        case AnmOpcode_Fade:
            vm->alphaInterpInitial = vm->color;
            vm->alphaInterpFinal = COLOR_SET_ALPHA2(vm->color, AnmU32Arg(0));
            vm->alphaInterpEndTime = AnmU32Arg(1);
            vm->alphaInterpTime.InitializeForPopup();
            break;
        case AnmOpcode_SetBlendAdditive:
            vm->flags.blendMode = AnmVmBlendMode_One;
            break;
        case AnmOpcode_SetBlendDefault:
            vm->flags.blendMode = AnmVmBlendMode_InvSrcAlpha;
            break;
        case AnmOpcode_SetPosition:
            if (vm->flags.usePosOffset == 0)
            {
                vm->pos = ZunVec3(AnmF32Arg(0), AnmF32Arg(1), AnmF32Arg(2));
            }
            else
            {
                vm->posOffset = ZunVec3(AnmF32Arg(0), AnmF32Arg(1), AnmF32Arg(2));
            }
            break;
        case AnmOpcode_PosTimeAccel:
            vm->flags.posTime = 2;
            goto PosTimeDoStuff;
        case AnmOpcode_PosTimeDecel:
            vm->flags.posTime = 1;
            goto PosTimeDoStuff;
        case AnmOpcode_PosTimeLinear:
            vm->flags.posTime = 0;
        PosTimeDoStuff:
            if (vm->flags.usePosOffset == 0)
            {
                // This was supposedly originally a memcpy, but any sane compiler should compile a struct assignment to
                // a memcpy
                vm->posInterpInitial = vm->pos;
            }
            else
            {
                // This was supposedly originally a memcpy, but any sane compiler should compile a struct assignment to
                // a memcpy
                vm->posInterpInitial = vm->posOffset;
            }
            vm->posInterpFinal = ZunVec3(AnmF32Arg(0), AnmF32Arg(1), AnmF32Arg(2));
            vm->posInterpEndTime = AnmI32Arg(3);
            vm->posInterpTime.InitializeForPopup();
            break;
        case AnmOpcode_StopHide:
            vm->flags.isVisible = 0;
        case AnmOpcode_Stop:
            if (vm->pendingInterrupt == 0)
            {
                vm->flags.isStopped = 1;
                vm->currentTimeInScript.Decrement(1);
                goto stop;
            }
        yolo:
            nextInstr = NULL;
            curInstr = vm->beginingOfScript;
            while ((curInstr->opcode != AnmOpcode_InterruptLabel || vm->pendingInterrupt != AnmI32Arg(0)) &&
                   curInstr->opcode != AnmOpcode_Exit && curInstr->opcode != AnmOpcode_ExitHide)
            {
                if (curInstr->opcode == AnmOpcode_InterruptLabel && AnmI32Arg(0) == -1)
                {
                    nextInstr = curInstr;
                }
                curInstr = (AnmRawInstr *)(((u8 *)curInstr->args) + curInstr->argsCount);
            }

            vm->pendingInterrupt = 0;
            vm->flags.isStopped = 0;
            if (curInstr->opcode != AnmOpcode_InterruptLabel)
            {
                if (nextInstr == NULL)
                {
                    vm->currentTimeInScript.Decrement(1);
                    goto stop;
                }
                curInstr = nextInstr;
            }

            curInstr = (AnmRawInstr *)(((u8 *)curInstr->args) + curInstr->argsCount);
            vm->currentInstruction = curInstr;
            vm->currentTimeInScript.SetCurrent(vm->currentInstruction->time);
            vm->flags.isVisible = 1;
            continue;
        case AnmOpcode_SetVisibility:
            vm->flags.isVisible = AnmI32Arg(0);
            break;
        case AnmOpcode_AnchorTopLeft:
            vm->flags.anchor = AnmVmAnchor_TopLeft;
            break;
        case AnmOpcode_SetAutoRotate:
            vm->autoRotate = AnmI32Arg(0);
            break;
        case AnmOpcode_UVScrollX:
            vm->uvScrollPos.x += AnmF32Arg(0);
            if (vm->uvScrollPos.x >= 1.0f)
            {
                vm->uvScrollPos.x -= 1.0f;
            }
            else if (vm->uvScrollPos.x < 0.0f)
            {
                vm->uvScrollPos.x += 1.0f;
            }
            break;
        case AnmOpcode_UVScrollY:
            vm->uvScrollPos.y += AnmF32Arg(0);
            if (vm->uvScrollPos.y >= 1.0f)
            {
                vm->uvScrollPos.y -= 1.0f;
            }
            else if (vm->uvScrollPos.y < 0.0f)
            {
                vm->uvScrollPos.y += 1.0f;
            }
            break;
        case AnmOpcode_SetZWriteDisable:
            vm->flags.zWriteDisable = AnmI32Arg(0);
            break;
        case AnmOpcode_Nop:
        case AnmOpcode_InterruptLabel:
        default:
            break;
        }
        vm->currentInstruction = (AnmRawInstr *)(((u8 *)curInstr->args) + curInstr->argsCount);
    }

stop:
    if (vm->angleVel.x != 0.0f)
    {
        vm->rotation.x =
            utils::AddNormalizeAngle(vm->rotation.x, g_Supervisor.effectiveFramerateMultiplier * vm->angleVel.x);
    }
    if (vm->angleVel.y != 0.0f)
    {
        vm->rotation.y =
            utils::AddNormalizeAngle(vm->rotation.y, g_Supervisor.effectiveFramerateMultiplier * vm->angleVel.y);
    }
    if (vm->angleVel.z != 0.0f)
    {
        vm->rotation.z =
            utils::AddNormalizeAngle(vm->rotation.z, g_Supervisor.effectiveFramerateMultiplier * vm->angleVel.z);
    }
    if (vm->scaleInterpEndTime > 0)
    {
        vm->scaleInterpTime.Tick();
        if (vm->scaleInterpTime.AsFrames() >= vm->scaleInterpEndTime)
        {
            vm->scaleY = vm->scaleInterpFinalY;
            vm->scaleX = vm->scaleInterpFinalX;
            vm->scaleInterpEndTime = 0;
            vm->scaleInterpFinalY = 0.0;
            vm->scaleInterpFinalX = 0.0;
        }
        else
        {
            vm->scaleX = (vm->scaleInterpFinalX - vm->scaleInterpInitialX) * vm->scaleInterpTime.AsFramesFloat() /
                             vm->scaleInterpEndTime +
                         vm->scaleInterpInitialX;
            vm->scaleY = (vm->scaleInterpFinalY - vm->scaleInterpInitialY) * vm->scaleInterpTime.AsFramesFloat() /
                             vm->scaleInterpEndTime +
                         vm->scaleInterpInitialY;
        }
        if ((vm->flags.flip & 1) != 0)
        {
            vm->scaleX = vm->scaleX * -1.f;
        }
        if ((vm->flags.flip & 2) != 0)
        {
            vm->scaleY = vm->scaleY * -1.f;
        }
    }
    else
    {
        vm->scaleY = g_Supervisor.effectiveFramerateMultiplier * vm->scaleInterpFinalY + vm->scaleY;
        vm->scaleX = g_Supervisor.effectiveFramerateMultiplier * vm->scaleInterpFinalX + vm->scaleX;
    }
    if (0 < vm->alphaInterpEndTime)
    {
        vm->alphaInterpTime.Tick();
        local_2c = vm->alphaInterpInitial;
        local_28 = vm->alphaInterpFinal;
        local_30 = vm->alphaInterpTime.AsFramesFloat() / (f32)vm->alphaInterpEndTime;
        if (local_30 >= 1.0f)
        {
            local_30 = 1.0;
        }
        for (local_38 = 0; local_38 < 4; local_38++)
        {
            local_34 = ((f32)COLOR_GET_COMPONENT(local_28, local_38) - (f32)COLOR_GET_COMPONENT(local_2c, local_38)) *
                           local_30 +
                       COLOR_GET_COMPONENT(local_2c, local_38);
            if (local_34 < 0)
            {
                local_34 = 0;
            }
            COLOR_SET_COMPONENT(local_2c, local_38, local_34 >= 256 ? 255 : local_34);
        }
        vm->color = local_2c;
        if (vm->alphaInterpTime.AsFrames() >= vm->alphaInterpEndTime)
        {
            vm->alphaInterpEndTime = 0;
        }
    }
    if (vm->posInterpEndTime != 0)
    {
        local_3c = vm->posInterpTime.AsFramesFloat() / (f32)vm->posInterpEndTime;
        if (local_3c >= 1.0f)
        {
            local_3c = 1.0;
        }
        switch (vm->flags.posTime)
        {
        case 1:
            local_3c = 1.0f - local_3c;
            local_3c *= local_3c;
            local_3c = 1.0f - local_3c;
            break;
        case 2:
            local_3c = 1.0f - local_3c;
            local_3c = local_3c * local_3c * local_3c * local_3c;
            local_3c = 1.0f - local_3c;
            break;
        }
        if (vm->flags.usePosOffset == 0)
        {
            vm->pos.x = local_3c * vm->posInterpFinal.x + (1.0f - local_3c) * vm->posInterpInitial.x;
            vm->pos.y = local_3c * vm->posInterpFinal.y + (1.0f - local_3c) * vm->posInterpInitial.y;
            vm->pos.z = local_3c * vm->posInterpFinal.z + (1.0f - local_3c) * vm->posInterpInitial.z;
        }
        else
        {
            vm->posOffset.x = local_3c * vm->posInterpFinal.x + (1.0f - local_3c) * vm->posInterpInitial.x;
            vm->posOffset.y = local_3c * vm->posInterpFinal.y + (1.0f - local_3c) * vm->posInterpInitial.y;
            vm->posOffset.z = local_3c * vm->posInterpFinal.z + (1.0f - local_3c) * vm->posInterpInitial.z;
        }

        if (vm->posInterpTime.AsFrames() >= vm->posInterpEndTime)
        {
            vm->posInterpEndTime = 0;
        }
        vm->posInterpTime.Tick();
    }
    vm->currentTimeInScript.Tick();
    return 0;
}

#undef AnmI32Arg
#undef AnmF32Arg
#undef AnmU32Arg
#undef AnmI16Arg

void AnmManager::DrawTextToSprite(u32 textureDstIdx, i32 xPos, i32 yPos, i32 spriteWidth, i32 spriteHeight,
                                  i32 fontWidth, i32 fontHeight, ZunColor textColor, ZunColor shadowColor,
                                  const char *strToPrint)
{
    if (fontWidth <= 0)
    {
        fontWidth = 15;
    }
    if (fontHeight <= 0)
    {
        fontHeight = 15;
    }

    TextHelper::RenderTextToTexture(xPos, yPos, spriteWidth, spriteHeight, fontWidth, fontHeight, textColor,
                                    shadowColor, strToPrint, &this->textures[textureDstIdx]);
    //
    //    this->SetCurrentTexture(this->textures[textureDstIdx].handle);
    //    g_glFuncTable.glTexImage2D(GL_TEXTURE_2D, 0, g_TextureFormatGLFormatMapping[]);

    return;
}

void AnmManager::DrawVmTextFmt(AnmVm *vm, ZunColor textColor, ZunColor shadowColor, const char *fmt, ...)
{
    u32 fontWidth;
    char buffer[64];
    va_list argptr;

    fontWidth = vm->fontWidth;
    va_start(argptr, fmt);
    vsprintf(buffer, fmt, argptr);
    va_end(argptr);
    this->DrawTextToSprite(vm->sprite->sourceFileIndex, vm->sprite->startPixelInclusive.x,
                           vm->sprite->startPixelInclusive.y, vm->sprite->textureWidth, vm->sprite->textureHeight,
                           fontWidth, vm->fontHeight, textColor, shadowColor, buffer);
    vm->flags.isVisible = true;
    return;
}

void AnmManager::DrawStringFormat(AnmVm *vm, ZunColor textColor, ZunColor shadowColor, const char *fmt, ...)
{
    char buf[64];
    va_list args;
    i32 fontWidth;
    i32 secondPartStartX;

    fontWidth = vm->fontWidth <= 0 ? 15 : vm->fontWidth;
    va_start(args, fmt);
    vsprintf(buf, fmt, args);
    va_end(args);
    this->DrawTextToSprite(vm->sprite->sourceFileIndex, vm->sprite->startPixelInclusive.x,
                           vm->sprite->startPixelInclusive.y, vm->sprite->textureWidth, vm->sprite->textureHeight,
                           fontWidth, vm->fontHeight, textColor, shadowColor, " ");
    secondPartStartX =
        vm->sprite->startPixelInclusive.x + vm->sprite->textureWidth - ((f32)strlen(buf) * (f32)(fontWidth + 1) / 2.0f);
    this->DrawTextToSprite(vm->sprite->sourceFileIndex, secondPartStartX, vm->sprite->startPixelInclusive.y,
                           vm->sprite->textureWidth, vm->sprite->textureHeight, fontWidth, vm->fontHeight, textColor,
                           shadowColor, buf);
    vm->flags.isVisible = true;
    return;
}

void AnmManager::DrawStringFormat2(AnmVm *vm, ZunColor textColor, ZunColor shadowColor, const char *fmt, ...)
{
    char buf[64];
    va_list args;
    i32 fontWidth;
    i32 secondPartStartX;

    fontWidth = vm->fontWidth <= 0 ? 15 : vm->fontWidth;
    va_start(args, fmt);
    vsprintf(buf, fmt, args);
    va_end(args);
    this->DrawTextToSprite(vm->sprite->sourceFileIndex, vm->sprite->startPixelInclusive.x,
                           vm->sprite->startPixelInclusive.y, vm->sprite->textureWidth, vm->sprite->textureHeight,
                           fontWidth, vm->fontHeight, textColor, shadowColor, " ");
    secondPartStartX = vm->sprite->startPixelInclusive.x + vm->sprite->textureWidth / 2.0f -
                       ((f32)strlen(buf) * (f32)(fontWidth + 1) / 4.0f);
    this->DrawTextToSprite(vm->sprite->sourceFileIndex, secondPartStartX, vm->sprite->startPixelInclusive.y,
                           vm->sprite->textureWidth, vm->sprite->textureHeight, fontWidth, vm->fontHeight, textColor,
                           shadowColor, buf);
    vm->flags.isVisible = true;
    return;
}

/* Nspire: full screen art is only ever blitted 1:1 onto a 320x240 screen, so
 * keep it at half resolution as RGB565. That turns a 640x480 RGB24 surface
 * (921 KiB) into a 320x240 RGB565 one (150 KiB) and is what keeps the heap from
 * filling up when several screens are loaded. */
static SDL_Surface *NspireShrinkSurface(SDL_Surface *src, i32 factor)
{
    if (src == NULL || factor < 2) { return src; }

    const i32 w = (i32)src->w / factor;
    const i32 h = (i32)src->h / factor;
    SDL_Surface *dst = SDL_CreateRGBSurfaceWithFormat(0, w, h, 16, SDL_PIXELFORMAT_RGB565);

    if (dst == NULL) { return src; }

    for (i32 y = 0; y < h; y++)
    {
        u16 *drow = (u16 *)((u8 *)dst->pixels + (size_t)y * dst->pitch);
        for (i32 x = 0; x < w; x++)
        {
            u32 r = 0, g = 0, b = 0;
            for (i32 dy = 0; dy < factor; dy++)
            {
                const u8 *srow = (const u8 *)src->pixels + (size_t)(y * factor + dy) * src->pitch;
                for (i32 dx = 0; dx < factor; dx++)
                {
                    const i32 sx = x * factor + dx;
                    u16 px;
                    if (src->format->BytesPerPixel == 2)
                    {
                        px = ((const u16 *)srow)[sx];
                        r += ((px >> 11) & 0x1F) * 255 / 31;
                        g += ((px >> 5) & 0x3F) * 255 / 63;
                        b += (px & 0x1F) * 255 / 31;
                    }
                    else if (src->format->BytesPerPixel == 4)
                    {
                        const u8 *p4 = srow + (size_t)sx * 4;
                        r += p4[0]; g += p4[1]; b += p4[2];
                    }
                    else
                    {
                        const u8 *p3 = srow + (size_t)sx * 3;
                        r += p3[0]; g += p3[1]; b += p3[2];
                    }
                }
            }
            const u32 n = (u32)(factor * factor);
            const u32 rr = (r / n) >> 3, gg = (g / n) >> 2, bb = (b / n) >> 3;
            drow[x] = (u16)((rr << 11) | (gg << 5) | bb);
        }
    }

    SDL_FreeSurface(src);
    return dst;
}

ZunResult AnmManager::LoadSurface(i32 surfaceIdx, const char *path)
{
    if (this->surfaces[surfaceIdx] != NULL)
    {
        this->ReleaseSurface(surfaceIdx);
    }

    this->surfaces[surfaceIdx] = LoadToSurfaceWithFormat(path, SDL_PIXELFORMAT_RGB565, NULL);
    nsp_log("[ls] %d %s -> %p %dx%d\n", (int)surfaceIdx, path, (void *)this->surfaces[surfaceIdx],
            this->surfaces[surfaceIdx] ? (int)this->surfaces[surfaceIdx]->w : 0,
            this->surfaces[surfaceIdx] ? (int)this->surfaces[surfaceIdx]->h : 0);

    if (this->surfaces[surfaceIdx] == NULL)
    {
        /* Nspire: the full screen art is JPEG and there is no decoder yet.
         * Substitute a dark placeholder so screens still come up. */
        if (s_surfaceFallbackLogged < 6)
        {
            s_surfaceFallbackLogged++;
            g_GameErrorContext.Log("ntouhou: no decoder for %s, using placeholder\n", path);
        }
        this->surfaces[surfaceIdx] = NspireMakePlaceholderSurface(320, 240, SDL_PIXELFORMAT_RGB565);
    }

    if (this->surfaces[surfaceIdx] == NULL)
    {
        return ZUN_ERROR;
    }

    if (this->surfaces[surfaceIdx]->w >= GAME_WINDOW_WIDTH_REAL * 2 && this->surfaces[surfaceIdx]->h >= GAME_WINDOW_HEIGHT_REAL * 2)
    {
        const i32 before = (i32)(this->surfaces[surfaceIdx]->pitch * this->surfaces[surfaceIdx]->h);
        this->surfaces[surfaceIdx] = NspireShrinkSurface(this->surfaces[surfaceIdx], 2);
        nsp_log("[surf] %s %u KiB -> %u KiB\n", path, (unsigned)(before / 1024),
                (unsigned)((this->surfaces[surfaceIdx]->pitch * this->surfaces[surfaceIdx]->h) / 1024));
    }

    return ZUN_SUCCESS;

    //    u8 *data = FileSystem::OpenPath(path, 0);
    //    if (data == NULL)
    //    {
    //        GameErrorContext::Fatal(&g_GameErrorContext, TH_ERR_CANNOT_BE_LOADED, path);
    //        return ZUN_ERROR;
    //    }
    //
    //    LPDIRECT3DSURFACE8 surface;
    //    if (g_Supervisor.d3dDevice->CreateImageSurface(0x280, 0x400, g_Supervisor.presentParameters.BackBufferFormat,
    //                                                   &surface) != D3D_OK)
    //    {
    //        return ZUN_ERROR;
    //    }
    //
    //    if (D3DXLoadSurfaceFromFileInMemory(surface, NULL, NULL, data, g_LastFileSize, NULL, D3DX_FILTER_NONE, 0,
    //                                        &this->surfaceSourceInfo[surfaceIdx]) != D3D_OK)
    //    {
    //        goto fail;
    //    }
    //    if (g_Supervisor.d3dDevice->CreateRenderTarget(this->surfaceSourceInfo[surfaceIdx].Width,
    //                                                   this->surfaceSourceInfo[surfaceIdx].Height,
    //                                                   g_Supervisor.presentParameters.BackBufferFormat,
    //                                                   D3DMULTISAMPLE_NONE, TRUE, &this->surfaces[surfaceIdx]) !=
    //                                                   D3D_OK &&
    //        g_Supervisor.d3dDevice->CreateImageSurface(
    //            this->surfaceSourceInfo[surfaceIdx].Width, this->surfaceSourceInfo[surfaceIdx].Height,
    //            g_Supervisor.presentParameters.BackBufferFormat, &this->surfaces[surfaceIdx]) != D3D_OK)
    //    {
    //        goto fail;
    //    }
    //    if (g_Supervisor.d3dDevice->CreateImageSurface(
    //            this->surfaceSourceInfo[surfaceIdx].Width, this->surfaceSourceInfo[surfaceIdx].Height,
    //            g_Supervisor.presentParameters.BackBufferFormat, &this->surfacesBis[surfaceIdx]) != D3D_OK)
    //    {
    //        goto fail;
    //    }
    //
    //    if (D3DXLoadSurfaceFromSurface(this->surfaces[surfaceIdx], NULL, NULL, surface, NULL, NULL, D3DX_FILTER_NONE,
    //    0) !=
    //        D3D_OK)
    //    {
    //        goto fail;
    //    }
    //
    //    if (D3DXLoadSurfaceFromSurface(this->surfacesBis[surfaceIdx], NULL, NULL, surface, NULL, NULL,
    //    D3DX_FILTER_NONE,
    //                                   0) != D3D_OK)
    //    {
    //        goto fail;
    //    }
    //
    //    if (surface != NULL)
    //    {
    //        surface->Release();
    //        surface = NULL;
    //    }
    //    free(data);
    //
    // fail:
    //    if (surface != NULL)
    //    {
    //        surface->Release();
    //        surface = NULL;
    //    }
    //    free(data);
    //    return ZUN_ERROR;
}

void AnmManager::ReleaseSurface(i32 surfaceIdx)
{
    if (this->surfaces[surfaceIdx] != NULL)
    {
        SDL_FreeSurface(this->surfaces[surfaceIdx]);
        this->surfaces[surfaceIdx] = NULL;
    }
}

void AnmManager::CopySurfaceToBackBuffer(i32 surfaceIdx, i32 srcX, i32 srcY, i32 dstX, i32 dstY)
{
    SDL_Surface *srcSurface = this->surfaces[surfaceIdx];

    if (srcSurface == NULL)
    {
        return;
    }

    CopySurfaceRectToBackBuffer(surfaceIdx, dstX, dstY, srcX, srcY, srcSurface->w - srcX, srcSurface->h - srcY);
    //
    //    IDirect3DSurface8 *destSurface;
    //    if (g_Supervisor.d3dDevice->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &destSurface) != D3D_OK)
    //    {
    //        return;
    //    }
    //    if (this->surfaces[surfaceIdx] == NULL)
    //    {
    //        if (g_Supervisor.d3dDevice->CreateRenderTarget(
    //                this->surfaceSourceInfo[surfaceIdx].Width, this->surfaceSourceInfo[surfaceIdx].Height,
    //                g_Supervisor.presentParameters.BackBufferFormat, D3DMULTISAMPLE_NONE, TRUE,
    //                &this->surfaces[surfaceIdx]) != D3D_OK)
    //        {
    //            if (g_Supervisor.d3dDevice->CreateImageSurface(
    //                    this->surfaceSourceInfo[surfaceIdx].Width, this->surfaceSourceInfo[surfaceIdx].Height,
    //                    g_Supervisor.presentParameters.BackBufferFormat, &this->surfaces[surfaceIdx]) != D3D_OK)
    //            {
    //                destSurface->Release();
    //                return;
    //            }
    //        }
    //        if (D3DXLoadSurfaceFromSurface(this->surfaces[surfaceIdx], NULL, NULL, this->surfacesBis[surfaceIdx],
    //        NULL,
    //                                       NULL, D3DX_FILTER_NONE, 0) != D3D_OK)
    //        {
    //            destSurface->Release();
    //            return;
    //        }
    //    }
    //
    //    RECT sourceRect;
    //    POINT destPoint;
    //    sourceRect.left = left;
    //    sourceRect.top = top;
    //    sourceRect.right = this->surfaceSourceInfo[surfaceIdx].Width;
    //    sourceRect.bottom = this->surfaceSourceInfo[surfaceIdx].Height;
    //    destPoint.x = x;
    //    destPoint.y = y;
    //    g_Supervisor.d3dDevice->CopyRects(this->surfaces[surfaceIdx], &sourceRect, 1, destSurface, &destPoint);
    //    destSurface->Release();
}

void AnmManager::CopySurfaceRectToBackBuffer(i32 surfaceIdx, i32 dstX, i32 dstY, i32 rectLeft, i32 rectTop,
                                             i32 rectWidth, i32 rectHeight)
{
    SDL_Surface *srcSurface = this->surfaces[surfaceIdx];

    if (srcSurface == NULL)
    {
        return;
    }

    /* Surfaces may be stored at half resolution; the logical screen space the
     * anm viewport uses is still 640x480, so scale the destination up. */
    const i32 scaleX = (srcSurface->w != 0) ? (GAME_WINDOW_WIDTH / (i32)srcSurface->w) : 1;
    const i32 scaleY = (srcSurface->h != 0) ? (GAME_WINDOW_HEIGHT / (i32)srcSurface->h) : 1;

    ApplySurfaceToColorBuffer(srcSurface, (SDL_Rect){.x = rectLeft, .y = rectTop, .w = rectWidth, .h = rectHeight},
                              (SDL_Rect){.x = dstX * scaleX, .y = dstY * scaleY, .w = rectWidth * scaleX,
                                         .h = rectHeight * scaleY});
    //
    //    IDirect3DSurface8 *D3D_Surface;
    //    if (g_Supervisor.d3dDevice->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &D3D_Surface) != D3D_OK)
    //    {
    //        return;
    //    }
    //
    //    if (this->surfaces[surfaceIdx] == NULL)
    //    {
    //        if (g_Supervisor.d3dDevice->CreateRenderTarget(
    //                this->surfaceSourceInfo[surfaceIdx].Width, this->surfaceSourceInfo[surfaceIdx].Height,
    //                g_Supervisor.presentParameters.BackBufferFormat, D3DMULTISAMPLE_NONE, TRUE,
    //                &this->surfaces[surfaceIdx]) != D3D_OK)
    //        {
    //            if (g_Supervisor.d3dDevice->CreateImageSurface(
    //                    this->surfaceSourceInfo[surfaceIdx].Width, this->surfaceSourceInfo[surfaceIdx].Height,
    //                    g_Supervisor.presentParameters.BackBufferFormat, &this->surfaces[surfaceIdx]) != D3D_OK)
    //            {
    //                D3D_Surface->Release();
    //                return;
    //            }
    //        }
    //        if (D3DXLoadSurfaceFromSurface(this->surfaces[surfaceIdx], NULL, NULL, this->surfacesBis[surfaceIdx],
    //        NULL,
    //                                       NULL, D3DX_FILTER_NONE, 0) != D3D_OK)
    //        {
    //            D3D_Surface->Release();
    //            return;
    //        }
    //    }
    //
    //    RECT rect;
    //    POINT point;
    //    rect.left = rectLeft;
    //    rect.top = rectTop;
    //    rect.right = rectLeft + width;
    //    rect.bottom = rectTop + height;
    //    point.x = rectX;
    //    point.y = rectY;
    //    g_Supervisor.d3dDevice->CopyRects(this->surfaces[surfaceIdx], &rect, 1, D3D_Surface, &point);
    //    D3D_Surface->Release();
}

void AnmManager::TakeScreenshot(i32 textureId, i32 left, i32 top, i32 width, i32 height)
{
    u8 *backBufferPixels = NULL;
    u8 *dstFormatPixels = NULL;
    SDL_Surface *dstFormatSurface = NULL;
    SDL_Rect stretchDstRect;
    SDL_Rect stretchSrcRect;
    SDL_Surface *stretchedSurface = NULL;
    SDL_Surface *unstretchedSurface = NULL;

    // OpenGL throws an error specifically for negative W / H and pixels are undefined for 0 inputs.
    if (this->textures[textureId].handle == 0 || width <= 0 || height <= 0)
    {
        return;
    }

    this->SetCurrentTexture(this->textures[textureId].handle);

    backBufferPixels =
        new u8[((u32)(width * WIDTH_RESOLUTION_SCALE + 1)) * ((u32)(height * HEIGHT_RESOLUTION_SCALE + 1)) * 4];

    g_GfxBackend->ReadPixels(left * WIDTH_RESOLUTION_SCALE + VIEWPORT_OFF_X,
                             GAME_WINDOW_HEIGHT_REAL - ((top + height) * HEIGHT_RESOLUTION_SCALE) - VIEWPORT_OFF_Y,
                             width * WIDTH_RESOLUTION_SCALE, height * HEIGHT_RESOLUTION_SCALE, backBufferPixels);

    unstretchedSurface = SDL_CreateRGBSurfaceWithFormatFrom(backBufferPixels, width * WIDTH_RESOLUTION_SCALE,
                                                            height * HEIGHT_RESOLUTION_SCALE, 32,
                                                            width * WIDTH_RESOLUTION_SCALE * 4, SDL_PIXELFORMAT_RGBA32);
    stretchedSurface = SDL_CreateRGBSurfaceWithFormat(0, this->textures[textureId].width,
                                                      this->textures[textureId].height, 32, SDL_PIXELFORMAT_RGBA32);

    if (unstretchedSurface == NULL || stretchedSurface == NULL)
    {
        goto cleanup;
    }

    // OpenGL texture coordinates are upside down compared to the D3D conventions. To account for this,
    //   we need to flip the texture
    FlipSurface(unstretchedSurface);

    stretchSrcRect.x = 0;
    stretchSrcRect.y = 0;
    stretchSrcRect.h = height * HEIGHT_RESOLUTION_SCALE;
    stretchSrcRect.w = width * WIDTH_RESOLUTION_SCALE;

    stretchDstRect.x = 0;
    stretchDstRect.y = 0;
    stretchDstRect.h = this->textures[textureId].height;
    stretchDstRect.w = this->textures[textureId].width;

    if (SDL_SoftStretchLinear(unstretchedSurface, &stretchSrcRect, stretchedSurface, &stretchDstRect) < 0)
    {
        goto cleanup;
    }

    dstFormatSurface =
        SDL_ConvertSurfaceFormat(stretchedSurface, g_TextureFormatSDLMapping[this->textures[textureId].format], 0);

    if (dstFormatSurface == NULL)
    {
        goto cleanup;
    }

    dstFormatPixels =
        ExtractSurfacePixels(dstFormatSurface, g_TextureFormatBytesPerPixel[this->textures[textureId].format]);

    g_GfxBackend->SetTextureImage(this->textures[textureId].width, this->textures[textureId].height,
                                  g_TextureFormatTypeGfxMapping[this->textures[textureId].format],
                                  g_TextureFormatTypeMapping[this->textures[textureId].format], dstFormatPixels);

cleanup:
    SDL_FreeSurface(unstretchedSurface);
    SDL_FreeSurface(stretchedSurface);
    SDL_FreeSurface(dstFormatSurface);
    delete[] backBufferPixels;
    delete[] dstFormatPixels;
}

// Utter mess that needs to be rewritten
void AnmManager::ApplySurfaceToColorBuffer(SDL_Surface *src, const SDL_Rect &srcRect, const SDL_Rect &dstRect)
{
    ZunViewport originalViewport;
    ZunViewport fullscreenViewport;

    if (srcRect.w <= 0 || srcRect.h <= 0)
    {
        return;
    }

    originalViewport.Get();

    fullscreenViewport.x = 0;
    fullscreenViewport.y = 0;
    fullscreenViewport.height = GAME_WINDOW_HEIGHT;
    fullscreenViewport.width = GAME_WINDOW_WIDTH;
    fullscreenViewport.minZ = 0.0f;
    fullscreenViewport.maxZ = 1.0f;

    fullscreenViewport.Set();

    this->SetProjectionMode(PROJECTION_MODE_ORTHOGRAPHIC);

    /* The upstream code asks for a brand new texture object on every call. On
     * the Nspire that leaks a full padded texture per frame (a 640x480 jpg
     * needs a 1024x512 slot = 1 MiB) and the menu redraws this every frame, so
     * the heap is exhausted within twenty frames. Keep one scratch texture and
     * only re-upload it when the source pixels actually change. */
    static GfxTextureHandle s_scratch;
    static const void *s_lastPixels = NULL;
    static u32 s_lastWidth = 0;
    static u32 s_lastHeight = 0;

    if (!s_scratch)
    {
        s_scratch = g_GfxBackend->CreateTexture();
    }

    this->currentTextureHandle = s_scratch;
    g_GfxBackend->BindTexture(s_scratch);
    g_GfxBackend->SetTextureFilter();

    u32 textureWidth = BitCeil((u32)src->w);
    u32 textureHeight = BitCeil((u32)src->h);

    if (src->pixels != s_lastPixels || (u32)src->w != s_lastWidth || (u32)src->h != s_lastHeight)
    {
        s_lastPixels = src->pixels;
        s_lastWidth = (u32)src->w;
        s_lastHeight = (u32)src->h;

        const bool src565 = (src->format->format == SDL_PIXELFORMAT_RGB565);

        g_GfxBackend->SetTextureImage(textureWidth, textureHeight, PIXEL_RGB,
                                      src565 ? PIXEL_UNSIGNED_SHORT_5_6_5 : PIXEL_UNSIGNED_BYTE, NULL);

        u8 *surfaceData = ExtractSurfacePixels(src, src565 ? 2 : 3);

        g_GfxBackend->SetTextureSubImage(0, 0, src->w, src->h, surfaceData);

        delete[] surfaceData;
    }

    VertexTex1DiffuseXyz verts[4];

    verts[0].position = ZunVec3(dstRect.x, dstRect.y, 0.0f);
    verts[1].position = ZunVec3(dstRect.x + dstRect.w, dstRect.y, 0.0f);
    verts[2].position = ZunVec3(dstRect.x, dstRect.y + dstRect.h, 0.0f);
    verts[3].position = ZunVec3(dstRect.x + dstRect.w, dstRect.y + dstRect.h, 0.0f);

    verts[0].textureUV = ZunVec2(0.0f, 0.0f);
    verts[1].textureUV = ZunVec2(((f32)src->w) / textureWidth, 0.0f);
    verts[2].textureUV = ZunVec2(0.0f, ((f32)src->h) / textureHeight);
    verts[3].textureUV = ZunVec2(((f32)src->w) / textureWidth, ((f32)src->h) / textureHeight);

    this->SetVertexAttributes(VERTEX_ATTR_TEX_COORD);

    this->SetAttributePointer(VERTEX_ARRAY_POSITION, sizeof(*verts), &verts[0].position);
    this->SetAttributePointer(VERTEX_ARRAY_TEX_COORD, sizeof(*verts), &verts[0].textureUV);

    this->SetColorOp(COMPONENT_ALPHA, COLOR_OP_REPLACE);
    this->SetColorOp(COMPONENT_RGB, COLOR_OP_REPLACE);

    this->SetDepthMask(false);
    this->SetDepthFunc(DEPTH_FUNC_ALWAYS);

    this->BackendDrawCall();

    this->SetColorOp(COMPONENT_ALPHA, COLOR_OP_MODULATE);
    this->SetColorOp(COMPONENT_RGB, COLOR_OP_MODULATE);

    /* Nspire: the handle above is the persistent scratch texture, so it must not
     * be deleted here (upstream did delete its per-call texture). */

    this->SetCurrentSprite(NULL);
    this->SetCurrentTexture(0);
    this->SetCurrentBlendMode(0xff);

    originalViewport.Set();
}
