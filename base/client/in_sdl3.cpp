/*
 * in_sdl3.cpp -- SDL3 keyboard, mouse and gamepad input backend.
 *
 * The legacy input API and command/movement logic remain intact.  Only the
 * device/event layer has been replaced with SDL3, so gameplay code continues
 * to see the original Quake key numbers and usercmd_t movement paths.
 */

#include <stdint.h>
#include <string.h>
#include <math.h>

#include <SDL3/SDL.h>

#include "client.h"
#include "dk_menu.h"
#include "dk_gce_main.h"
#include "input.h"

extern void AppActivate(int fActive, int minimize);

extern cvar_t* vid_fullscreen;

#define JOY_ABSOLUTE_AXIS   0x00000000U
#define JOY_RELATIVE_AXIS   0x00000010U
#define JOY_MAX_AXES        6
#define JOY_AXIS_X          0
#define JOY_AXIS_Y          1
#define JOY_AXIS_Z          2
#define JOY_AXIS_R          3
#define JOY_AXIS_U          4
#define JOY_AXIS_V          5

enum _ControlList
{
    AxisNada = 0,
    AxisForward,
    AxisLook,
    AxisSide,
    AxisTurn,
    AxisUp
};

static uint32_t dwAxisMap[JOY_MAX_AXES];
static uint32_t dwControlMap[JOY_MAX_AXES];
static uint32_t joy_raw_values[JOY_MAX_AXES];
static uint32_t *pdwRawValue[JOY_MAX_AXES];

cvar_t *in_mouse;
cvar_t *in_joystick;

cvar_t *joy_name;
cvar_t *joy_advanced;
cvar_t *joy_advaxisx;
cvar_t *joy_advaxisy;
cvar_t *joy_advaxisz;
cvar_t *joy_advaxisr;
cvar_t *joy_advaxisu;
cvar_t *joy_advaxisv;
cvar_t *joy_forwardthreshold;
cvar_t *joy_sidethreshold;
cvar_t *joy_pitchthreshold;
cvar_t *joy_yawthreshold;
cvar_t *joy_forwardsensitivity;
cvar_t *joy_sidesensitivity;
cvar_t *joy_pitchsensitivity;
cvar_t *joy_yawsensitivity;
cvar_t *joy_upthreshold;
cvar_t *joy_upsensitivity;

static bool joy_avail;
static bool joy_advancedinit;
static cvar_t *joy_rumble;
static cvar_t *in_initjoy;
static bool joy_rescan;
static bool joy_suppress_held;
static bool joy_motor_active;
static cvar_t *joy_swapsticks;

static SDL_Gamepad *joy_gamepad;
static SDL_JoystickID joy_instance_id;

static SDL_Window *g_sdl_window;
static bool g_sdl_initialized;

static bool mouseactive;
static bool mouseinitialized;
qboolean in_appactive;
static int mouse_buttons = 3;
static int mouse_oldbuttonstate;
static int mouse_x;
static int mouse_y;
static int old_mouse_x;
static int old_mouse_y;
static int mx_accum;
static int my_accum;

qboolean mlooking;
cvar_t *m_filter;
cvar_t *v_centermove;
cvar_t *v_centerspeed;

static const SDL_GamepadButton joy_buttons[] =
{
    SDL_GAMEPAD_BUTTON_SOUTH,
    SDL_GAMEPAD_BUTTON_EAST,
    SDL_GAMEPAD_BUTTON_WEST,
    SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_BACK,
    SDL_GAMEPAD_BUTTON_GUIDE,
    SDL_GAMEPAD_BUTTON_START,
    SDL_GAMEPAD_BUTTON_LEFT_STICK,
    SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
    SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    SDL_GAMEPAD_BUTTON_MISC1,
    SDL_GAMEPAD_BUTTON_MISC2,
    SDL_GAMEPAD_BUTTON_MISC3,
    SDL_GAMEPAD_BUTTON_MISC4,
    SDL_GAMEPAD_BUTTON_MISC5,
    SDL_GAMEPAD_BUTTON_MISC6,
    SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1,
    SDL_GAMEPAD_BUTTON_LEFT_PADDLE1,
    SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2,
    SDL_GAMEPAD_BUTTON_LEFT_PADDLE2,
    SDL_GAMEPAD_BUTTON_TOUCHPAD
};

#define JOY_MAPPED_BUTTONS ((int)(sizeof(joy_buttons) / sizeof(joy_buttons[0])))

static unsigned IN_EventTime(void)
{
    return Sys_Milliseconds();
}

static int IN_MapScancode(SDL_Scancode scancode)
{
    if (scancode >= SDL_SCANCODE_A && scancode <= SDL_SCANCODE_Z)
        return 'a' + ((int)scancode - (int)SDL_SCANCODE_A);

    if (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_9)
        return '1' + ((int)scancode - (int)SDL_SCANCODE_1);

    switch (scancode)
    {
    case SDL_SCANCODE_0: return '0';
    case SDL_SCANCODE_MINUS: return '-';
    case SDL_SCANCODE_EQUALS: return '=';
    case SDL_SCANCODE_LEFTBRACKET: return '[';
    case SDL_SCANCODE_RIGHTBRACKET: return ']';
    case SDL_SCANCODE_SEMICOLON: return ';';
    case SDL_SCANCODE_APOSTROPHE: return '\'';
    case SDL_SCANCODE_GRAVE: return '`';
    case SDL_SCANCODE_BACKSLASH:
    case SDL_SCANCODE_NONUSBACKSLASH: return '\\';
    case SDL_SCANCODE_COMMA: return ',';
    case SDL_SCANCODE_PERIOD: return '.';
    case SDL_SCANCODE_SLASH: return '/';
    case SDL_SCANCODE_KP_MULTIPLY: return '*';
    case SDL_SCANCODE_SPACE: return K_SPACE;
    case SDL_SCANCODE_TAB: return K_TAB;
    case SDL_SCANCODE_RETURN: return K_ENTER;
    case SDL_SCANCODE_ESCAPE: return K_ESCAPE;
    case SDL_SCANCODE_BACKSPACE: return K_BACKSPACE;
    case SDL_SCANCODE_UP: return K_UPARROW;
    case SDL_SCANCODE_DOWN: return K_DOWNARROW;
    case SDL_SCANCODE_LEFT: return K_LEFTARROW;
    case SDL_SCANCODE_RIGHT: return K_RIGHTARROW;
    case SDL_SCANCODE_LALT:
    case SDL_SCANCODE_RALT: return K_ALT;
    case SDL_SCANCODE_LCTRL:
    case SDL_SCANCODE_RCTRL: return K_CTRL;
    case SDL_SCANCODE_LSHIFT:
    case SDL_SCANCODE_RSHIFT: return K_SHIFT;
    case SDL_SCANCODE_F1: return K_F1;
    case SDL_SCANCODE_F2: return K_F2;
    case SDL_SCANCODE_F3: return K_F3;
    case SDL_SCANCODE_F4: return K_F4;
    case SDL_SCANCODE_F5: return K_F5;
    case SDL_SCANCODE_F6: return K_F6;
    case SDL_SCANCODE_F7: return K_F7;
    case SDL_SCANCODE_F8: return K_F8;
    case SDL_SCANCODE_F9: return K_F9;
    case SDL_SCANCODE_F10: return K_F10;
    case SDL_SCANCODE_F11: return K_F11;
    case SDL_SCANCODE_F12: return K_F12;
    case SDL_SCANCODE_PAUSE: return K_PAUSE;
    case SDL_SCANCODE_INSERT: return K_INS;
    case SDL_SCANCODE_DELETE: return K_DEL;
    case SDL_SCANCODE_HOME: return K_HOME;
    case SDL_SCANCODE_END: return K_END;
    case SDL_SCANCODE_PAGEUP: return K_PGUP;
    case SDL_SCANCODE_PAGEDOWN: return K_PGDN;
    case SDL_SCANCODE_KP_7: return K_KP_HOME;
    case SDL_SCANCODE_KP_8: return K_KP_UPARROW;
    case SDL_SCANCODE_KP_9: return K_KP_PGUP;
    case SDL_SCANCODE_KP_4: return K_KP_LEFTARROW;
    case SDL_SCANCODE_KP_5: return K_KP_5;
    case SDL_SCANCODE_KP_6: return K_KP_RIGHTARROW;
    case SDL_SCANCODE_KP_1: return K_KP_END;
    case SDL_SCANCODE_KP_2: return K_KP_DOWNARROW;
    case SDL_SCANCODE_KP_3: return K_KP_PGDN;
    case SDL_SCANCODE_KP_ENTER: return K_KP_ENTER;
    case SDL_SCANCODE_KP_0: return K_KP_INS;
    case SDL_SCANCODE_KP_PERIOD: return K_KP_DEL;
    case SDL_SCANCODE_KP_DIVIDE: return K_KP_SLASH;
    case SDL_SCANCODE_KP_MINUS: return K_KP_MINUS;
    case SDL_SCANCODE_KP_PLUS: return K_KP_PLUS;
    default: break;
    }

    return 0;
}

static void IN_KeyEvent(const SDL_KeyboardEvent *event)
{
    int key;

    if (event == NULL)
        return;

    key = IN_MapScancode(event->scancode);
    if (!key)
        return;

    if (event->down && event->scancode == SDL_SCANCODE_RETURN &&
        (event->mod & SDL_KMOD_ALT))
    {
        if (vid_fullscreen != NULL)
            Cvar_SetValue("vid_fullscreen", !vid_fullscreen->value);
        return;
    }

    Key_Event(key, event->down ? true : false, IN_EventTime());
}

void IN_MLookDown(void)
{
    mlooking = true;
}

void IN_MLookUp(void)
{
    mlooking = false;
    if (!freelook->value && lookspring->value)
        IN_CenterView();
}

enum { PadLT = JOY_MAPPED_BUTTONS, PadRT, PadUp, PadRight, PadDown, PadLeft, PadCount };
static_assert(PadRT < 28, "Trigger keys must precede the hat");
static bool pad_down[PadCount];
static int pad_key[PadCount];

static int IN_PadKey(int slot)
{
    if (slot < 4) return K_JOY1 + slot;
    if (slot >= PadUp) return K_AUX29 + slot - PadUp;
    return K_AUX1 + slot;
}

const char *IN_GamepadKeyName(int key)
{
    static const char *names[PadCount] = {
        "South", "East", "West", "North", "Back", "Guide", "Start",
        "Left stick", "Right stick", "Left bumper", "Right bumper", "Misc 1", "Misc 2",
        "Misc 3", "Misc 4", "Misc 5", "Misc 6", "R paddle 1", "L paddle 1",
        "R paddle 2", "L paddle 2", "Touchpad", "Left trigger", "Right trigger",
        "D-pad up", "D-pad right", "D-pad down", "D-pad left"
    };
    if (joy_gamepad && key >= K_JOY1 && key <= K_JOY4)
    {
        switch (SDL_GetGamepadButtonLabel(joy_gamepad, joy_buttons[key - K_JOY1]))
        {
        case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
        case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
        case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
        case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
        case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "Cross";
        case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "Circle";
        case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "Square";
        case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "Triangle";
        default: break;
        }
    }
    for (int i = 0; i < PadCount; ++i)
        if (IN_PadKey(i) == key) return names[i];
    return "Joystick";
}

static void IN_PadRelease(int slot)
{
    int key = pad_key[slot];
    pad_key[slot] = 0;
    if (key > 0)
        Key_Event(key, false, IN_EventTime());
    else if (key == -K_MOUSE1 && DKM_InMenu())
        DKM_Key(K_MOUSE1, false);
}

static void IN_ResetGamepad()
{
    for (int i = 0; i < PadCount; ++i)
        IN_PadRelease(i);
    joy_suppress_held = true;
    if (joy_gamepad && joy_motor_active)
        SDL_RumbleGamepad(joy_gamepad, 0, 0, 0);
    joy_motor_active = false;
}

void IN_GamepadRumble(float low, float high, unsigned duration)
{
    if (!joy_gamepad || !in_appactive || !in_joystick->value ||
        cls.key_dest != key_game || cls.state != ca_active || !joy_rumble->value)
        return;
    float gain = SDL_clamp(joy_rumble->value, 0.0f, 1.0f);
    joy_motor_active = SDL_RumbleGamepad(joy_gamepad,
        (Uint16)(65535 * gain * SDL_clamp(low, 0.0f, 1.0f)),
        (Uint16)(65535 * gain * SDL_clamp(high, 0.0f, 1.0f)), duration);
}

static void IN_CloseGamepad()
{
    IN_ResetGamepad();
    if (joy_gamepad)
        SDL_CloseGamepad(joy_gamepad);
    joy_gamepad = NULL;
    joy_instance_id = 0;
    joy_avail = false;
}

static bool IN_OpenGamepadByID(SDL_JoystickID instance_id)
{
    SDL_Gamepad *gamepad;
    const char *name;

    if (joy_gamepad != NULL)
        return true;

    gamepad = SDL_OpenGamepad(instance_id);
    if (gamepad == NULL)
        return false;

    joy_gamepad = gamepad;
    joy_instance_id = SDL_GetGamepadID(gamepad);
    joy_avail = true;
    joy_suppress_held = true;
    joy_advancedinit = false;

    name = SDL_GetGamepadName(gamepad);
    if (name != NULL)
    {
        Com_Printf("\nSDL3 gamepad detected: %s\n\n", name);
        if (joy_name != NULL && strcmp(joy_name->string, "joystick") == 0)
            Cvar_Set("joy_name", name);
    }

    return true;
}

static bool IN_OpenFirstGamepad(void)
{
    SDL_JoystickID *ids;
    int count;
    bool result;

    ids = SDL_GetGamepads(&count);
    if (ids == NULL || count <= 0)
    {
        if (ids != NULL)
            SDL_free(ids);
        return false;
    }

    result = false;
    for (int i = 0; i < count && !result; ++i)
        result = IN_OpenGamepadByID(ids[i]);
    SDL_free(ids);
    return result;
}

static void IN_UpdateGamepadAxes(void)
{
    Sint16 value;

    if (!joy_gamepad)
        return;

    value = SDL_GetGamepadAxis(joy_gamepad, SDL_GAMEPAD_AXIS_LEFTX);
    joy_raw_values[JOY_AXIS_X] = (uint32_t)((int)value + 32768);

    value = SDL_GetGamepadAxis(joy_gamepad, SDL_GAMEPAD_AXIS_LEFTY);
    joy_raw_values[JOY_AXIS_Y] = (uint32_t)((int)value + 32768);

    value = SDL_GetGamepadAxis(joy_gamepad, SDL_GAMEPAD_AXIS_RIGHTX);
    joy_raw_values[JOY_AXIS_R] = (uint32_t)((int)value + 32768);

    value = SDL_GetGamepadAxis(joy_gamepad, SDL_GAMEPAD_AXIS_RIGHTY);
    joy_raw_values[JOY_AXIS_U] = (uint32_t)((int)value + 32768);

    joy_raw_values[JOY_AXIS_Z] = 32768 + SDL_GetGamepadAxis(joy_gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    joy_raw_values[JOY_AXIS_V] = 32768 + SDL_GetGamepadAxis(joy_gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
}

static void IN_HandleGamepadRemoved(SDL_JoystickID instance_id)
{
    if (joy_gamepad != NULL && joy_instance_id == instance_id)
    {
        IN_CloseGamepad();
        joy_rescan = true;
    }
}

static void IN_PadChange(int slot, bool down)
{
    if (pad_down[slot] == down) return;
    pad_down[slot] = down;
    if (!down) { IN_PadRelease(slot); return; }
    if (joy_suppress_held || !in_appactive || !in_joystick->value) return;

    int key = IN_PadKey(slot);
    if (cls.key_dest == key_menu)
    {
        if (!DKM_CapturingPad())
        {
            if (slot == SDL_GAMEPAD_BUTTON_SOUTH) key = K_MOUSE1;
            else if (slot == SDL_GAMEPAD_BUTTON_EAST) key = K_ESCAPE;
            else if (slot == SDL_GAMEPAD_BUTTON_START) key = 'r';
            else if (slot == PadUp) key = K_UPARROW;
            else if (slot == PadDown) key = K_DOWNARROW;
        }
        pad_key[slot] = -key;
        DKM_Key(key, true);
    }
    else if (cls.key_dest == key_game)
    {
        if (keybindings[key] && !SDL_strcasecmp(keybindings[key], "menu_main"))
            key = K_ESCAPE;
        pad_key[slot] = key;
        Key_Event(key, true, IN_EventTime());
    }
}

static int IN_ButtonSlot(SDL_GamepadButton button)
{
    for (int i = 0; i < JOY_MAPPED_BUTTONS; ++i)
        if (joy_buttons[i] == button) return i;
    switch (button)
    {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return PadUp;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return PadRight;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return PadDown;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return PadLeft;
    default: return -1;
    }
}

static void IN_Trigger(int slot, Sint16 value)
{
    IN_PadChange(slot, value > (pad_down[slot] ? 10000 : 16000));
}

static void IN_PumpEventsInternal(void)
{
    SDL_Event event;

    while (SDL_PollEvent(&event))
    {
        switch (event.type)
        {
        case SDL_EVENT_QUIT:
            Com_Quit();
            break;

        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            IN_KeyEvent(&event.key);
            break;

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        {
            int index;
            int mask;
            switch (event.button.button)
            {
            case SDL_BUTTON_LEFT:   index = 0; break;
            case SDL_BUTTON_RIGHT:  index = 1; break;
            case SDL_BUTTON_MIDDLE: index = 2; break;
            default: index = -1; break;
            }
            if (index >= 0)
            {
                mask = 1 << index;
                if (!(mouse_oldbuttonstate & mask))
                    Key_Event(K_MOUSE1 + index, true, IN_EventTime());
                mouse_oldbuttonstate |= mask;
            }
            break;
        }

        case SDL_EVENT_MOUSE_BUTTON_UP:
        {
            int index;
            int mask;
            switch (event.button.button)
            {
            case SDL_BUTTON_LEFT:   index = 0; break;
            case SDL_BUTTON_RIGHT:  index = 1; break;
            case SDL_BUTTON_MIDDLE: index = 2; break;
            default: index = -1; break;
            }
            if (index >= 0)
            {
                mask = 1 << index;
                if (mouse_oldbuttonstate & mask)
                    Key_Event(K_MOUSE1 + index, false, IN_EventTime());
                mouse_oldbuttonstate &= ~mask;
            }
            break;
        }

        case SDL_EVENT_MOUSE_WHEEL:
            if (event.wheel.y > 0.0f)
            {
                Key_Event(K_MWHEELUP, true, IN_EventTime());
                Key_Event(K_MWHEELUP, false, IN_EventTime());
            }
            else if (event.wheel.y < 0.0f)
            {
                Key_Event(K_MWHEELDOWN, true, IN_EventTime());
                Key_Event(K_MWHEELDOWN, false, IN_EventTime());
            }
            break;

        case SDL_EVENT_WINDOW_FOCUS_LOST:
            IN_Activate(false);
            AppActivate(false, false);
            break;

        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            IN_Activate(true);
            AppActivate(true, false);
            break;

        case SDL_EVENT_GAMEPAD_ADDED:
            if (in_initjoy && in_initjoy->value && in_joystick->value)
                IN_OpenGamepadByID(event.gdevice.which);
            break;

        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            if (joy_gamepad && event.gbutton.which == joy_instance_id)
            {
                int slot = IN_ButtonSlot((SDL_GamepadButton)event.gbutton.button);
                if (slot >= 0) IN_PadChange(slot, event.gbutton.down);
            }
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (joy_gamepad && event.gaxis.which == joy_instance_id)
            {
                if (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER)
                    IN_Trigger(PadLT, event.gaxis.value);
                if (event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
                    IN_Trigger(PadRT, event.gaxis.value);
            }
            break;
        case SDL_EVENT_GAMEPAD_REMAPPED:
            if (event.gdevice.which == joy_instance_id) IN_ResetGamepad();
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            IN_HandleGamepadRemoved(event.gdevice.which);
            break;

        default:
            break;
        }
    }
}

void IN_PumpEvents(void)
{
    if (!g_sdl_initialized)
        return;
    IN_PumpEventsInternal();
}

void IN_SetSDLWindow(SDL_Window *window)
{
    g_sdl_window = window;
}

void IN_ActivateMouse(void)
{
    if (!mouseinitialized || g_sdl_window == NULL || !in_mouse->value)
    {
        mouseactive = false;
        return;
    }

    /* Always reassert the gameplay mouse state.  SDL/window managers can
       restore a visible cursor or drop the grab during a menu transition,
       even though our local mouseactive flag is still set. */
    if (!SDL_GetWindowMouseGrab(g_sdl_window))
    {
        if (!SDL_SetWindowMouseGrab(g_sdl_window, true))
            Com_Printf("SDL3: failed to grab mouse window: %s\n", SDL_GetError());
    }

    if (!SDL_GetWindowRelativeMouseMode(g_sdl_window))
    {
        if (!SDL_SetWindowRelativeMouseMode(g_sdl_window, true))
        {
            Com_Printf("SDL3: failed to enable relative mouse mode: %s\n", SDL_GetError());
            mouseactive = false;
            return;
        }

        SDL_WarpMouseInWindow(g_sdl_window, (float)viddef.width * 0.5f,
                              (float)viddef.height * 0.5f);

        old_mouse_x = old_mouse_y = 0;
        mouse_x = mouse_y = 0;
        mx_accum = my_accum = 0;
    }

    SDL_HideCursor();
    mouseactive = true;
}

qboolean IN_HandleSetCursor(void)
{
    if (g_sdl_window == NULL)
        return false;

    if (!mouseactive)
        return false;

    SDL_HideCursor();
    return true;
}

void IN_DeactivateMouse(void)
{
    if (!mouseinitialized)
        return;

    if (g_sdl_window != NULL)
    {
        SDL_SetWindowRelativeMouseMode(g_sdl_window, false);
        SDL_SetWindowMouseGrab(g_sdl_window, false);
    }

    mouseactive = false;

    /* In an active fullscreen game/menu state the OS cursor must remain
       hidden.  Show it only when the application has actually lost focus or
       when running windowed. */
    if (vid_fullscreen != NULL && vid_fullscreen->value != 0.0f && in_appactive)
        SDL_HideCursor();
    else
        SDL_ShowCursor();
}

static void IN_StartupMouse(void)
{
    cvar_t *cv;

    cv = Cvar_Get("in_initmouse", "1", CVAR_NOSET);
    if (!cv->value)
        return;

    mouseinitialized = true;
    mouse_buttons = 3;
}

static void IN_MouseMoveMenu(void)
{
    float x;
    float y;

    if (g_sdl_window == NULL)
        return;

    SDL_GetMouseState(&x, &y);
    DKM_MousePos((int)x, (int)y);
}

static void IN_MouseMove(usercmd_t *cmd)
{
    float fmx;
    float fmy;
    int mx;
    int my;
    static int zerocount;

    if (cls.key_dest == key_menu)
    {
        IN_MouseMoveMenu();
        return;
    }

    if (!mouseactive)
        return;

    fmx = 0.0f;
    fmy = 0.0f;
    if (g_sdl_window != NULL)
        SDL_GetRelativeMouseState(&fmx, &fmy);

    mx = (int)fmx;
    my = (int)fmy;

    if (CIN_GCE_MouseMove(mx, my) == 1)
        return;

    DKM_MouseMove(mx, my);

    if ((mx == 0) && (my == 0))
    {
        zerocount++;
        if (zerocount == 1)
        {
            mx = old_mouse_x;
            my = old_mouse_y;
        }
    }
    else
    {
        zerocount = 0;
    }

    if (!mx && !my)
        return;

    if (m_filter->value)
    {
        mouse_x = (mx + old_mouse_x) / 2;
        mouse_y = (my + old_mouse_y) / 2;
    }
    else
    {
        mouse_x = mx;
        mouse_y = my;
    }

    old_mouse_x = mx;
    old_mouse_y = my;

    mouse_x = (int)(mouse_x * sensitivity->value);
    mouse_y = (int)(mouse_y * sensitivity->value);

    if ((in_strafe.state & 1) || (lookstrafe->value && mlooking))
        cmd->sidemove += m_side->value * mouse_x;
    else
        cl.viewangles.y -= m_yaw->value * mouse_x;

    if ((mlooking || freelook->value) && !(in_strafe.state & 1))
        cl.viewangles.x += m_pitch->value * mouse_y;
    else
        cmd->forwardmove -= m_forward->value * mouse_y;
}

static uint32_t *RawValuePointer(int axis)
{
    if (axis < 0 || axis >= JOY_MAX_AXES)
        return &joy_raw_values[JOY_AXIS_Z];
    return &joy_raw_values[axis];
}

static void Joy_AdvancedUpdate_f(void)
{
    int i;
    uint32_t dwTemp;

    for (i = 0; i < JOY_MAX_AXES; i++)
    {
        dwAxisMap[i] = AxisNada;
        dwControlMap[i] = JOY_ABSOLUTE_AXIS;
        pdwRawValue[i] = RawValuePointer(i);
    }

    if (joy_advanced->value == 0.0)
    {
        dwAxisMap[JOY_AXIS_X] = AxisSide;
        dwAxisMap[JOY_AXIS_R] = AxisTurn;
        dwAxisMap[JOY_AXIS_U] = AxisLook;
        dwAxisMap[JOY_AXIS_Y] = AxisForward;
    }
    else
    {
        if (strcmp(joy_name->string, "joystick") != 0)
            Com_Printf("\n%s configured\n\n", joy_name->string);

        dwTemp = (uint32_t)joy_advaxisx->value;
        dwAxisMap[JOY_AXIS_X] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_X] = dwTemp & JOY_RELATIVE_AXIS;

        dwTemp = (uint32_t)joy_advaxisy->value;
        dwAxisMap[JOY_AXIS_Y] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_Y] = dwTemp & JOY_RELATIVE_AXIS;

        dwTemp = (uint32_t)joy_advaxisz->value;
        dwAxisMap[JOY_AXIS_Z] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_Z] = dwTemp & JOY_RELATIVE_AXIS;

        dwTemp = (uint32_t)joy_advaxisr->value;
        dwAxisMap[JOY_AXIS_R] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_R] = dwTemp & JOY_RELATIVE_AXIS;

        dwTemp = (uint32_t)joy_advaxisu->value;
        dwAxisMap[JOY_AXIS_U] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_U] = dwTemp & JOY_RELATIVE_AXIS;

        dwTemp = (uint32_t)joy_advaxisv->value;
        dwAxisMap[JOY_AXIS_V] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_V] = dwTemp & JOY_RELATIVE_AXIS;
    }
}

void IN_StartupJoystick(void)
{
    in_initjoy = Cvar_Get("in_initjoy", "1", CVAR_NOSET);
    joy_rescan = true;
}

static void IN_PadDefaults()
{
    const char *defaults[PadCount] = {
        "+moveup", "+movedown", "+use", "weapnext", "scoreboard", NULL, "menu_main",
        "+speed", "centerview", "weapprev", "weapnext", NULL, NULL, NULL, NULL, NULL, NULL,
        NULL, NULL, NULL, NULL, NULL, "+use", "+attack", "sidekick_come",
        "hud_next", "hud_use", "hud_prev"
    };
    if (Cvar_Get("joy_defaults_installed", "0", CVAR_ARCHIVE)->value) return;
    for (int i = 0; i < PadCount; ++i)
        if (defaults[i] && !keybindings[IN_PadKey(i)])
            Key_SetBinding(IN_PadKey(i), defaults[i]);
    Cvar_SetValue("joy_defaults_installed", 1);
}

void IN_Commands(void)
{
    if (!g_sdl_initialized || !in_initjoy || !in_initjoy->value) return;
    if (!in_joystick->value)
    {
        if (joy_gamepad) IN_CloseGamepad();
        joy_rescan = true;
        return;
    }
    if (joy_rescan)
    {
        joy_rescan = false;
        if (!joy_gamepad) IN_OpenFirstGamepad();
    }
    if (!joy_gamepad || !in_appactive) return;
    if (joy_suppress_held)
    {
        for (int button = 0; button < SDL_GAMEPAD_BUTTON_COUNT; ++button)
        {
            int slot = IN_ButtonSlot((SDL_GamepadButton)button);
            if (slot >= 0)
                pad_down[slot] = SDL_GetGamepadButton(joy_gamepad, (SDL_GamepadButton)button);
        }
        pad_down[PadLT] = SDL_GetGamepadAxis(joy_gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 10000;
        pad_down[PadRT] = SDL_GetGamepadAxis(joy_gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 10000;
        joy_suppress_held = false;
    }
    if (cls.key_dest != key_game)
        for (int i = 0; i < PadCount; ++i)
            if (pad_key[i] > 0) IN_PadRelease(i);
    if (joy_motor_active && (!joy_rumble->value || cls.key_dest != key_game))
    {
        SDL_RumbleGamepad(joy_gamepad, 0, 0, 0);
        joy_motor_active = false;
    }
    if (cls.key_dest == key_menu && g_sdl_window)
    {
        float dx = SDL_GetGamepadAxis(joy_gamepad, SDL_GAMEPAD_AXIS_LEFTX) / 32768.0f;
        float dy = SDL_GetGamepadAxis(joy_gamepad, SDL_GAMEPAD_AXIS_LEFTY) / 32768.0f;
        if (fabs(dx) < 0.18f) dx = 0;
        if (fabs(dy) < 0.18f) dy = 0;
        if (dx || dy)
        {
            float x, y;
            SDL_GetMouseState(&x, &y);
            float step = viddef.height * SDL_clamp(cls.frametime, 0.0f, 0.05f);
            static float remainderX, remainderY;
            float travelX = dx * step + remainderX, travelY = dy * step + remainderY;
            remainderX = travelX - (int)travelX;
            remainderY = travelY - (int)travelY;
            x = SDL_clamp(x + (int)travelX, 0.0f, (float)viddef.width - 1);
            y = SDL_clamp(y + (int)travelY, 0.0f, (float)viddef.height - 1);
            SDL_WarpMouseInWindow(g_sdl_window, x, y);
            DKM_MousePos((int)x, (int)y);
        }
    }
}

static void IN_JoyMove(usercmd_t *cmd)
{
    float speed;
    float aspeed;
    float fAxisValue;
    int i;

    if (joy_advancedinit != true)
    {
        Joy_AdvancedUpdate_f();
        joy_advancedinit = true;
    }

    if (!joy_avail || !joy_gamepad || !in_joystick->value)
        return;

    IN_UpdateGamepadAxes();
    if (!joy_advanced->value && joy_swapsticks->value)
    {
        uint32_t x = joy_raw_values[JOY_AXIS_X], y = joy_raw_values[JOY_AXIS_Y];
        joy_raw_values[JOY_AXIS_X] = joy_raw_values[JOY_AXIS_R];
        joy_raw_values[JOY_AXIS_Y] = joy_raw_values[JOY_AXIS_U];
        joy_raw_values[JOY_AXIS_R] = x;
        joy_raw_values[JOY_AXIS_U] = y;
    }

    if ((in_speed.state & 1) ^ (int)cl_run->value)
        speed = 2.0f;
    else
        speed = 1.0f;

    aspeed = (joy_advanced->value ? speed : 1.0f) * cls.frametime;

    for (i = 0; i < JOY_MAX_AXES; i++)
    {
        fAxisValue = (float)*pdwRawValue[i];
        fAxisValue -= 32768.0f;
        fAxisValue /= 32768.0f;

        switch (dwAxisMap[i])
        {
        case AxisForward:
            if (fabs(fAxisValue) > joy_forwardthreshold->value)
            {
                cmd->forwardmove += (fAxisValue * joy_forwardsensitivity->value) * speed * cl_forwardspeed->value;
            }
            break;

        case AxisSide:
            if (fabs(fAxisValue) > joy_sidethreshold->value)
                cmd->sidemove += (fAxisValue * joy_sidesensitivity->value) * speed * cl_sidespeed->value;
            break;

        case AxisUp:
            if (fabs(fAxisValue) > joy_upthreshold->value)
                cmd->upmove += (fAxisValue * joy_upsensitivity->value) * speed * cl_upspeed->value;
            break;

        case AxisTurn:
            if (joy_advanced->value && ((in_strafe.state & 1) || (lookstrafe->value && mlooking)))
            {
                if (fabs(fAxisValue) > joy_sidethreshold->value)
                    cmd->sidemove -= (fAxisValue * joy_sidesensitivity->value) * speed * cl_sidespeed->value;
            }
            else if (fabs(fAxisValue) > joy_yawthreshold->value)
            {
                if (dwControlMap[i] == JOY_ABSOLUTE_AXIS)
                    cl.viewangles.y += (fAxisValue * joy_yawsensitivity->value) * aspeed * cl_yawspeed->value;
                else
                    cl.viewangles.y += (fAxisValue * joy_yawsensitivity->value) * speed * 180.0f;
            }
            break;

        case AxisLook:
            if (fabs(fAxisValue) > joy_pitchthreshold->value)
            {
                if (dwControlMap[i] == JOY_ABSOLUTE_AXIS)
                    cl.viewangles.x += (fAxisValue * joy_pitchsensitivity->value) * aspeed * cl_pitchspeed->value;
                else
                    cl.viewangles.x += (fAxisValue * joy_pitchsensitivity->value) * speed * 180.0f;
            }
            break;

        default:
            break;
        }
    }
}

void IN_Init(void)
{
    m_filter = Cvar_Get("m_filter", "0", CVAR_ARCHIVE);
    in_mouse = Cvar_Get("in_mouse", "1", CVAR_ARCHIVE);

    in_joystick = Cvar_Get("in_joystick", "1", CVAR_ARCHIVE);
    joy_swapsticks = Cvar_Get("joy_swapsticks", "0", CVAR_ARCHIVE);
    joy_rumble = Cvar_Get("joy_rumble", "0.7", CVAR_ARCHIVE);
    joy_name = Cvar_Get("joy_name", "joystick", 0);
    joy_advanced = Cvar_Get("joy_advanced", "0", CVAR_ARCHIVE);
    joy_advaxisx = Cvar_Get("joy_advaxisx", "0", CVAR_ARCHIVE);
    joy_advaxisy = Cvar_Get("joy_advaxisy", "0", CVAR_ARCHIVE);
    joy_advaxisz = Cvar_Get("joy_advaxisz", "0", CVAR_ARCHIVE);
    joy_advaxisr = Cvar_Get("joy_advaxisr", "0", CVAR_ARCHIVE);
    joy_advaxisu = Cvar_Get("joy_advaxisu", "0", CVAR_ARCHIVE);
    joy_advaxisv = Cvar_Get("joy_advaxisv", "0", CVAR_ARCHIVE);
    joy_forwardthreshold = Cvar_Get("joy_forwardthreshold", "0.15", CVAR_ARCHIVE);
    joy_sidethreshold = Cvar_Get("joy_sidethreshold", "0.15", CVAR_ARCHIVE);
    joy_upthreshold = Cvar_Get("joy_upthreshold", "0.15", CVAR_ARCHIVE);
    joy_pitchthreshold = Cvar_Get("joy_pitchthreshold", "0.15", CVAR_ARCHIVE);
    joy_yawthreshold = Cvar_Get("joy_yawthreshold", "0.15", CVAR_ARCHIVE);
    joy_forwardsensitivity = Cvar_Get("joy_forwardsensitivity", "-1", CVAR_ARCHIVE);
    joy_sidesensitivity = Cvar_Get("joy_sidesensitivity", "1", CVAR_ARCHIVE);
    joy_upsensitivity = Cvar_Get("joy_upsensitivity", "-1", CVAR_ARCHIVE);
    joy_pitchsensitivity = Cvar_Get("joy_pitchsensitivity", "1", CVAR_ARCHIVE);
    joy_yawsensitivity = Cvar_Get("joy_yawsensitivity", "-1", CVAR_ARCHIVE);

    v_centermove = Cvar_Get("v_centermove", "0.15", 0);
    v_centerspeed = Cvar_Get("v_centerspeed", "500", 0);

    Cmd_AddCommand("+mlook", IN_MLookDown);
    Cmd_AddCommand("-mlook", IN_MLookUp);
    Cmd_AddCommand("joy_advancedupdate", Joy_AdvancedUpdate_f);

    if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
    {
        Com_Printf("SDL3 input init failed: %s\n", SDL_GetError());
        mouseinitialized = false;
        return;
    }

    /* FPS input must never leave a hardware/Windows cursor visible while
       relative mouse mode is active. */
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_CURSOR_VISIBLE, "0");

    g_sdl_initialized = true;

    if (g_sdl_window == NULL)
        Com_Printf("SDL3 input: no SDL window is available yet\n");

    const char *basePath = SDL_GetBasePath();
    if (basePath)
    {
        char mappingPath[1024];
        SDL_snprintf(mappingPath, sizeof(mappingPath), "%sgamecontrollerdb.txt", basePath);
        SDL_PathInfo info;
        if (SDL_GetPathInfo(mappingPath, &info) && SDL_AddGamepadMappingsFromFile(mappingPath) < 0)
            Com_Printf("Gamepad mappings: %s\n", SDL_GetError());
    }
    IN_StartupMouse();
    IN_StartupJoystick();
    IN_PadDefaults();
}

void IN_Shutdown(void)
{
    IN_CloseGamepad();
    IN_DeactivateMouse();

    g_sdl_window = NULL;
    g_sdl_initialized = false;
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

void IN_Activate(qboolean active)
{
    if (active)
    {
        in_appactive = true;
        mouseactive = false;
    }
    else
    {
        IN_DeactivateMouse();
        in_appactive = false;
        IN_ResetGamepad();
    }
}

void IN_Frame(void)
{
    if (!mouseinitialized)
        return;

    if (in_mouse == NULL || in_appactive == false)
    {
        IN_DeactivateMouse();
        return;
    }

    if (cls.key_dest == key_menu && g_sdl_window)
    {
        // The menu reads absolute coordinates for both the mouse and pad cursor.
        if (SDL_GetWindowRelativeMouseMode(g_sdl_window))
            SDL_SetWindowRelativeMouseMode(g_sdl_window, false);
        mouseactive = false;
        SDL_HideCursor();
        return;
    }

    if (Cvar_VariableValue("paused"))
    {
        IN_DeactivateMouse();
        SDL_HideCursor();
        return;
    }

    if (!cl.refresh_prepped ||
        cls.key_dest == key_console ||
        cls.key_dest == key_menu)
    {
        if (Cvar_VariableValue("vid_fullscreen") == 0)
        {
            IN_DeactivateMouse();
            return;
        }
    }

    IN_ActivateMouse();

    /* Fullscreen gameplay is an exclusive mouse state: keep the SDL window
       grabbed and the cursor hidden even if the OS/window manager touched
       the pointer during the preceding menu transition. */
    if (vid_fullscreen != NULL && vid_fullscreen->value != 0.0f &&
        cls.key_dest == key_game && g_sdl_window != NULL)
    {
        if (!SDL_GetWindowMouseGrab(g_sdl_window))
            SDL_SetWindowMouseGrab(g_sdl_window, true);
        if (!SDL_GetWindowRelativeMouseMode(g_sdl_window))
            SDL_SetWindowRelativeMouseMode(g_sdl_window, true);
        SDL_HideCursor();
    }
}

void IN_Move(usercmd_t *cmd)
{
    IN_MouseMove(cmd);
    if (in_appactive && cls.key_dest == key_game && cls.state == ca_active && !Cvar_VariableValue("paused"))
        IN_JoyMove(cmd);
}

void IN_ClearStates(void)
{
    mx_accum = 0;
    my_accum = 0;
    mouse_oldbuttonstate = 0;
}

void IN_MenuMouseSetup(void)
{
    if (g_sdl_window == NULL)
        return;

    IN_DeactivateMouse();
    SDL_SetWindowRelativeMouseMode(g_sdl_window, false);
    SDL_GetRelativeMouseState(NULL, NULL);
    SDL_SetWindowMouseGrab(g_sdl_window, true);
    SDL_WarpMouseInWindow(g_sdl_window, (float)viddef.width * 0.5f,
                          (float)viddef.height * 0.5f);
    old_mouse_x = old_mouse_y = 0;
    mouse_x = mouse_y = 0;
    mx_accum = my_accum = 0;
    SDL_HideCursor();
}

void IN_MenuMouseRelease(void)
{
    if (g_sdl_window != NULL)
    {
        SDL_SetWindowMouseGrab(g_sdl_window, false);
        SDL_SetWindowRelativeMouseMode(g_sdl_window, false);
        SDL_GetRelativeMouseState(NULL, NULL);
    }
    old_mouse_x = old_mouse_y = 0;
    mouse_x = mouse_y = 0;
    mx_accum = my_accum = 0;

    /* Never expose the Windows cursor while the game is fullscreen. */
    if (vid_fullscreen != NULL && vid_fullscreen->value != 0.0f)
        SDL_HideCursor();
    else
        SDL_ShowCursor();
}
