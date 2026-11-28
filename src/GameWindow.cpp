#include <cstdlib>

#include "GameWindow.hpp"
#include "MainMenu.hpp"
#include "AnmManager.hpp"
#include "GameErrorContext.hpp"
#include "ScreenEffect.hpp"
#include "SoundPlayer.hpp"
#include "Stage.hpp"
#include "Supervisor.hpp"
#include "ZunMath.hpp"
#include "graphics/NspireGfx.hpp"
#include "platform/nsp_platform.h"
#include "platform/nsp_ui.h"
#include "i18n.hpp"
#include "utils.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_timer.h>
#include <cstring>

/* Tear the port down in the right order before returning to the OS: overlay,
 * frame caches, every texture the renderer allocated, and finally the backend
 * itself. Ndless reclaims the whole program heap on exit, but a force-quit
 * that leaves the 16 MiB arena fragmented has bitten us before, so this runs
 * on every exit path (scratchpad and the pause dialog alike). */
extern u32 g_NspireSufHits;
extern u32 g_NspireSufPxSaved;

void NspShutdownGame(void)
{
    static bool s_done;

    if (s_done)
    {
        return;
    }
    s_done = true;

    NspUiShutdown();
    NspireReleaseCaches();

    /* Everything else -- textures, surfaces, the backend object itself -- lives
     * on the program heap, which Ndless reclaims wholesale.  Walking the object
     * graph here (ReleaseSurfaces + delete g_GfxBackend) is what used to turn
     * "quit" into a reboot: the AnmManager keeps pointers into surfaces it has
     * already handed out, so the teardown walked freed memory.  Only the caches
     * the renderer grows at runtime are freed explicitly. */
    /* Report what is still owned at exit. The device only gets back the heap;
     * the program image (.data/.bss, ~3.2 MB, mostly the fixed bullet/enemy
     * pools) is reclaimed by the loader, so these numbers say whether a run
     * leaked anything beyond the image. */
    {
        extern unsigned g_NewBytes;
        extern unsigned g_SurfBytes;
        extern unsigned g_texBytes;
        nsp_log("[exit] still owned: new=%uK surf=%uK tex=%uK caches freed\n", g_NewBytes / 1024,
                g_SurfBytes / 1024, g_texBytes / 1024);
    }
    nsp_log("[exit] caches released, returning to OS\n");
}

GameWindow g_GameWindow;
GfxInterface *g_GfxBackend;
i32 g_TickCountToEffectiveFramerate;
f64 g_LastFrameTime;

#define FRAME_TIME (1000. / 60.)

static const struct
{
    const char *name;
    GfxInterface *(*TryInit)();
} s_RenderBackends[] = {{"Nspire RGB565 software rasterizer", NspireGfx::Init}};

/* Called from NspireGfx::SwapBuffers(). */
void NspirePresentFramebuffer(const u16 *fb, i32 width, i32 height)
{
    static u32 s_frames;

    const u32 tPresent0 = nsp_millis();
    if (g_NspireGfx == NULL || g_NspireGfx->ownsFramebuffer)
    {
        nsp_present(fb, width, height);
    }
    const u32 presentMs = nsp_millis() - tPresent0;
    nsp_note_frame();

#ifndef _TINSPIRE
    /* Host build: the panel buffer above is a stub, but the draw/present split
     * still shows which phase owns the frame, which is what the device tuning
     * needs.  Every 30th frame, same cadence as the device log. */
    {
        extern u32 g_NspireDrawMs;
        extern u32 g_NspireClearMs;
        static u32 s_hf;
        s_hf++;
        if (g_NspireGfx != NULL && (s_hf % 30) == 0)
        {
            fprintf(stderr, "[hframe] %u draw=%ums clear=%ums pres=%ums px=%u fast=%u suf=%u/%u\n",
                    (unsigned)s_hf, (unsigned)g_NspireDrawMs, (unsigned)g_NspireClearMs,
                    (unsigned)presentMs, (unsigned)g_NspireGfx->pixelsRasterized,
                    (unsigned)g_NspireGfx->pixelsFast, (unsigned)g_NspireSufHits,
                    (unsigned)g_NspireSufPxSaved);
        }
    }
#endif

#ifdef _TINSPIRE
    if (nsp_quit_requested())
    {
        nsp_log("[exit] user requested quit after %u frames\n", (unsigned)s_frames);
        NspShutdownGame();
        exit(0);
    }
    /* Heartbeat with wall clock + supervisor/mainmenu state. The first handful
     * of frames are logged individually; after that one line per 60 frames. */
    s_frames++;
    if (s_frames <= 10 || (s_frames % 30) == 0)
    {
        {
            extern unsigned g_NewBytes;
            extern unsigned g_SurfBytes;
            extern unsigned g_texBytes;
            nsp_log("[heap] new=%uK surf=%uK tex=%uK\n", g_NewBytes / 1024, g_SurfBytes / 1024,
                    g_texBytes / 1024);
        }
        extern unsigned g_leanTris, g_genTris, g_whyBits;
        extern u32 g_NspireBgHits, g_NspireBgPxSaved, g_NspireClearN;
        extern u32 g_NspireSufHits, g_NspireSufPxSaved;
        /* One arg per specifier -- the previous version was one short, which
         * shifted every field from "it" onwards (clear= was really draw=). */
        nsp_log("[frame] %u t=%u ms sup=%d mm=%d draws=%u px=%u fast=%u lean=%u gen=%u why=%08X bgr=%u/%u "
                "suf=%u/%u clr=%u/%uM draw=%uM pres=%uM\n",
                (unsigned)s_frames, (unsigned)nsp_millis(), (int)g_Supervisor.curState,
                (int)g_MainMenu.gameState, (unsigned)g_NspireGfx->drawCalls,
                (unsigned)g_NspireGfx->pixelsRasterized, (unsigned)g_NspireGfx->pixelsFast,
                (unsigned)g_leanTris, (unsigned)g_genTris, (unsigned)g_whyBits,
                (unsigned)g_NspireBgHits, (unsigned)g_NspireBgPxSaved,
                (unsigned)g_NspireSufHits, (unsigned)g_NspireSufPxSaved, (unsigned)g_NspireClearN,
                (unsigned)g_NspireClearMs, (unsigned)g_NspireDrawMs, (unsigned)presentMs);

        /* Twice per run, dump the per-draw-call breakdown of this frame, plus
         * a few samples from inside a stage so the gameplay layers can be
         * attributed the same way the menus are. */
        static int s_stageDumps = 0;
        static u32 s_stageFrames = 0;
        if (g_Supervisor.curState == 2)
        {
            s_stageFrames++;
        }
        else
        {
            s_stageFrames = 0;
        }
        /* Sample twice a second of stage time instead of guessing absolute
         * frame numbers -- the stage entry point moves between runs. */
        /* Dump the first slow frames of the run instead of sampling by frame
         * number: the frames worth explaining are exactly the ones over budget,
         * and this cannot miss them. */
        const bool stageDump = (s_stageDumps < 6) && (g_Supervisor.curState == 2) &&
                               ((g_NspireDrawMs > 80) || (s_stageFrames == 200));
        /* The slow window the player actually notices is the menu sliding in
         * (roughly frames 30-130), which the old fixed frame numbers never
         * sampled; take six samples across it. */
        const bool menuDump = (s_frames >= 30) && (s_frames < 150) && ((s_frames % 30) == 0);
        if (s_frames == 150 || s_frames == 151 || s_frames == 600 || stageDump || menuDump)
        {
            if (stageDump)
            {
                s_stageDumps++;
            }
            extern u32 g_NspireCallMs[NSP_CALL_MAX];
            extern i32 g_NspireCallPrims[NSP_CALL_MAX];
            extern i32 g_NspireCallPx[NSP_CALL_MAX];
            extern i32 g_NspireCallCount[NSP_CALL_MAX];
            extern i32 g_NspireCallLean[NSP_CALL_MAX];
            extern i32 g_NspireCallGen[NSP_CALL_MAX];
            extern i32 g_NspireCallWhy[NSP_CALL_MAX];
            extern i32 g_NspireCallFastPx[NSP_CALL_MAX];
            extern i32 g_NspireCallN;
            extern u32 g_NspireCallSt[NSP_CALL_MAX][12];
            extern char g_NspireCallName[NSP_CALL_MAX][20];
            const i32 calls = (g_NspireCallN > NSP_CALL_MAX) ? NSP_CALL_MAX : g_NspireCallN;
            for (i32 i = 0; i < calls; i++)
            {
                /* tex=<id> <asset> screen=<x0,y0>-<x1,y1> so the line says what
                 * was painted, not just how many pixels it cost. */
                const i32 r0 = (i32)g_NspireCallSt[i][8];
                const i32 r1 = (i32)g_NspireCallSt[i][9];
                const i32 c0 = (i32)g_NspireCallSt[i][10];
                const i32 c1 = (i32)g_NspireCallSt[i][11];
                if (g_NspireCallPx[i] > 0)
                {
                nsp_log("[call %d] %s tex=%u box=%d,%d-%d,%d px=%d ms=%u why=%X op=%u tf=%08X bl=%u\n", (int)i,
                        g_NspireCallName[i], (unsigned)g_NspireCallSt[i][0], (int)c0, (int)r0, (int)c1, (int)r1,
                        (int)g_NspireCallPx[i], (unsigned)g_NspireCallMs[i], (unsigned)g_NspireCallWhy[i],
                        (unsigned)g_NspireCallSt[i][1], (unsigned)g_NspireCallSt[i][2],
                        (unsigned)g_NspireCallSt[i][3]);
                }
                nsp_log("[cal2] %d count=%d prims=%d px=%d fast=%d lean=%d gen=%d why=%X ms=%u\n", (int)i,
                        (int)g_NspireCallCount[i], (int)g_NspireCallPrims[i], (int)g_NspireCallPx[i],
                        (int)g_NspireCallFastPx[i], (int)g_NspireCallLean[i], (int)g_NspireCallGen[i],
                        (unsigned)g_NspireCallWhy[i], (unsigned)g_NspireCallMs[i]);
            }
            /* Largest pixel consumers first: with 57 calls the log is long, and
             * this one line is what the next optimisation round needs. */
            {
                bool taken[NSP_CALL_MAX];
                for (i32 i = 0; i < NSP_CALL_MAX; i++)
                {
                    taken[i] = false;
                }
                nsp_log("[top]");
                for (i32 k = 0; k < 10 && k < calls; k++)
                {
                    i32 best = -1;
                    for (i32 i = 0; i < calls; i++)
                    {
                        if (!taken[i] && (best < 0 || g_NspireCallPx[i] > g_NspireCallPx[best]))
                        {
                            best = i;
                        }
                    }
                    if (best < 0 || g_NspireCallPx[best] <= 0)
                    {
                        break;
                    }
                    taken[best] = true;
                    nsp_log(" %d:px=%d,ms=%u", (int)best, (int)g_NspireCallPx[best],
                            (unsigned)g_NspireCallMs[best]);
                }
                nsp_log(" | total px=%u ms=%u\n", (unsigned)g_NspireGfx->pixelsRasterized, (unsigned)g_NspireDrawMs);
            }
        }
    }
#endif
}

/* Nspire port: Esc freezes the game instead of opening the (unimplemented)
 * in-game pause menu.  The clock stops with it, so resuming does not hand the
 * game a huge frame delta. */
static bool s_nspPaused;
static i32 s_nspChoice;
static u16 s_nspPrevUp;
static u16 s_nspPrevDown;
static u16 s_nspPrevEnter;
static u16 s_nspPrevMenu;

RenderResult GameWindow::Render()
{
    i32 res;

    {
        const u16 raw = nsp_raw_input();
        const bool menuNow = (raw & NSP_IN_MENU) != 0;
        const bool upNow = (raw & NSP_IN_UP) != 0;
        const bool downNow = (raw & NSP_IN_DOWN) != 0;
        const bool enterNow = (raw & NSP_IN_ENTER) != 0;

        if (g_Supervisor.curState == SUPERVISOR_STATE_GAMEMANAGER && menuNow && !s_nspPrevMenu)
        {
            s_nspPaused = !s_nspPaused;
            s_nspChoice = 0;
            nsp_set_clock_paused(s_nspPaused ? 1 : 0);
            if (!s_nspPaused)
            {
                NspUiCloseDialog();
            }
            nsp_log("[pause] menu %s\n", s_nspPaused ? "open" : "closed");
        }
        s_nspPrevMenu = (u16)(menuNow ? 1u : 0u);

        if (s_nspPaused)
        {
            if (upNow && !s_nspPrevUp)
            {
                s_nspChoice = 0;
            }
            if (downNow && !s_nspPrevDown)
            {
                s_nspChoice = 1;
            }
            s_nspPrevUp = (u16)(upNow ? 1u : 0u);
            s_nspPrevDown = (u16)(downNow ? 1u : 0u);

            if (enterNow && !s_nspPrevEnter)
            {
                if (s_nspChoice != 0)
                {
                    nsp_log("[pause] quit confirmed\n");
                    nsp_request_quit();
                }
                else
                {
                    s_nspPaused = 0;
                    NspUiCloseDialog();
                    nsp_set_clock_paused(0);
                    nsp_log("[pause] resumed\n");
                }
            }
            s_nspPrevEnter = (u16)(enterNow ? 1u : 0u);

            if (s_nspPaused)
            {
                nsp_note_frame();
                Present(); /* draws the dialog over the frozen frame */
                nsp_delay_ms(16);
                return RENDER_RESULT_KEEP_RUNNING;
            }
            s_nspChoice = 0;
        }
        else
        {
            s_nspPrevUp = (u16)(upNow ? 1u : 0u);
            s_nspPrevDown = (u16)(downNow ? 1u : 0u);
            s_nspPrevEnter = (u16)(enterNow ? 1u : 0u);
        }
    }
    f64 slowdown;
    ZunViewport viewport;
    f64 delta;
    u32 curtime;

    if (this->lastActiveAppValue == 0)
    {
        return RENDER_RESULT_KEEP_RUNNING;
    }

    if (this->curFrame == 0)
    {
    RUN_CHAINS:
        if (g_Supervisor.cfg.frameskipConfig <= this->curFrame)
        {
            if (g_Supervisor.RedrawWholeFrame())
            {
                viewport.x = 0;
                viewport.y = 0;
                viewport.width = GAME_WINDOW_WIDTH;
                viewport.height = GAME_WINDOW_HEIGHT;
                viewport.minZ = 0.0;
                viewport.maxZ = 1.0;
                viewport.Set();
                g_GfxBackend->SetClearColor(
                    ((g_Stage.skyFog.color >> 16) & 0xFF) / 255.0f, ((g_Stage.skyFog.color >> 8) & 0xFF) / 255.0f,
                    (g_Stage.skyFog.color & 0xFF) / 255.0f, (g_Stage.skyFog.color >> 24) / 255.0f);
                g_GfxBackend->Clear(CLEAR_COLOR_BUFFER | CLEAR_DEPTH_BUFFER);
                g_AnmManager->SetProjectionMode(PROJECTION_MODE_PERSPECTIVE);
                g_Supervisor.viewport.Set();
            }

            g_AnmManager->ClearVertexBuffer();
            g_AnmManager->flushesThisFrame = 0;
            g_Chain.RunDrawChain();
            g_AnmManager->SetCurrentTexture(0);
        }

        g_AnmManager->FlushVertexBuffer();
        g_Supervisor.viewport.x = 0;
        g_Supervisor.viewport.y = 0;
        g_Supervisor.viewport.width = GAME_WINDOW_WIDTH;
        g_Supervisor.viewport.height = GAME_WINDOW_HEIGHT;
        g_AnmManager->SetProjectionMode(PROJECTION_MODE_PERSPECTIVE);
        g_Supervisor.viewport.Set();
        res = g_Chain.RunCalcChain();
        g_SoundPlayer.PlaySounds();

        if (res == 0)
        {
            return RENDER_RESULT_EXIT_SUCCESS;
        }
        if (res == -1)
        {
            return RENDER_RESULT_EXIT_ERROR;
        }
        this->curFrame++;
    }

    if (g_Supervisor.cfg.windowed || g_Supervisor.ShouldRunAt60Fps())
    {
        if (this->curFrame != 0)
        {
            g_Supervisor.framerateMultiplier = 1.0;
            slowdown = SDL_GetTicks();
            if (slowdown < g_LastFrameTime)
            {
                g_LastFrameTime = slowdown;
            }
            delta = std::fabs(slowdown - g_LastFrameTime);
            if (delta >= FRAME_TIME)
            {
                do
                {
                    g_LastFrameTime += FRAME_TIME;
                    delta -= FRAME_TIME;
                } while (delta >= FRAME_TIME);

                if (g_Supervisor.cfg.frameskipConfig < this->curFrame)
                    goto I_HAVE_NO_CLUE_WHY_BUT_I_MUST_JUMP_HERE;
                goto RUN_CHAINS;
            }
        }
    }
    else
    {
        if (g_Supervisor.cfg.frameskipConfig >= this->curFrame)
        {
            Present();
            goto RUN_CHAINS;
        }

    I_HAVE_NO_CLUE_WHY_BUT_I_MUST_JUMP_HERE:
        Present();
        if (g_Supervisor.framerateMultiplier == 0.f)
        {
            if (2 <= g_TickCountToEffectiveFramerate)
            {
                curtime = SDL_GetTicks();
                if (curtime < g_Supervisor.lastFrameTime)
                {
                    g_Supervisor.lastFrameTime = curtime;
                }
                delta = curtime - g_Supervisor.lastFrameTime;
                delta = (delta * 60.) / 2. / 1000.;
                delta /= (g_Supervisor.cfg.frameskipConfig + 1);
                if (delta >= .865)
                {
                    delta = 1.0;
                }
                else if (delta >= .6)
                {
                    delta = 0.8;
                }
                else
                {
                    delta = 0.5;
                }
                g_Supervisor.effectiveFramerateMultiplier = delta;
                g_Supervisor.lastFrameTime = curtime;
                g_TickCountToEffectiveFramerate = 0;
            }
        }
        else
        {
            g_Supervisor.effectiveFramerateMultiplier = g_Supervisor.framerateMultiplier;
        }
        this->curFrame = 0;
        g_TickCountToEffectiveFramerate = g_TickCountToEffectiveFramerate + 1;
    }
    return RENDER_RESULT_KEEP_RUNNING;
}

void GameWindow::Present()
{
    if (s_nspPaused)
    {
        NspUiDrawPauseDialog(s_nspChoice);
        g_NspireSkipPresent = 0;
    }

    // In D3D, this was done after the present call, but SDL makes no guarantees
    // about the color buffer state immediately after a swap, so it has to be moved to be before it
    g_AnmManager->TakeScreenshotIfRequested();
    if (g_Supervisor.unk198 != 0)
    {
        g_Supervisor.unk198--;
    }

    g_GfxBackend->SwapBuffers();

    return;
}

void GameWindow::CreateGameWindow()
{
    nsp_display_init();

    for (u32 i = 0; i < ARRAY_SIZE(s_RenderBackends); i++)
    {
        g_GfxBackend = s_RenderBackends[i].TryInit();
        if (g_GfxBackend)
        {
            utils::DebugPrint2("Using renderer backend %s", s_RenderBackends[i].name);
            break;
        }
        utils::DebugPrint2("Renderer creation for backend %s failed", s_RenderBackends[i].name);
    }

    g_GameWindow.lastActiveAppValue = 1;
}

// LRESULT __stdcall GameWindow::WindowProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
// {
//     switch (uMsg)
//     {
//     case 0x3c9:
//         if (g_Supervisor.midiOutput != NULL)
//         {
//             g_Supervisor.midiOutput->UnprepareHeader((LPMIDIHDR)lParam);
//         }
//         break;
//     case WM_ACTIVATEAPP:
//         g_GameWindow.lastActiveAppValue = wParam;
//         if (g_GameWindow.lastActiveAppValue != 0)
//         {
//             g_GameWindow.isAppActive = 0;
//         }
//         else
//         {
//             g_GameWindow.isAppActive = 1;
//         }
//         break;
//     case WM_SETCURSOR:
//         if (!g_Supervisor.cfg.windowed)
//         {
//             if (g_GameWindow.isAppActive != 0)
//             {
//                 SetCursor(LoadCursorA(NULL, IDC_ARROW));
//                 ShowCursor(1);
//             }
//             else
//             {
//                 ShowCursor(0);
//                 SetCursor((HCURSOR)0x0);
//             }
//         }
//         else
//         {
//             SetCursor(LoadCursorA(NULL, IDC_ARROW));
//             ShowCursor(1);
//         }
//
//         return 1;
//     case WM_CLOSE:
//         g_GameWindow.isAppClosing = 1;
//         return 1;
//     }
//     return DefWindowProcA(hWnd, uMsg, wParam, lParam);
// }

ZunResult GameWindow::InitD3dRendering()
{
    if (!g_GfxBackend)
    {
        g_GameErrorContext.Fatal(TH_ERR_D3D_INIT_FAILED);
        return ZUN_ERROR;
    }
    //    u8 using_d3d_hal;
    //    D3DPRESENT_PARAMETERS present_params;
    //    D3DDISPLAYMODE display_mode;
    ZunVec3 eye;
    ZunVec3 at;
    ZunVec3 up;
    f32 half_width;
    f32 half_height;
    f32 aspect_ratio;
    f32 field_of_view_y;
    f32 camera_distance;

    // OpenGL considers textures to be incomplete if the bound texture has no image defined
    // Incomplete textures result in texturing being turned off, but EoSD has places where it
    // uses the texturing engine to color fragments without using the texture itself. The dummy
    // texture is necessary to ensure the texture can't be considered incomplete in these cases.
    g_AnmManager->CreateTextureObject();
    g_AnmManager->dummyTextureHandle = g_AnmManager->currentTextureHandle;
    g_GfxBackend->SetTextureImage(1, 1, PIXEL_RGBA, PIXEL_UNSIGNED_BYTE, NULL);

    //    using_d3d_hal = 1;
    //    std::memset(&present_params, 0, sizeof(D3DPRESENT_PARAMETERS));
    //    g_Supervisor.d3dIface->GetAdapterDisplayMode(D3DADAPTER_DEFAULT, &display_mode);
    if (!g_Supervisor.cfg.windowed)
    {
        if ((((g_Supervisor.cfg.opts >> GCOS_FORCE_16BIT_COLOR_MODE) & 1) == 1))
        {
            //            present_params.BackBufferFormat = D3DFMT_R5G6B5;
            g_Supervisor.cfg.colorMode16bit = 1;
        }
        else if (g_Supervisor.cfg.colorMode16bit == 0xff)
        {
            //            if ((display_mode.Format == D3DFMT_X8R8G8B8) || (display_mode.Format == D3DFMT_A8R8G8B8))
            //            {
            //                present_params.BackBufferFormat = D3DFMT_X8R8G8B8;
            g_Supervisor.cfg.colorMode16bit = 0;
            g_GameErrorContext.Log(TH_ERR_SCREEN_INIT_32BITS);
            //            }
            //            else
            //            {
            //                present_params.BackBufferFormat = D3DFMT_R5G6B5;
            //                g_Supervisor.cfg.colorMode16bit = 1;
            //                GameErrorContext::Log(&g_GameErrorContext, TH_ERR_SCREEN_INIT_16BITS);
            //            }
        }
        //        else if (g_Supervisor.cfg.colorMode16bit == 0)
        //        {
        //            present_params.BackBufferFormat = D3DFMT_X8R8G8B8;
        //        }
        //        else
        //        {
        //            present_params.BackBufferFormat = D3DFMT_R5G6B5;
        //        }
        if (!((g_Supervisor.cfg.opts >> GCOS_FORCE_60FPS) & 1))
        {

            //            present_params.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;
        }
        else
        {
            //            present_params.FullScreen_RefreshRateInHz = 60;
            //            present_params.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;
            //            GameErrorContext::Log(&g_GameErrorContext, TH_ERR_SET_REFRESH_RATE_60HZ);
        }

        //        if (g_Supervisor.cfg.frameskipConfig == 0)
        //        {
        //            present_params.SwapEffect = D3DSWAPEFFECT_FLIP;
        //        }
        //        else
        //        {
        //            present_params.SwapEffect = D3DSWAPEFFECT_COPY_VSYNC;
        //        }
    }
    //    else
    //    {
    //        present_params.BackBufferFormat = display_mode.Format;
    //        present_params.SwapEffect = D3DSWAPEFFECT_COPY;
    //        present_params.Windowed = 1;
    //    }
    //    present_params.BackBufferWidth = GAME_WINDOW_WIDTH;
    //    present_params.BackBufferHeight = GAME_WINDOW_HEIGHT;
    //    present_params.EnableAutoDepthStencil = true;
    //    present_params.AutoDepthStencilFormat = D3DFMT_D16;
    //    present_params.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;

    g_Supervisor.vsyncEnabled = 1;

    g_Supervisor.lockableBackbuffer = 1;
    //    memcpy(&g_Supervisor.presentParameters, &present_params, sizeof(D3DPRESENT_PARAMETERS));
    //    for (;;)
    //    {
    //        if (((g_Supervisor.cfg.opts >> GCOS_REFERENCE_RASTERIZER_MODE) & 1) != 0)
    //        {
    //            goto REFERENCE_RASTERIZER_MODE;
    //        }
    //        else
    //        {
    //            if (g_Supervisor.d3dIface->CreateDevice(0, D3DDEVTYPE_HAL, g_GameWindow.window,
    //                                                    D3DCREATE_HARDWARE_VERTEXPROCESSING, &present_params,
    //                                                    &g_Supervisor.d3dDevice) < 0)
    //            {
    //                GameErrorContext::Log(&g_GameErrorContext, TH_ERR_TL_HAL_UNAVAILABLE);
    //                if (g_Supervisor.d3dIface->CreateDevice(0, D3DDEVTYPE_HAL, g_GameWindow.window,
    //                                                        D3DCREATE_SOFTWARE_VERTEXPROCESSING, &present_params,
    //                                                        &g_Supervisor.d3dDevice) < 0)
    //                {
    //                    GameErrorContext::Log(&g_GameErrorContext, TH_ERR_HAL_UNAVAILABLE);
    //                REFERENCE_RASTERIZER_MODE:
    //                    if (g_Supervisor.d3dIface->CreateDevice(0, D3DDEVTYPE_REF, g_GameWindow.window,
    //                                                            D3DCREATE_SOFTWARE_VERTEXPROCESSING, &present_params,
    //                                                            &g_Supervisor.d3dDevice) < 0)
    //                    {
    //                        if (((g_Supervisor.cfg.opts >> GCOS_FORCE_60FPS) & 1) != 0 && !g_Supervisor.vsyncEnabled)
    //                        {
    //                            GameErrorContext::Log(&g_GameErrorContext,
    //                            TH_ERR_CANT_CHANGE_REFRESH_RATE_FORCE_VSYNC);
    //                            present_params.FullScreen_RefreshRateInHz = 0;
    //                            g_Supervisor.vsyncEnabled = 1;
    //                            present_params.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    //                            continue;
    //                        }
    //                        else
    //                        {
    //                            if (present_params.Flags == D3DPRESENTFLAG_LOCKABLE_BACKBUFFER)
    //                            {
    //                                GameErrorContext::Log(&g_GameErrorContext, TH_ERR_BACKBUFFER_NONLOCKED);
    //                                present_params.Flags = 0;
    //                                g_Supervisor.lockableBackbuffer = 0;
    //                                continue;
    //                            }
    //                            else
    //                            {
    //                                GameErrorContext::Fatal(&g_GameErrorContext, TH_ERR_D3D_INIT_FAILED);
    //                                if (g_Supervisor.d3dIface != NULL)
    //                                {
    //                                    g_Supervisor.d3dIface->Release();
    //                                    g_Supervisor.d3dIface = NULL;
    //                                }
    //                                return 1;
    //                            }
    //                        }
    //                    }
    //                    else
    //                    {
    //                        GameErrorContext::Log(&g_GameErrorContext, TH_USING_REF_MODE);
    //                        g_Supervisor.hasD3dHardwareVertexProcessing = 0;
    //                        using_d3d_hal = 0;
    //                    }
    //                }
    //                else
    //                {
    //                    GameErrorContext::Log(&g_GameErrorContext, TH_USING_HAL_MODE);
    //                    g_Supervisor.hasD3dHardwareVertexProcessing = 0;
    //                }
    //            }
    //            else
    //            {
    //                GameErrorContext::Log(&g_GameErrorContext, TH_USING_TL_HAL_MODE);
    //                g_Supervisor.hasD3dHardwareVertexProcessing = 1;
    //            }
    //            break;
    //        }
    //    }

    // Camera set up so that at z = 0.0, world coordinates map exactly to (quadrant 4) window coordinates

    half_width = (float)GAME_WINDOW_WIDTH / 2.0;
    half_height = (float)GAME_WINDOW_HEIGHT / 2.0;
    aspect_ratio = (float)GAME_WINDOW_WIDTH / (float)GAME_WINDOW_HEIGHT;
    field_of_view_y = 0.52359879; // PI / 6.0f
    camera_distance = half_height / ZUN_TANF(field_of_view_y / 2.0f);
    up.x = 0.0;
    up.y = 1.0;
    up.z = 0.0;
    at.x = half_width;
    at.y = -half_height;
    at.z = 0.0;
    eye.x = half_width;
    eye.y = -half_height;
    eye.z = -camera_distance;
    //    D3DXMatrixLookAtLH(&g_Supervisor.viewMatrix, &eye, &at, &up);

    ZunMatrix viewMatrix = createViewMatrix(eye, at, up);
    g_AnmManager->SetTransformMatrix(MATRIX_VIEW, viewMatrix);
    g_Supervisor.viewMatrix = viewMatrix;

    ZunMatrix perspectiveMatrix = perspectiveMatrixFromFOV(field_of_view_y, aspect_ratio, 100.0f, 10000.0f);
    g_AnmManager->SetTransformMatrix(MATRIX_PROJECTION, perspectiveMatrix);
    g_Supervisor.projectionMatrix = perspectiveMatrix;
    g_Supervisor.SetProjectionFrustum(perspectiveMatrix * viewMatrix);

    //    D3DXMatrixPerspectiveFovLH(&g_Supervisor.projectionMatrix, field_of_view_y, aspect_ratio, 100.0, 10000.0);
    //    g_Supervisor.d3dDevice->SetTransform(D3DTS_VIEW, &g_Supervisor.viewMatrix);
    //    g_Supervisor.d3dDevice->SetTransform(D3DTS_PROJECTION, &g_Supervisor.projectionMatrix);
    g_Supervisor.viewport.Get();

    //    g_Supervisor.d3dDevice->GetDeviceCaps(&g_Supervisor.d3dCaps);
    //    if (((((g_Supervisor.cfg.opts >> GCOS_USE_D3D_HW_TEXTURE_BLENDING) & 1) == 0) &&
    //         ((g_Supervisor.d3dCaps.TextureOpCaps & D3DTEXOPCAPS_ADD) == 0)))
    //    {
    //        GameErrorContext::Log(&g_GameErrorContext, TH_ERR_NO_SUPPORT_FOR_D3DTEXOPCAPS_ADD);
    //        g_Supervisor.cfg.opts = g_Supervisor.cfg.opts | (1 << GCOS_USE_D3D_HW_TEXTURE_BLENDING);
    //    }
    //    if (g_Supervisor.ShouldRunAt60Fps() &&
    //        ((g_Supervisor.d3dCaps.PresentationIntervals & D3DPRESENT_INTERVAL_IMMEDIATE) == 0))
    //    {
    //        GameErrorContext::Log(&g_GameErrorContext, TH_ERR_CANT_FORCE_60FPS_NO_ASYNC_FLIP);
    //        g_Supervisor.cfg.opts = g_Supervisor.cfg.opts & ~(1 << GCOS_FORCE_60FPS);
    //    }
    //    if ((((g_Supervisor.cfg.opts >> GCOS_FORCE_16BIT_COLOR_MODE) & 1) == 0) && (using_d3d_hal != 0))
    //    {
    //        if (g_Supervisor.d3dIface->CheckDeviceFormat(0, D3DDEVTYPE_HAL, present_params.BackBufferFormat, 0,
    //                                                     D3DRTYPE_TEXTURE, D3DFMT_A8R8G8B8) == 0)
    //        {
    //            g_Supervisor.colorMode16Bits = 1;
    //        }
    //        else
    //        {
    //            g_Supervisor.colorMode16Bits = 0;
    //            g_Supervisor.cfg.opts = g_Supervisor.cfg.opts | (1 << GCOS_FORCE_16BIT_COLOR_MODE);
    //            GameErrorContext::Log(&g_GameErrorContext, TH_ERR_D3DFMT_A8R8G8B8_UNSUPPORTED);
    //        }
    //    }
    InitD3dDevice();
    ScreenEffect::SetViewport(0);
    g_GameWindow.isAppClosing = 0;
    g_Supervisor.lastFrameTime = 0;
    g_Supervisor.framerateMultiplier = 0.0;
    return ZUN_SUCCESS;
}

void GameWindow::InitD3dDevice(void)
{
    AnmManager *anm1;
    AnmManager *anm2;
    AnmManager *anm3;
    AnmManager *anm4;

    g_GfxBackend->Enable(CAPS_BLEND);

    g_GfxBackend->SetBlendMode(BLEND_INV_SRC_ALPHA);

    if (((g_Supervisor.cfg.opts >> GCOS_TURN_OFF_DEPTH_TEST) & 1) == 0)
    {
        g_GfxBackend->Enable(CAPS_DEPTH_TEST);
        g_AnmManager->SetDepthMask(true);
        g_AnmManager->SetDepthFunc(DEPTH_FUNC_LEQUAL);
    }

    g_AnmManager->SetFogColor(0xFF'A0'A0'A0);
    g_AnmManager->SetFogRange(1'000.0f, 5'000.0f);

    // All of these are set per texture object in OpenGL (and also most are defaults)
    //    g_Supervisor.d3dDevice->SetTextureStageState(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
    //    g_Supervisor.d3dDevice->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
    //    g_Supervisor.d3dDevice->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
    //    g_Supervisor.d3dDevice->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
    //    g_Supervisor.d3dDevice->SetTextureStageState(0, D3DTSS_ADDRESSW, D3DTADDRESS_CLAMP);
    //    g_Supervisor.d3dDevice->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
    //    g_Supervisor.d3dDevice->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
    if (g_AnmManager != NULL)
    {
        anm1 = g_AnmManager;
        anm1->currentBlendMode = 0xff;
        anm4 = g_AnmManager;
        anm4->currentTextureHandle = 0;
    }
    g_Stage.skyFogNeedsSetup = 1;
    return;
}
