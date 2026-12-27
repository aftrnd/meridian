/* A plain window that stays up for a while: hold.exe [seconds]
 *
 * For run-hold.sh, which looks from the Mac's side where the window is. Prints
 * "ready" once the window is shown.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    DWORD until = GetTickCount() + (argc > 1 ? atoi(argv[1]) : 4) * 1000;
    WNDCLASSA cls = { 0 };
    HWND window;
    MSG msg;

    cls.lpfnWndProc = DefWindowProcA;
    cls.hInstance = GetModuleHandleA(NULL);
    cls.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    cls.lpszClassName = "hold";
    RegisterClassA(&cls);
    window = CreateWindowExA(0, "hold", "hold test", WS_OVERLAPPEDWINDOW, 300, 300, 400, 300,
                             NULL, NULL, cls.hInstance, NULL);
    if (!window) return 1;
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    UpdateWindow(window);
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("ready\n");

    while ((int)(until - GetTickCount()) > 0)
    {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        Sleep(20);
    }
    return 0;
}
