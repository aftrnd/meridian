/* What a Windows program gets from a real controller, while somebody presses all
 * of it once. Nothing is shown on the screen.
 *
 *   realpad.exe [seconds]     60 if not given
 *
 * It waits for a controller, says what each way of asking calls it, and names each
 * control when it arrives through XInput, the way most games ask. The first time A
 * is pressed the controller vibrates twice: the heavy motor, then the light one.
 * At the end it lists what never came. Exit code 0: all of it did, 1: some is
 * missing, 2: no controller was there. */
#define COBJMACROS
#define INITGUID
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <xinput.h>

static const struct { WORD bit; const char *name; } buttons[] =
{
    { XINPUT_GAMEPAD_A, "A" }, { XINPUT_GAMEPAD_B, "B" }, { XINPUT_GAMEPAD_X, "X" }, { XINPUT_GAMEPAD_Y, "Y" },
    { XINPUT_GAMEPAD_LEFT_SHOULDER, "left bumper" }, { XINPUT_GAMEPAD_RIGHT_SHOULDER, "right bumper" },
    { XINPUT_GAMEPAD_BACK, "View" }, { XINPUT_GAMEPAD_START, "Menu" },
    { XINPUT_GAMEPAD_LEFT_THUMB, "left stick pressed" }, { XINPUT_GAMEPAD_RIGHT_THUMB, "right stick pressed" },
    { XINPUT_GAMEPAD_DPAD_UP, "pad up" }, { XINPUT_GAMEPAD_DPAD_DOWN, "pad down" },
    { XINPUT_GAMEPAD_DPAD_LEFT, "pad left" }, { XINPUT_GAMEPAD_DPAD_RIGHT, "pad right" },
};
/* a stick or trigger has arrived once it was most of the way out */
static const char *ways[] = { "left trigger", "right trigger", "left stick left", "left stick right", "left stick down", "left stick up",
                              "right stick left", "right stick right", "right stick down", "right stick up" };
static BOOL pressed[ARRAYSIZE(buttons)], moved[ARRAYSIZE(ways)];
static DWORD began;

static void came(BOOL *seen, const char *name)
{
    if (*seen) return;
    *seen = TRUE;
    printf("%6.1f s  %s\n", (GetTickCount() - began) / 1000.0, name);
}

static BOOL CALLBACK found(const DIDEVICEINSTANCEW *device, void *context)
{
    printf("DirectInput: %ls (%04lx:%04lx)\n", device->tszProductName, device->guidProduct.Data1 & 0xffff, device->guidProduct.Data1 >> 16);
    return DIENUM_CONTINUE;
}

static void introduce(DWORD slot)
{
    XINPUT_CAPABILITIES can;
    IDirectInput8W *dinput;
    JOYCAPSW caps;

    if (!XInputGetCapabilities(slot, 0, &can))
        printf("XInput: slot %lu, type %u.%u, vibration %s, wireless %s\n", slot, can.Type, can.SubType,
               can.Vibration.wLeftMotorSpeed || can.Vibration.wRightMotorSpeed ? "yes" : "no", can.Flags & XINPUT_CAPS_WIRELESS ? "yes" : "no");
    if (SUCCEEDED(DirectInput8Create(GetModuleHandleW(NULL), DIRECTINPUT_VERSION, &IID_IDirectInput8W, (void **)&dinput, NULL)))
        IDirectInput8_EnumDevices(dinput, DI8DEVCLASS_GAMECTRL, found, NULL, DIEDFL_ATTACHEDONLY);
    if (!joyGetDevCapsW(JOYSTICKID1, &caps, sizeof(caps))) printf("winmm: %ls, %u buttons, %u axes\n", caps.szPname, caps.wNumButtons, caps.wNumAxes);
}

/* The heavy motor for half a second, a pause, the light one for half a second. */
static void vibrate(DWORD slot, DWORD since)
{
    static const struct { DWORD at; XINPUT_VIBRATION motors; const char *name; } steps[] =
        { { 0, { 50000, 0 }, "heavy motor" }, { 500, { 0, 0 } }, { 900, { 0, 50000 }, "light motor" }, { 1400, { 0, 0 } } };
    static int step;
    DWORD refused;

    if (step == ARRAYSIZE(steps) || since < steps[step].at) return;
    refused = XInputSetState(slot, (XINPUT_VIBRATION *)&steps[step].motors);
    if (steps[step].name) printf("          vibration, %s: %s\n", steps[step].name, refused ? "refused" : "sent");
    step++;
}

int main(int argc, char **argv)
{
    DWORD limit = (argc > 1 ? atoi(argv[1]) : 60) * 1000, slot, packets = 0, last = 0, vibrated = 0;
    XINPUT_STATE state;
    int missing = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
    began = GetTickCount();
    for (slot = 0; XInputGetState(slot, &state); slot = (slot + 1) % XUSER_MAX_COUNT)
    {
        if (GetTickCount() - began > limit) { printf("no controller in %lu s\n", limit / 1000); return 2; }
        if (slot == XUSER_MAX_COUNT - 1) Sleep(100);
    }
    printf("%6.1f s  a controller\n", (GetTickCount() - began) / 1000.0);
    introduce(slot);
    began = GetTickCount();
    while (GetTickCount() - began < limit)
    {
        const XINPUT_GAMEPAD *pad = &state.Gamepad;
        const int at[] = { pad->bLeftTrigger, pad->bRightTrigger, -pad->sThumbLX, pad->sThumbLX, -pad->sThumbLY, pad->sThumbLY,
                           -pad->sThumbRX, pad->sThumbRX, -pad->sThumbRY, pad->sThumbRY };
        BOOL all = TRUE;

        if (XInputGetState(slot, &state)) { printf("%6.1f s  it is gone\n", (GetTickCount() - began) / 1000.0); break; }
        if (state.dwPacketNumber != last) packets++, last = state.dwPacketNumber;
        for (int i = 0; i < ARRAYSIZE(buttons); i++)
        {
            if (pad->wButtons & buttons[i].bit) came(&pressed[i], buttons[i].name);
            all &= pressed[i];
        }
        for (int i = 0; i < ARRAYSIZE(ways); i++)
        {
            if (at[i] > (i < 2 ? 200 : 24000)) came(&moved[i], ways[i]);
            all &= moved[i];
        }
        if (pressed[0] && !vibrated) vibrated = GetTickCount();
        if (vibrated) vibrate(slot, GetTickCount() - vibrated);
        if (all && GetTickCount() - vibrated > 1500) break;
        Sleep(4);
    }
    for (int i = 0; i < ARRAYSIZE(buttons); i++) if (!pressed[i]) missing++, printf("never came: %s\n", buttons[i].name);
    for (int i = 0; i < ARRAYSIZE(ways); i++) if (!moved[i]) missing++, printf("never came: %s\n", ways[i]);
    printf("%d of %d controls came, in %.0f s and %lu reports\n", (int)(ARRAYSIZE(buttons) + ARRAYSIZE(ways)) - missing,
           (int)(ARRAYSIZE(buttons) + ARRAYSIZE(ways)), (GetTickCount() - began) / 1000.0, packets);
    return missing != 0;
}
