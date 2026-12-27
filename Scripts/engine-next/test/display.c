/* What a program asks about the display before it opens a window: the display and its modes, the graphics adapter
 * behind it and how much memory that has. Twice, each time from a thread of its own: Wine answers from under a lock,
 * and once a fault in the first answer left it locked. A 32-bit program then waited for the second one for good
 * (Dec 21 2026, Wine patch 0029). No window. Exit 0 when all answers came. */
#include <windows.h>
#include <stdio.h>

struct open_adapter { WCHAR name[32]; UINT adapter; LUID luid; UINT source; };
struct video_memory { HANDLE process; UINT adapter; int group; UINT64 budget, usage, reserved, available; UINT index; };
struct close_adapter { UINT adapter; };
static LONG (WINAPI *open_adapter)(struct open_adapter *);
static LONG (WINAPI *query_memory)(struct video_memory *);
static LONG (WINAPI *close_adapter)(const struct close_adapter *);

static const char *doing = "start";
static int wrong;

static DWORD WINAPI ask(void *arg)
{
    DISPLAY_DEVICEW device = { sizeof(device) };
    DEVMODEW mode = { .dmSize = sizeof(mode) }, other = { .dmSize = sizeof(other) };
    struct open_adapter open = { 0 };
    struct video_memory memory = { 0 };
    struct close_adapter close;
    LONG status;
    int modes = 0;

    doing = "the display";
    if (!EnumDisplayDevicesW(NULL, 0, &device, 0)) { printf("WRONG: no display\n"); wrong = 1; return 0; }
    doing = "its modes";
    if (!EnumDisplaySettingsExW(device.DeviceName, ENUM_CURRENT_SETTINGS, &mode, 0)) { printf("WRONG: no mode\n"); wrong = 1; }
    while (EnumDisplaySettingsExW(device.DeviceName, modes, &other, 0)) modes++;

    doing = "its graphics adapter";
    memcpy(open.name, device.DeviceName, sizeof(open.name));
    if ((status = open_adapter(&open))) { printf("WRONG: the adapter does not open: %08lx\n", status); wrong = 1; return 0; }
    doing = "the adapter's memory";
    memory.adapter = open.adapter;
    if ((status = query_memory(&memory))) { printf("WRONG: no answer about its memory: %08lx\n", status); wrong = 1; }
    close.adapter = open.adapter;
    close_adapter(&close);

    printf("display: %lux%lu at %lu Hz, %d modes, %S; %llu MB for graphics\n", mode.dmPelsWidth, mode.dmPelsHeight,
           mode.dmDisplayFrequency, modes, device.DeviceString, (unsigned long long)memory.budget >> 20);
    return 0;
}

int main(void)
{
    HMODULE gdi32 = LoadLibraryA("gdi32.dll");
    int i;

    open_adapter = (void *)GetProcAddress(gdi32, "D3DKMTOpenAdapterFromGdiDisplayName");
    query_memory = (void *)GetProcAddress(gdi32, "D3DKMTQueryVideoMemoryInfo");
    close_adapter = (void *)GetProcAddress(gdi32, "D3DKMTCloseAdapter");

    for (i = 0; i < 2; i++)
    {
        HANDLE thread = CreateThread(NULL, 0, ask, NULL, 0, NULL);

        if (WaitForSingleObject(thread, 10000))
        {
            printf("WRONG: no answer after 10 s, asked for %s\n", doing);
            fflush(stdout);
            TerminateProcess(GetCurrentProcess(), 1);
        }
    }
    fflush(stdout);
    return wrong;
}
