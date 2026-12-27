/* What a program sees of the screen, and a window of 800x600 in its middle that stays for a moment. */
#include <windows.h>
#include <stdio.h>
int main(int argc, char **argv)
{
    DEVMODEW m = { .dmSize = sizeof(m) }, o = { .dmSize = sizeof(o) }; MONITORINFO mi = { sizeof(mi) }; HWND w; RECT r; MSG msg; int i, big = 0; DWORD end;
    EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &m);
    for (i = 0; EnumDisplaySettingsW(NULL, i, &o); i++) if ((int)o.dmPelsWidth > big) big = o.dmPelsWidth;
    GetMonitorInfoW(MonitorFromPoint((POINT){0,0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    w = CreateWindowExW(WS_EX_TOPMOST, L"Static", L"screen test", WS_POPUP | WS_VISIBLE, 100, 100, 800, 600, NULL, NULL, NULL, NULL);
    GetClientRect(w, &r);
    printf("mode %lux%lu at %lu Hz, widest mode %d, metrics %dx%d, all screens %dx%d, monitor %ldx%ld, window %ldx%ld\n", m.dmPelsWidth, m.dmPelsHeight, m.dmDisplayFrequency, big,
        GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN), mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, r.right, r.bottom);
    fflush(stdout);
    for (end = GetTickCount() + (argc > 1 ? atoi(argv[1]) : 2000); (int)(end - GetTickCount()) > 0; Sleep(20)) while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    return 0;
}
