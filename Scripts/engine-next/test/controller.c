/* What a Windows program gets from a game controller, in each way there is to
 * ask for one. The controller is pad.c's: this program holds one button after
 * the other on it, moves each stick and trigger, and looks whether that and
 * nothing else arrives, and how long it takes. run-controller.sh builds it, for
 * 64-bit and 32-bit, and runs it. Nothing is shown on the screen.
 *
 *   controller.exe <pad's file> <vendor:product, in hex> <way>...
 *
 *   xinput    most games since 2006
 *   dinput    DirectInput 8, the games before, and pads that are no Xbox pad
 *   raw       raw input messages: Unity's older input, among others
 *   hid       the device itself, read as a file: Steam, SDL
 *   winmm     joyGetPosEx, the oldest
 *   wgi       Windows.Gaming.Input
 *   vibrate   it comes, lasts as long as the program holds it, and stops;
 *             through XInput, and through Windows.Gaming.Input (vibrate-wgi)
 *   leave     the program is gone with it still on: run last, and pad.c's file
 *             says what became of it
 *   plug      pulled out and plugged in again, by hand and at once
 *   absent    nothing answers to XInput or DirectInput
 */

#define COBJMACROS
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <initguid.h>
#include <dinput.h>
#include <hidsdi.h>
#include <mmsystem.h>
#include <setupapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <roapi.h>
#include <winstring.h>
#include <xinput.h>
#define WIDL_using_Windows_Foundation_Collections
#define WIDL_using_Windows_Gaming_Input
#include <windows.gaming.input.h>

#include "pad.h"

/* A controller's state in SDL's terms (pad.h), whichever way it came. */
struct state { unsigned int buttons; int axes[PAD_AXES]; };
enum { A, B, X, Y, BACK, GUIDE, START, LEFT_STICK, RIGHT_STICK, LEFT_SHOULDER, RIGHT_SHOULDER, UP, DOWN, LEFT, RIGHT, BUTTONS };
static const char *button_names[] = { "A", "B", "X", "Y", "Back", "Guide", "Start", "left stick pressed", "right stick pressed",
                                      "left shoulder", "right shoulder", "up", "down", "left", "right" };
static const char *axis_names[] = { "left stick x", "left stick y", "right stick x", "right stick y", "left trigger", "right trigger" };

static struct pad *pad;
static HWND window;
static int failed;

static double now(void)
{
    LARGE_INTEGER count, frequency;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&frequency);
    return count.QuadPart * 1000.0 / frequency.QuadPart;
}

static void pump(void)
{
    MSG message;
    while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
}

static BOOL plug_in(unsigned int controller)
{
    double start = now();
    memset((void *)pad->axes, 0, sizeof(pad->axes));
    pad->buttons = 0;
    pad->plugged = controller;
    while (now() - start < 5000)
    {
        if (pad->attached == controller && pad->opened == controller) return TRUE;
        pump();
        Sleep(1);
    }
    return FALSE;
}

/* The eight directions of a hat, clockwise from up. */
static unsigned int hat(unsigned int direction)
{
    static const unsigned int held[] = { 1 << UP, 1 << UP | 1 << RIGHT, 1 << RIGHT, 1 << RIGHT | 1 << DOWN, 1 << DOWN,
                                         1 << DOWN | 1 << LEFT, 1 << LEFT, 1 << LEFT | 1 << UP };
    return direction < 8 ? held[direction] : 0;
}

/* An Xbox controller's ten buttons as Windows numbers them for everything but XInput. */
static unsigned int numbered(unsigned int held)
{
    static const int order[] = { A, B, X, Y, LEFT_SHOULDER, RIGHT_SHOULDER, BACK, START, LEFT_STICK, RIGHT_STICK };
    unsigned int buttons = 0;
    for (int i = 0; i < 10; i++) if (held >> i & 1) buttons |= 1u << order[i];
    return buttons | (held >> 10 ? 1u << GUIDE : 0);
}

/* The triggers of one, which share an axis there: the left one pulls it up. */
static void shared_triggers(struct state *state, int value)
{
    state->axes[4] = value > 0 ? value : 0;
    state->axes[5] = value < 0 ? -value : 0;
}

/* XInput */

static BOOL xinput_open(void)
{
    XINPUT_CAPABILITIES caps;
    double start = now();
    while (XInputGetCapabilities(0, 0, &caps))
    {
        if (now() - start > 3000) return FALSE;
        pump();
        Sleep(10);
    }
    printf("  XInput: a gamepad (type %u, kind %u), %s\n", caps.Type, caps.SubType,
           caps.Vibration.wLeftMotorSpeed ? "vibrates" : "does not vibrate");
    return TRUE;
}

static BOOL xinput_read(struct state *state)
{
    static const int order[] = { UP, DOWN, LEFT, RIGHT, START, BACK, LEFT_STICK, RIGHT_STICK, LEFT_SHOULDER, RIGHT_SHOULDER, -1, -1, A, B, X, Y };
    XINPUT_STATE xinput;

    if (XInputGetState(0, &xinput)) return FALSE;
    for (int i = 0; i < 16; i++) if (xinput.Gamepad.wButtons >> i & 1) state->buttons |= order[i] < 0 ? 1u << 31 : 1u << order[i];
    state->axes[0] = xinput.Gamepad.sThumbLX;
    state->axes[1] = -xinput.Gamepad.sThumbLY - 1;
    state->axes[2] = xinput.Gamepad.sThumbRX;
    state->axes[3] = -xinput.Gamepad.sThumbRY - 1;
    state->axes[4] = xinput.Gamepad.bLeftTrigger * 32767 / 255;
    state->axes[5] = xinput.Gamepad.bRightTrigger * 32767 / 255;
    return TRUE;
}

/* DirectInput 8 */

static IDirectInput8W *dinput;
static IDirectInputDevice8W *joystick;

static BOOL CALLBACK dinput_found(const DIDEVICEINSTANCEW *found, void *context)
{
    printf("  DirectInput: \"%ls\", %08lx, kind %lx\n", found->tszProductName, found->guidProduct.Data1, found->dwDevType);
    if (!joystick) IDirectInput8_CreateDevice(dinput, &found->guidInstance, &joystick, NULL);
    return DIENUM_CONTINUE;
}

static BOOL dinput_open(void)
{
    if (FAILED(DirectInput8Create(GetModuleHandleW(NULL), DIRECTINPUT_VERSION, &IID_IDirectInput8W, (void **)&dinput, NULL))) return FALSE;
    IDirectInput8_EnumDevices(dinput, DI8DEVCLASS_GAMECTRL, dinput_found, NULL, DIEDFL_ATTACHEDONLY);
    return joystick && SUCCEEDED(IDirectInputDevice8_SetDataFormat(joystick, &c_dfDIJoystick2))
           && SUCCEEDED(IDirectInputDevice8_SetCooperativeLevel(joystick, window, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE))
           && SUCCEEDED(IDirectInputDevice8_Acquire(joystick));
}

static BOOL dinput_read(struct state *state)
{
    unsigned int held = 0;
    DIJOYSTATE2 js;

    IDirectInputDevice8_Poll(joystick);
    if (FAILED(IDirectInputDevice8_GetDeviceState(joystick, sizeof(js), &js))) return FALSE;
    for (int i = 0; i < 32; i++) held |= (js.rgbButtons[i] >> 7) << i;
    state->buttons = numbered(held) | hat(js.rgdwPOV[0] == ~0u ? 8 : js.rgdwPOV[0] / 4500);
    state->axes[0] = js.lX - 32768;
    state->axes[1] = js.lY - 32768;
    state->axes[2] = js.lRx - 32768;
    state->axes[3] = js.lRy - 32768;
    shared_triggers(state, js.lZ - 32767);
    return TRUE;
}

/* Raw input and the device itself: both give the report the controller sent. */

static struct state reported;

static int scaled(PHIDP_PREPARSED_DATA data, char *report, ULONG length, USAGE usage)
{
    HIDP_VALUE_CAPS caps;
    USHORT count = 1;
    ULONG value;

    if (HidP_GetSpecificValueCaps(HidP_Input, HID_USAGE_PAGE_GENERIC, 0, usage, &caps, &count, data) != HIDP_STATUS_SUCCESS || !count) return 0;
    if (HidP_GetUsageValue(HidP_Input, HID_USAGE_PAGE_GENERIC, 0, usage, &value, data, report, length) != HIDP_STATUS_SUCCESS) return 0;
    if (caps.LogicalMin >= caps.LogicalMax) { caps.LogicalMin = 0; caps.LogicalMax = 0xffff; }
    return (int)((double)((LONG)value - caps.LogicalMin) * 65535 / (caps.LogicalMax - caps.LogicalMin)) - 32768;
}

static void take_report(PHIDP_PREPARSED_DATA data, char *report, ULONG length)
{
    HIDP_VALUE_CAPS caps;
    USAGE usages[64];
    ULONG held = 0, value, count = 64;
    USHORT one = 1;

    memset(&reported, 0, sizeof(reported));
    if (HidP_GetUsages(HidP_Input, HID_USAGE_PAGE_BUTTON, 0, usages, &count, data, report, length) != HIDP_STATUS_SUCCESS) count = 0;
    for (ULONG i = 0; i < count; i++) if (usages[i] && usages[i] <= 32) held |= 1u << (usages[i] - 1);
    reported.buttons = numbered(held);
    if (HidP_GetSpecificValueCaps(HidP_Input, HID_USAGE_PAGE_GENERIC, 0, HID_USAGE_GENERIC_HATSWITCH, &caps, &one, data) == HIDP_STATUS_SUCCESS && one
        && HidP_GetUsageValue(HidP_Input, HID_USAGE_PAGE_GENERIC, 0, HID_USAGE_GENERIC_HATSWITCH, &value, data, report, length) == HIDP_STATUS_SUCCESS)
        reported.buttons |= hat(value - caps.LogicalMin);
    reported.axes[0] = scaled(data, report, length, HID_USAGE_GENERIC_X);
    reported.axes[1] = scaled(data, report, length, HID_USAGE_GENERIC_Y);
    reported.axes[2] = scaled(data, report, length, HID_USAGE_GENERIC_RX);
    reported.axes[3] = scaled(data, report, length, HID_USAGE_GENERIC_RY);
    shared_triggers(&reported, scaled(data, report, length, HID_USAGE_GENERIC_Z));
}

static void raw_report(HRAWINPUT handle)
{
    static HANDLE device;
    static PHIDP_PREPARSED_DATA data;
    UINT size = 0;
    RAWINPUT *input;

    GetRawInputData(handle, RID_INPUT, NULL, &size, sizeof(RAWINPUTHEADER));
    input = malloc(size);
    if (GetRawInputData(handle, RID_INPUT, input, &size, sizeof(RAWINPUTHEADER)) == size && input->header.dwType == RIM_TYPEHID)
    {
        if (device != input->header.hDevice)
        {
            WCHAR name[256] = L"";
            UINT length = ARRAYSIZE(name);
            GetRawInputDeviceInfoW(input->header.hDevice, RIDI_DEVICENAME, name, &length);
            printf("  raw input: %ls\n", name);
            GetRawInputDeviceInfoW(input->header.hDevice, RIDI_PREPARSEDDATA, NULL, &length);
            data = malloc(length);
            GetRawInputDeviceInfoW(input->header.hDevice, RIDI_PREPARSEDDATA, data, &length);
            device = input->header.hDevice;
        }
        for (UINT i = 0; i < input->data.hid.dwCount; i++)
            take_report(data, (char *)input->data.hid.bRawData + i * input->data.hid.dwSizeHid, input->data.hid.dwSizeHid);
    }
    free(input);
}

static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_INPUT) raw_report((HRAWINPUT)lparam);
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

static BOOL raw_open(void)
{
    /* Wine passes a controller's reports on while some window is in front. This
     * one is, unseen. */
    RAWINPUTDEVICE wanted[] =
    {
        { HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_GAMEPAD, RIDEV_INPUTSINK, window },
        { HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_JOYSTICK, RIDEV_INPUTSINK, window },
    };
    return SetForegroundWindow(window) && RegisterRawInputDevices(wanted, 2, sizeof(*wanted));
}

static BOOL raw_read(struct state *state)
{
    pump();
    *state = reported;
    return TRUE;
}

static HANDLE hid = INVALID_HANDLE_VALUE;
static PHIDP_PREPARSED_DATA hid_data;
static char hid_buffer[512];
static ULONG hid_length;
static OVERLAPPED hid_read_done;

static BOOL hid_open(void)
{
    SP_DEVICE_INTERFACE_DATA found = { sizeof(found) };
    HDEVINFO set;
    GUID guid;

    HidD_GetHidGuid(&guid);
    set = SetupDiGetClassDevsW(&guid, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    for (int i = 0; SetupDiEnumDeviceInterfaces(set, NULL, &guid, i, &found); i++)
    {
        char buffer[sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) + 512 * sizeof(WCHAR)];
        SP_DEVICE_INTERFACE_DETAIL_DATA_W *detail = (void *)buffer;
        HIDD_ATTRIBUTES attributes = { sizeof(attributes) };
        PHIDP_PREPARSED_DATA data;
        WCHAR product[128] = L"";
        HIDP_CAPS caps;
        HANDLE device;

        detail->cbSize = sizeof(*detail);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &found, detail, sizeof(buffer), NULL, NULL)) continue;
        device = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                             OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
        if (device == INVALID_HANDLE_VALUE) continue;
        if (!HidD_GetPreparsedData(device, &data)) { CloseHandle(device); continue; }
        HidP_GetCaps(data, &caps);
        if (caps.UsagePage != HID_USAGE_PAGE_GENERIC || (caps.Usage != HID_USAGE_GENERIC_GAMEPAD && caps.Usage != HID_USAGE_GENERIC_JOYSTICK))
        {
            CloseHandle(device);
            continue;
        }
        HidD_GetAttributes(device, &attributes);
        HidD_GetProductString(device, product, sizeof(product));
        printf("  HID: \"%ls\" %04x:%04x, %s, reports of %u bytes, %ls\n", product, attributes.VendorID, attributes.ProductID,
               caps.Usage == HID_USAGE_GENERIC_GAMEPAD ? "gamepad" : "joystick", caps.InputReportByteLength, detail->DevicePath);
        if (hid != INVALID_HANDLE_VALUE) { CloseHandle(device); continue; }
        hid = device;
        hid_data = data;
        hid_length = caps.InputReportByteLength;
    }
    SetupDiDestroyDeviceInfoList(set);
    if (hid == INVALID_HANDLE_VALUE) return FALSE;
    memset(&reported, 0, sizeof(reported));
    hid_read_done.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    ReadFile(hid, hid_buffer, hid_length, NULL, &hid_read_done);
    return TRUE;
}

static BOOL hid_read(struct state *state)
{
    DWORD length;

    while (GetOverlappedResult(hid, &hid_read_done, &length, FALSE))
    {
        take_report(hid_data, hid_buffer, length);
        ResetEvent(hid_read_done.hEvent);
        ReadFile(hid, hid_buffer, hid_length, NULL, &hid_read_done);
    }
    *state = reported;
    return GetLastError() == ERROR_IO_INCOMPLETE;
}

/* joyGetPosEx */

static BOOL winmm_open(void)
{
    JOYCAPSW caps;
    JOYINFOEX info = { sizeof(info), JOY_RETURNALL };
    if (joyGetPosEx(JOYSTICKID1, &info) || joyGetDevCapsW(JOYSTICKID1, &caps, sizeof(caps))) return FALSE;
    printf("  winmm: \"%ls\", %u axes, %u buttons\n", caps.szPname, caps.wNumAxes, caps.wNumButtons);
    return TRUE;
}

static BOOL winmm_read(struct state *state)
{
    JOYINFOEX info = { sizeof(info), JOY_RETURNALL };

    if (joyGetPosEx(JOYSTICKID1, &info)) return FALSE;
    state->buttons = numbered(info.dwButtons) | hat(info.dwPOV == JOY_POVCENTERED ? 8 : info.dwPOV / 4500);
    state->axes[0] = info.dwXpos - 32768;
    state->axes[1] = info.dwYpos - 32768;
    state->axes[2] = info.dwUpos - 32768;
    state->axes[3] = info.dwRpos - 32768;
    shared_triggers(state, info.dwZpos - 32767);
    return TRUE;
}

/* Windows.Gaming.Input */

static IGamepad *gamepad;

static BOOL wgi_open(void)
{
    static const WCHAR name[] = L"Windows.Gaming.Input.Gamepad";
    IGamepadStatics *statics = NULL;
    HSTRING string;
    double start = now();

    if (gamepad) return TRUE;
    RoInitialize(RO_INIT_MULTITHREADED);
    WindowsCreateString(name, ARRAYSIZE(name) - 1, &string);
    if (FAILED(RoGetActivationFactory(string, &IID_IGamepadStatics, (void **)&statics))) return FALSE;
    while (!gamepad && now() - start < 3000)
    {
        IVectorView_Gamepad *all = NULL;
        UINT32 count = 0;
        if (SUCCEEDED(IGamepadStatics_get_Gamepads(statics, &all)) && all)
        {
            IVectorView_Gamepad_get_Size(all, &count);
            if (count) IVectorView_Gamepad_GetAt(all, 0, &gamepad);
            IVectorView_Gamepad_Release(all);
        }
        pump();
        Sleep(10);
    }
    if (gamepad) printf("  Windows.Gaming.Input: a gamepad\n");
    return gamepad != NULL;
}

static BOOL wgi_read(struct state *state)
{
    static const int order[] = { START, BACK, A, B, X, Y, UP, DOWN, LEFT, RIGHT, LEFT_SHOULDER, RIGHT_SHOULDER, LEFT_STICK, RIGHT_STICK };
    GamepadReading reading;

    if (FAILED(IGamepad_GetCurrentReading(gamepad, &reading))) return FALSE;
    for (int i = 0; i < 14; i++) if (reading.Buttons >> i & 1) state->buttons |= 1u << order[i];
    state->axes[0] = reading.LeftThumbstickX * 32767;
    state->axes[1] = -reading.LeftThumbstickY * 32767;
    state->axes[2] = reading.RightThumbstickX * 32767;
    state->axes[3] = -reading.RightThumbstickY * 32767;
    state->axes[4] = reading.LeftTrigger * 32767;
    state->axes[5] = reading.RightTrigger * 32767;
    return TRUE;
}

static BOOL near_enough(const struct state *is, const struct state *wanted)
{
    if (is->buttons != wanted->buttons) return FALSE;
    for (int i = 0; i < PAD_AXES; i++) if (abs(is->axes[i] - wanted->axes[i]) > 300) return FALSE;
    return TRUE;
}

static int by_size(const void *a, const void *b)
{
    double difference = *(const double *)a - *(const double *)b;
    return (difference > 0) - (difference < 0);
}

/* Holds what is in the controller's file now until it arrives, or half a second. */
static BOOL arrives(BOOL (*read)(struct state *), const struct state *wanted, double *took, struct state *is)
{
    double start = now();
    do
    {
        memset(is, 0, sizeof(*is));
        if (read(is) && near_enough(is, wanted)) { *took = now() - start; return TRUE; }
        YieldProcessor();
    } while (now() - start < 500);
    return FALSE;
}

static void walk(const char *way, BOOL (*open)(void), BOOL (*read)(struct state *), unsigned int absent)
{
    static const int positions[] = { 32767, -32768, 16384, 0 };
    struct state wanted = {0}, is;
    double times[256], took;
    int count = 0, wrong = 0;

    if (!open()) { printf("%s: no controller\n", way); failed = 1; return; }
    /* The first report says where everything rests. */
    pad->buttons = 1 << A;
    Sleep(50);
    pad->buttons = 0;
    if (!arrives(read, &wanted, &took, &is))
    {
        printf("%s: at rest it reads buttons %x, axes %d %d %d %d %d %d\n", way, is.buttons, is.axes[0], is.axes[1], is.axes[2],
               is.axes[3], is.axes[4], is.axes[5]);
        failed = 1;
        return;
    }
    for (int i = 0; i < BUTTONS; i++)
    {
        if (absent >> i & 1) continue;
        for (int held = 1; held >= 0; held--)
        {
            wanted.buttons = held << i;
            pad->buttons = wanted.buttons;
            if (arrives(read, &wanted, &took, &is)) times[count++] = took;
            else { printf("  wrong: %s %s reads buttons %x\n", button_names[i], held ? "held" : "let go", is.buttons); wrong++; }
        }
    }
    for (int i = 0; i < PAD_AXES; i++)
        for (int j = 0; j < 4; j++)
        {
            if (i >= 4 && positions[j] < 0) continue;
            wanted.axes[i] = positions[j];
            pad->axes[i] = positions[j];
            if (arrives(read, &wanted, &took, &is)) times[count++] = took;
            else { printf("  wrong: %s at %d reads %d %d %d %d %d %d\n", axis_names[i], positions[j], is.axes[0], is.axes[1], is.axes[2],
                          is.axes[3], is.axes[4], is.axes[5]); wrong++; }
        }
    qsort(times, count, sizeof(*times), by_size);
    if (count) printf("%s: %d of %d right, after %.1f ms (median), %.1f at most\n", way, count, count + wrong, times[count / 2], times[count - 1]);
    else printf("%s: nothing right\n", way);
    if (wrong) failed = 1;
}

/* Vibration */

static BOOL feels(unsigned int vibration, double limit, double *took)
{
    double start = now();
    while (pad->vibration != vibration)
    {
        if (now() - start > limit) return FALSE;
        pump();
        Sleep(1);
    }
    *took = now() - start;
    return TRUE;
}

static BOOL xinput_vibrate(unsigned int low, unsigned int high)
{
    XINPUT_VIBRATION vibration = { low, high };
    return !XInputSetState(0, &vibration);
}

static BOOL wgi_vibrate(unsigned int low, unsigned int high)
{
    struct GamepadVibration vibration = { .LeftMotor = low / 65535., .RightMotor = high / 65535. };
    return SUCCEEDED(IGamepad_put_Vibration(gamepad, vibration));
}

static void vibrate(const char *way, BOOL (*open)(void), BOOL (*set)(unsigned int, unsigned int))
{
    double took = 0, start;

    if (!open()) { printf("%s: no controller\n", way); failed = 1; return; }
    if (!set(40000, 20000) || !feels(40000u << 16 | 20000, 500, &took))
    {
        printf("%s: does not come (%08x after %u)\n", way, pad->vibration, pad->vibrations);
        failed = 1;
        return;
    }
    printf("%s: comes after %.1f ms\n", way, took);
    for (start = now(); now() - start < 3500 && pad->vibration; Sleep(1)) pump();
    if (pad->vibration) printf("%s: held for 3.5 s, still on\n", way);
    else { printf("%s: held, and stops by itself after %.0f ms\n", way, now() - start); failed = 1; }
    set(0, 0);
    if (feels(0, 500, &took)) printf("%s: off after %.1f ms\n", way, took);
    else { printf("%s: does not stop\n", way); failed = 1; }
}

/* Pulled out, and plugged in again */

static void plug(unsigned int controller)
{
    static const int gaps[] = { 1000, 0 };
    XINPUT_STATE xinput;
    double start, gone, back;

    if (!xinput_open()) { printf("plug: no controller\n"); failed = 1; return; }
    for (int i = 0; i < 2; i++)
    {
        pad->plugged = 0;
        for (start = now(); !XInputGetState(0, &xinput) && now() - start < 3000; Sleep(1)) pump();
        gone = now() - start;
        if (gone >= 3000) { printf("plug: pulled out, XInput still answers after 3 s\n"); failed = 1; return; }
        for (start = now(); now() - start < gaps[i]; Sleep(1)) pump();
        pad->plugged = controller;
        for (start = now(); XInputGetState(0, &xinput) && now() - start < 5000; Sleep(1)) pump();
        back = now() - start;
        printf("plug: gone after %.0f ms, plugged in %s: ", gone, gaps[i] ? "a second later" : "at once");
        if (back >= 5000) { printf("does not come back\n"); failed = 1; }
        else printf("back after %.0f ms\n", back);
    }
}

static void absent(void)
{
    XINPUT_STATE xinput;
    BOOL seen = FALSE;

    Sleep(1000);
    for (int i = 0; i < 4; i++) if (!XInputGetState(i, &xinput)) seen = TRUE;
    printf("absent: XInput %s\n", seen ? "has one" : "has none");
    dinput_open();
    printf("absent: DirectInput %s\n", joystick ? "has one" : "has none");
}

int main(int argc, char **argv)
{
    WNDCLASSW class = { .lpfnWndProc = procedure, .lpszClassName = L"controller" };
    unsigned int vendor = 0, product = 0, controller;
    HANDLE file, mapping;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 4 || sscanf(argv[2], "%x:%x", &vendor, &product) != 2) { printf("controller.exe <file> <vendor:product> <way>...\n"); return 2; }
    controller = vendor << 16 | product;
    file = CreateFileA(argv[1], GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    mapping = CreateFileMappingW(file, NULL, PAGE_READWRITE, 0, sizeof(*pad), NULL);
    pad = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(*pad));
    if (!pad) { printf("no controller's file at %s (%lu)\n", argv[1], GetLastError()); return 2; }
    RegisterClassW(&class);
    window = CreateWindowW(L"controller", NULL, WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, NULL, NULL, NULL, NULL);

    for (double start = now(); !pad->loaded && now() - start < 5000; Sleep(10));
    if (!pad->loaded) printf("SDL2 never started in Wine's driver\n");
    else if (!plug_in(controller)) printf("%s\n", pad->attached ? "Wine does not open the controller" : "SDL2 does not take the controller");

    for (int i = 3; i < argc; i++)
    {
        if (!strcmp(argv[i], "xinput")) walk("xinput", xinput_open, xinput_read, 1 << GUIDE);
        else if (!strcmp(argv[i], "dinput")) walk("dinput", dinput_open, dinput_read, 1 << GUIDE);
        else if (!strcmp(argv[i], "raw")) walk("raw", raw_open, raw_read, 1 << GUIDE);
        else if (!strcmp(argv[i], "hid")) walk("hid", hid_open, hid_read, 1 << GUIDE);
        else if (!strcmp(argv[i], "winmm")) walk("winmm", winmm_open, winmm_read, 1 << GUIDE);
        else if (!strcmp(argv[i], "wgi")) walk("wgi", wgi_open, wgi_read, 1 << GUIDE);
        else if (!strcmp(argv[i], "vibrate")) vibrate("vibrate", xinput_open, xinput_vibrate);
        else if (!strcmp(argv[i], "vibrate-wgi")) vibrate("vibrate-wgi", wgi_open, wgi_vibrate);
        else if (!strcmp(argv[i], "leave")) { xinput_open(); xinput_vibrate(40000, 20000); ExitProcess(failed); }
        else if (!strcmp(argv[i], "plug")) plug(controller);
        else if (!strcmp(argv[i], "absent")) absent();
        else { printf("no way called %s\n", argv[i]); return 2; }
    }
    pad->plugged = 0;
    Sleep(50);
    return failed;
}
