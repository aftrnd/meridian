/* Real full screen at a size below the screen's: what a game is told, and
 * what the Mac shows.
 *
 * A game that goes full screen at 2560x1440 on a 5K screen asks Windows for
 * that display mode. With Wine's EmulateModeset on, the mode changes for the
 * Windows programs alone: the screen keeps its own, and Wine scales the full
 * screen window up to it. This program does what a Direct3D 11 game does: a
 * swap chain that may change the mode, then ResizeTarget, SetFullscreenState
 * and ResizeBuffers. It draws for a few seconds and leaves full screen.
 *
 *   fullscreen.exe [width height [seconds [plain | metalfx]]]
 *
 * It goes full screen with DXMT's own present ("plain"), or with MetalFX
 * (DXMT_METALFX_SPATIAL_SWAPCHAIN=1, which DXMT reads as each swap chain is
 * made), or one after the other. Apple's Metal HUD shows its full panel only
 * for a process's first swap chain, so to read it run one pass a process.
 * Before, during and after each it prints what the program is told: the
 * display mode, the monitor, the window's client area and the swap chain's
 * buffers. It reads its picture back from the buffer once ("picture right"),
 * and while the picture is up it prints "ready <pass>", for a check from the
 * Mac's side.
 *
 * The picture: grey, a one-pixel white frame on the back buffer's edges, a
 * square in each corner (red, green, blue and yellow from the top left) and in
 * the middle 128 white columns one pixel wide on black, so a capture shows
 * whether all of the picture reaches the screen and how it was scaled. */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char shader[] =
    "cbuffer c : register(b0) { float4 rect; float4 color; };\n"
    "float4 vs(uint id : SV_VertexID) : SV_Position {\n"
    "  float2 p = float2(id & 1, id >> 1);\n"
    "  return float4(rect.xy + p * rect.zw, 0.5, 1); }\n"
    "float4 ps() : SV_Target { return color; }\n";

static UINT width = 2560, height = 1440;
static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11Buffer *constants;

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

static ID3DBlob *compile(const char *entry, const char *profile)
{
    ID3DBlob *code = NULL, *errors = NULL;
    HRESULT hr = D3DCompile(shader, sizeof(shader) - 1, NULL, NULL, NULL, entry, profile, 0, 0, &code, &errors);
    if (errors) fprintf(stderr, "%s", (char *)ID3D10Blob_GetBufferPointer(errors));
    check(hr, "D3DCompile");
    return code;
}

/* A rectangle in the back buffer's pixels. */
static void fill(float x, float y, float w, float h, float r, float g, float b)
{
    D3D11_MAPPED_SUBRESOURCE map;
    float *c;
    check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &map), "Map");
    c = map.pData;
    c[0] = 2 * x / width - 1;
    c[1] = 1 - 2 * y / height;
    c[2] = 2 * w / width;
    c[3] = -2 * h / height;
    c[4] = r; c[5] = g; c[6] = b; c[7] = 1;
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)constants, 0);
    ID3D11DeviceContext_Draw(context, 4, 0);
}

static void picture(void)
{
    float W = width, H = height, cx = W / 2 - 128, cy = H / 2 - 128;
    int i;
    fill(0, 0, W, H, 0.5f, 0.5f, 0.5f);
    fill(0, 0, W, 1, 1, 1, 1);
    fill(0, H - 1, W, 1, 1, 1, 1);
    fill(0, 0, 1, H, 1, 1, 1);
    fill(W - 1, 0, 1, H, 1, 1, 1);
    fill(1, 1, 64, 64, 1, 0, 0);
    fill(W - 65, 1, 64, 64, 0, 1, 0);
    fill(1, H - 65, 64, 64, 0, 0, 1);
    fill(W - 65, H - 65, 64, 64, 1, 1, 0);
    fill(cx, cy, 256, 256, 0, 0, 0);
    for (i = 0; i < 128; i++) fill(cx + 2 * i, cy, 1, 256, 1, 1, 1);
}

/* Read the picture back from the swap chain's buffer, before it is shown:
 * grey, the white frame, the red corner and the first two columns. */
static int picture_right(IDXGISwapChain *swapchain)
{
    const struct { UINT x, y, r, g, b; } want[] =
    {
        {width / 2, 100, 512, 512, 512}, {width / 2, 0, 1023, 1023, 1023}, {10, 10, 1023, 0, 0},
        {width / 2 - 128, height / 2, 1023, 1023, 1023}, {width / 2 - 127, height / 2, 0, 0, 0},
    };
    D3D11_MAPPED_SUBRESOURCE map;
    ID3D11Texture2D *back, *copy;
    D3D11_TEXTURE2D_DESC desc;
    int i, wrong = 0;

    check(IDXGISwapChain_GetBuffer(swapchain, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
    ID3D11Texture2D_GetDesc(back, &desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    check(ID3D11Device_CreateTexture2D(device, &desc, NULL, &copy), "CreateTexture2D");
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy, (ID3D11Resource *)back);
    check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map), "Map for reading");
    for (i = 0; i < (int)ARRAYSIZE(want); i++)
    {
        UINT v = *(UINT *)((BYTE *)map.pData + want[i].y * map.RowPitch + want[i].x * 4);
        UINT r = v & 0x3ff, g = (v >> 10) & 0x3ff, b = (v >> 20) & 0x3ff;
        if (abs((int)r - (int)want[i].r) > 1 || abs((int)g - (int)want[i].g) > 1 || abs((int)b - (int)want[i].b) > 1)
        {
            printf("%-14s pixel %u,%u is %u %u %u, expected %u %u %u\n", "", want[i].x, want[i].y, r, g, b,
                   want[i].r, want[i].g, want[i].b);
            wrong++;
        }
    }
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)copy, 0);
    ID3D11Texture2D_Release(copy);
    ID3D11Texture2D_Release(back);
    return !wrong;
}

static ID3D11RenderTargetView *target_view(IDXGISwapChain *swapchain)
{
    ID3D11Texture2D *buffer;
    ID3D11RenderTargetView *view;
    check(IDXGISwapChain_GetBuffer(swapchain, 0, &IID_ID3D11Texture2D, (void **)&buffer), "GetBuffer");
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)buffer, NULL, &view), "CreateRenderTargetView");
    ID3D11Texture2D_Release(buffer);
    return view;
}

/* What the program is told, in one line. */
static void report(const char *when, HWND hwnd, IDXGISwapChain *swapchain)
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
    if (swapchain)
    {
        DXGI_SWAP_CHAIN_DESC desc;
        BOOL full = FALSE;
        IDXGISwapChain_GetDesc(swapchain, &desc);
        IDXGISwapChain_GetFullscreenState(swapchain, &full, NULL);
        printf(", buffers %ux%u, %s", desc.BufferDesc.Width, desc.BufferDesc.Height, full ? "full screen" : "windowed");
    }
    printf("\n");
    fflush(stdout);
}

static void pass(const char *name, int metalfx, double seconds)
{
    DXGI_SWAP_CHAIN_DESC desc = {0};
    IDXGISwapChain *swapchain;
    ID3D11RenderTargetView *view;
    IDXGIDevice *dxgi_device;
    IDXGIAdapter *adapter;
    IDXGIFactory *factory;
    D3D11_VIEWPORT viewport = {0, 0, 0, 0, 0, 1};
    LARGE_INTEGER freq, start, t;
    DXGI_MODE_DESC mode;
    char label[32];
    int frames = 0;
    HWND hwnd;

    SetEnvironmentVariableA("DXMT_METALFX_SPATIAL_SWAPCHAIN", metalfx ? "1" : NULL);
    hwnd = CreateWindowExA(0, "fullscreen", "Full screen test", WS_OVERLAPPEDWINDOW, 100, 100, 1280, 720,
                           NULL, NULL, GetModuleHandleA(NULL), NULL);
    ShowWindow(hwnd, SW_SHOW);
    pump();

    desc.BufferDesc.Width = width;
    desc.BufferDesc.Height = height;
    desc.BufferDesc.RefreshRate.Numerator = 60;
    desc.BufferDesc.RefreshRate.Denominator = 1;
    desc.BufferDesc.Format = DXGI_FORMAT_R10G10B10A2_UNORM;  /* what Far Far West draws */
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.OutputWindow = hwnd;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;

    check(ID3D11Device_QueryInterface(device, &IID_IDXGIDevice, (void **)&dxgi_device), "IDXGIDevice");
    check(IDXGIDevice_GetAdapter(dxgi_device, &adapter), "GetAdapter");
    check(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory, (void **)&factory), "GetParent");
    check(IDXGIFactory_CreateSwapChain(factory, (IUnknown *)device, &desc, &swapchain), "CreateSwapChain");
    snprintf(label, sizeof(label), "%s before:", name);
    report(label, hwnd, swapchain);

    mode = desc.BufferDesc;
    check(IDXGISwapChain_ResizeTarget(swapchain, &mode), "ResizeTarget");
    check(IDXGISwapChain_SetFullscreenState(swapchain, TRUE, NULL), "SetFullscreenState");
    pump();
    check(IDXGISwapChain_ResizeBuffers(swapchain, 0, width, height, DXGI_FORMAT_UNKNOWN, desc.Flags), "ResizeBuffers");
    view = target_view(swapchain);
    viewport.Width = width;
    viewport.Height = height;

    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    for (;;)
    {
        double elapsed;
        ID3D11DeviceContext_OMSetRenderTargets(context, 1, &view, NULL);
        ID3D11DeviceContext_RSSetViewports(context, 1, &viewport);
        picture();
        if (frames == 29) printf("%-14s picture %s\n", "", picture_right(swapchain) ? "right" : "wrong");
        check(IDXGISwapChain_Present(swapchain, 1, 0), "Present");
        pump();
        if (++frames == 30)
        {
            snprintf(label, sizeof(label), "%s during:", name);
            report(label, hwnd, swapchain);
            printf("ready %s\n", name);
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

    check(IDXGISwapChain_SetFullscreenState(swapchain, FALSE, NULL), "SetFullscreenState(FALSE)");
    pump();
    snprintf(label, sizeof(label), "%s after:", name);
    report(label, hwnd, swapchain);
    ID3D11RenderTargetView_Release(view);
    IDXGISwapChain_Release(swapchain);
    IDXGIFactory_Release(factory);
    IDXGIAdapter_Release(adapter);
    IDXGIDevice_Release(dxgi_device);
    DestroyWindow(hwnd);
    pump();
}

int main(int argc, char **argv)
{
    WNDCLASSA wc = {0};
    D3D11_BUFFER_DESC cb = {32, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3DBlob *code;
    const char *only = NULL;
    double seconds = 4;

    if (argc >= 3) { width = atoi(argv[1]); height = atoi(argv[2]); }
    if (argc >= 4) seconds = atof(argv[3]);
    if (argc >= 5) only = argv[4];

    wc.lpfnWndProc = window_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "fullscreen";
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    RegisterClassA(&wc);
    report("start:", NULL, NULL);

    check(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &device, NULL,
                            &context), "D3D11CreateDevice");
    code = compile("vs", "vs_5_0");
    check(ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code),
                                          NULL, &vs), "CreateVertexShader");
    code = compile("ps", "ps_5_0");
    check(ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code),
                                         NULL, &ps), "CreatePixelShader");
    check(ID3D11Device_CreateBuffer(device, &cb, NULL, &constants), "CreateBuffer");
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, ps, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 1, &constants);
    ID3D11DeviceContext_PSSetConstantBuffers(context, 0, 1, &constants);

    if (!only || !strcmp(only, "plain")) pass("plain", 0, seconds);
    if (!only || !strcmp(only, "metalfx")) pass("metalfx", 1, seconds);
    report("end:", NULL, NULL);
    return 0;
}
