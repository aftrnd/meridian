/* Real full screen at a size below the screen's, as a Direct3D 9 game asks
 * for it.
 *
 * fullscreen.c for Direct3D 9. A game of that time makes its device in a
 * window and resets it with Windowed off and the back buffer of the mode it
 * wants. Here Direct3D 9 is DXVK on Vulkan, so the picture reaches the screen
 * through a Vulkan swap chain of the game's size on a window that covers a
 * larger screen: the path of every Direct3D 8 and 9 game and of every Vulkan
 * game in full screen.
 *
 *   fullscreen9.exe [width height [seconds]]
 *
 * It prints what fullscreen.c prints for a pass, under the name "d3d9": what
 * the program is told before, during and after, "picture right" from the back
 * buffer, "ready d3d9" while the picture is up, and the frames it showed. Each
 * frame waits for the screen's refresh (VSync on), so a healthy run shows as
 * many frames a second as the screen has refreshes.
 *
 * The picture is fullscreen.c's, made of cleared rectangles: grey, a one-pixel
 * white frame on the back buffer's edges, a square in each corner (red, green,
 * blue and yellow from the top left) and in the middle 128 white columns one
 * pixel wide on black. */

#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>

static UINT width = 2560, height = 1440;
static IDirect3DDevice9 *device;

static void check(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) return;
    fprintf(stderr, "%s failed: 0x%08lx\n", what, (unsigned long)hr);
    exit(2);
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_CLOSE) exit(3);
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static void pump(void)
{
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
}

/* A rectangle in the back buffer's pixels. */
static void fill(LONG x, LONG y, LONG w, LONG h, D3DCOLOR color)
{
    D3DRECT rect = {x, y, x + w, y + h};
    check(IDirect3DDevice9_Clear(device, 1, &rect, D3DCLEAR_TARGET, color, 1.0f, 0), "Clear");
}

static void picture(void)
{
    LONG W = width, H = height, cx = W / 2 - 128, cy = H / 2 - 128;
    int i;
    fill(0, 0, W, H, D3DCOLOR_XRGB(128, 128, 128));
    fill(0, 0, W, 1, D3DCOLOR_XRGB(255, 255, 255));
    fill(0, H - 1, W, 1, D3DCOLOR_XRGB(255, 255, 255));
    fill(0, 0, 1, H, D3DCOLOR_XRGB(255, 255, 255));
    fill(W - 1, 0, 1, H, D3DCOLOR_XRGB(255, 255, 255));
    fill(1, 1, 64, 64, D3DCOLOR_XRGB(255, 0, 0));
    fill(W - 65, 1, 64, 64, D3DCOLOR_XRGB(0, 255, 0));
    fill(1, H - 65, 64, 64, D3DCOLOR_XRGB(0, 0, 255));
    fill(W - 65, H - 65, 64, 64, D3DCOLOR_XRGB(255, 255, 0));
    fill(cx, cy, 256, 256, D3DCOLOR_XRGB(0, 0, 0));
    for (i = 0; i < 128; i++) fill(cx + 2 * i, cy, 1, 256, D3DCOLOR_XRGB(255, 255, 255));
}

/* Read the picture back from the back buffer, before it is shown: grey, the
 * white frame, the red corner and the first two columns. */
static int picture_right(void)
{
    const struct { UINT x, y; D3DCOLOR color; } want[] =
    {
        {width / 2, 100, D3DCOLOR_XRGB(128, 128, 128)}, {width / 2, 0, D3DCOLOR_XRGB(255, 255, 255)},
        {10, 10, D3DCOLOR_XRGB(255, 0, 0)}, {width / 2 - 128, height / 2, D3DCOLOR_XRGB(255, 255, 255)},
        {width / 2 - 127, height / 2, D3DCOLOR_XRGB(0, 0, 0)},
    };
    IDirect3DSurface9 *back, *copy;
    D3DLOCKED_RECT lock;
    int i, wrong = 0;

    check(IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &back), "GetBackBuffer");
    check(IDirect3DDevice9_CreateOffscreenPlainSurface(device, width, height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM,
                                                       &copy, NULL), "CreateOffscreenPlainSurface");
    check(IDirect3DDevice9_GetRenderTargetData(device, back, copy), "GetRenderTargetData");
    check(IDirect3DSurface9_LockRect(copy, &lock, NULL, D3DLOCK_READONLY), "LockRect");
    for (i = 0; i < (int)ARRAYSIZE(want); i++)
    {
        D3DCOLOR is = *(D3DCOLOR *)((BYTE *)lock.pBits + want[i].y * lock.Pitch + want[i].x * 4) & 0xffffff;
        if (is != (want[i].color & 0xffffff))
        {
            printf("%-14s pixel %u,%u is %06lx, expected %06lx\n", "", want[i].x, want[i].y, (unsigned long)is,
                   (unsigned long)(want[i].color & 0xffffff));
            wrong++;
        }
    }
    IDirect3DSurface9_UnlockRect(copy);
    IDirect3DSurface9_Release(copy);
    IDirect3DSurface9_Release(back);
    return !wrong;
}

/* What the program is told, in one line. */
static void report(const char *when, HWND hwnd)
{
    DEVMODEA mode = {.dmSize = sizeof(mode)};
    MONITORINFO monitor = {.cbSize = sizeof(monitor)};
    RECT client = {0};

    EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &mode);
    GetMonitorInfoA(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &monitor);
    if (hwnd) GetClientRect(hwnd, &client);
    printf("%-14s display mode %lux%lu, monitor %ldx%ld", when, mode.dmPelsWidth, mode.dmPelsHeight,
           monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top);
    if (hwnd) printf(", window %ldx%ld", client.right, client.bottom);
    if (device)
    {
        D3DPRESENT_PARAMETERS told;
        IDirect3DSwapChain9 *chain;
        check(IDirect3DDevice9_GetSwapChain(device, 0, &chain), "GetSwapChain");
        check(IDirect3DSwapChain9_GetPresentParameters(chain, &told), "GetPresentParameters");
        IDirect3DSwapChain9_Release(chain);
        printf(", buffers %ux%u, %s", told.BackBufferWidth, told.BackBufferHeight,
               told.Windowed ? "windowed" : "full screen");
    }
    printf("\n");
    fflush(stdout);
}

int main(int argc, char **argv)
{
    D3DPRESENT_PARAMETERS pp = {0};
    LARGE_INTEGER freq, start, t;
    WNDCLASSA wc = {0};
    double seconds = 4;
    IDirect3D9 *d3d;
    int frames = 0;
    HWND hwnd;

    if (argc >= 3) { width = atoi(argv[1]); height = atoi(argv[2]); }
    if (argc >= 4) seconds = atof(argv[3]);

    wc.lpfnWndProc = window_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "fullscreen9";
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    RegisterClassA(&wc);
    report("start:", NULL);

    hwnd = CreateWindowExA(0, "fullscreen9", "Full screen test, Direct3D 9", WS_OVERLAPPEDWINDOW, 100, 100, 1280, 720,
                           NULL, NULL, GetModuleHandleA(NULL), NULL);
    ShowWindow(hwnd, SW_SHOW);
    pump();

    pp.BackBufferWidth = width;
    pp.BackBufferHeight = height;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = hwnd;
    pp.Windowed = TRUE;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (!(d3d = Direct3DCreate9(D3D_SDK_VERSION))) { fprintf(stderr, "no Direct3D 9\n"); return 2; }
    check(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device),
          "CreateDevice");
    report("d3d9 before:", hwnd);

    pp.Windowed = FALSE;
    check(IDirect3DDevice9_Reset(device, &pp), "Reset to full screen");
    pump();

    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    for (;;)
    {
        double elapsed;
        check(IDirect3DDevice9_BeginScene(device), "BeginScene");
        picture();
        check(IDirect3DDevice9_EndScene(device), "EndScene");
        if (frames == 29) printf("%-14s picture %s\n", "", picture_right() ? "right" : "wrong");
        check(IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL), "Present");
        pump();
        if (++frames == 30)
        {
            report("d3d9 during:", hwnd);
            printf("ready d3d9\n");
            fflush(stdout);
        }
        QueryPerformanceCounter(&t);
        elapsed = (double)(t.QuadPart - start.QuadPart) / freq.QuadPart;
        if (elapsed >= seconds)
        {
            printf("%-14s %d frames in %.1f s, %.1f a second\n", "", frames, elapsed, frames / elapsed);
            break;
        }
    }

    pp.Windowed = TRUE;
    check(IDirect3DDevice9_Reset(device, &pp), "Reset to a window");
    pump();
    report("d3d9 after:", hwnd);
    IDirect3DDevice9_Release(device);
    device = NULL;
    IDirect3D9_Release(d3d);
    DestroyWindow(hwnd);
    pump();
    report("end:", NULL);
    return 0;
}
