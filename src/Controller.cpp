#include "Controller.hpp"

#include "Supervisor.hpp"
#include "platform/nsp_platform.h"
#include "utils.hpp"

#include <cstring>

/* Ported input layer: the original file read SDL's keyboard state and SDL
 * game controllers. On the Nspire we have a keypad plus the capacitive
 * touchpad, so nsp_raw_input() (platform/nsp_platform.cpp) does the hardware
 * work and this file only maps it to TouhouButtons. */

static u8 g_ControllerData[SDL_CONTROLLER_BUTTON_MAX];

u16 Controller::GetJoystickCaps(void)
{
    return 0;
}

u32 Controller::SetButtonFromControllerInputs(u16 *outButtons, i16 controllerButtonToTest,
                                              enum TouhouButton touhouButton, SDL_GameController *controller)
{
    (void)outButtons;
    (void)controllerButtonToTest;
    (void)touhouButton;
    (void)controller;
    return 0;
}

u32 Controller::SetButtonFromDirectInputJoystate(u16 *outButtons, i16 controllerButtonToTest,
                                                 enum TouhouButton touhouButton, const u8 *inputButtons)
{
    (void)outButtons;
    (void)controllerButtonToTest;
    (void)touhouButton;
    (void)inputButtons;
    return 0;
}

u16 Controller::GetControllerInput(u16 buttons)
{
    return buttons;
}

const u8 *Controller::GetControllerState()
{
    memset(g_ControllerData, 0, sizeof(g_ControllerData));
    return g_ControllerData;
}

u16 Controller::GetInput(void)
{
    u16 raw = nsp_raw_input();
    u16 buttons = 0;

    if ((raw & NSP_IN_UP) != 0)
    {
        buttons |= TH_BUTTON_UP;
    }
    if ((raw & NSP_IN_DOWN) != 0)
    {
        buttons |= TH_BUTTON_DOWN;
    }
    if ((raw & NSP_IN_LEFT) != 0)
    {
        buttons |= TH_BUTTON_LEFT;
    }
    if ((raw & NSP_IN_RIGHT) != 0)
    {
        buttons |= TH_BUTTON_RIGHT;
    }
    if ((raw & NSP_IN_SHOOT) != 0)
    {
        buttons |= TH_BUTTON_SHOOT;
    }
    if ((raw & NSP_IN_BOMB) != 0)
    {
        buttons |= TH_BUTTON_BOMB;
    }
    if ((raw & NSP_IN_FOCUS) != 0)
    {
        buttons |= TH_BUTTON_FOCUS;
    }
    if ((raw & NSP_IN_MENU) != 0 || (raw & NSP_IN_PAUSE) != 0)
    {
        buttons |= TH_BUTTON_MENU;
    }
    if ((raw & NSP_IN_SKIP) != 0)
    {
        buttons |= TH_BUTTON_SKIP;
    }
    if ((raw & NSP_IN_ENTER) != 0)
    {
        buttons |= TH_BUTTON_ENTER;
    }

    return buttons;
}

void Controller::ResetKeyboard(void)
{
}
