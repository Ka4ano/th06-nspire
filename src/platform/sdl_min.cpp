/* Minimal SDL2 surface that the th06 port still needs at link time.
 * Everything here is backed by the Nspire platform layer. */

#include <SDL2/SDL.h>
#include <SDL2/SDL_messagebox.h>
#include <SDL2/SDL_events.h>
#include <SDL2/SDL_gamecontroller.h>
#include <SDL2/SDL_timer.h>

#include "nsp_platform.h"

int SDL_Init(u32 flags)
{
    (void)flags;
    nsp_platform_init();
    return 0;
}

int SDL_InitSubSystem(u32 flags)
{
    (void)flags;
    return 0;
}

void SDL_Quit(void)
{
}

void SDL_QuitSubSystem(u32 flags)
{
    (void)flags;
}

u32 SDL_GetTicks(void)
{
    return nsp_millis();
}

u64 SDL_GetTicks64(void)
{
    return (u64)nsp_millis();
}

void SDL_Delay(u32 ms)
{
    nsp_delay_ms(ms);
}

int SDL_PollEvent(SDL_Event *event)
{
    (void)event;
    return 0;
}

const char *SDL_GetError(void)
{
    return "";
}

int SDL_ShowCursor(int toggle)
{
    (void)toggle;
    return 0;
}

extern "C" int SDL_ShowSimpleMessageBox(Uint32 flags, const char *title, const char *message, void *window)
{
    (void)flags;
    (void)window;
    nsp_msgbox(title != NULL ? title : "ntouhou", message != NULL ? message : "");
    return 0;
}

extern "C" int SDL_ShowMessageBox(const SDL_MessageBoxData *data, int *buttonid)
{
    (void)data;
    (void)buttonid;
    return 0;
}

extern "C" void SDL_GameControllerClose(SDL_GameController *controller)
{
    (void)controller;
}

extern "C" SDL_GameController *SDL_GameControllerOpen(int index)
{
    (void)index;
    return NULL;
}

extern "C" int SDL_NumJoysticks(void)
{
    return 0;
}

extern "C" int SDL_IsGameController(int index)
{
    (void)index;
    return 0;
}

extern "C" Uint8 SDL_GameControllerGetButton(SDL_GameController *controller, SDL_GameControllerButton button)
{
    (void)controller;
    (void)button;
    return 0;
}

extern "C" const char *SDL_GameControllerNameForIndex(int index)
{
    (void)index;
    return "";
}

void SDL_StartTextInput(void)
{
}

void SDL_StopTextInput(void)
{
}

const u8 *SDL_GetKeyboardState(int *numkeys)
{
    static const u8 empty[512] = {0};
    if (numkeys != NULL)
    {
        *numkeys = 512;
    }
    return empty;
}
