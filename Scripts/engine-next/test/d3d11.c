/* A small Direct3D 11 program: does the engine draw, is the picture right, and
 * what does a frame cost?
 *
 * It draws a grid of rectangles into a 1280x720 window, each with its own
 * constants, so a frame is made of many small draw calls. That is the work
 * that keeps a game's main thread busy, and all of it crosses from the
 * program's x86 code into Direct3D. The window stays hidden unless WATCH is
 * set in the environment.
 *
 *   d3d11.exe [seconds per scene]
 *
 * It prints one line per scene, tab separated:
 *   draws per frame, frames per second, ms in the draw calls, ms in Present
 * and first checks one frame's pixels. Exit code 0 means they were right. */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>

#define WIDTH  1280
#define HEIGHT 720

static const char shader[] =
    "cbuffer c : register(b0) { float4 rect; float4 color; };\n"
    "float4 vs(uint id : SV_VertexID) : SV_Position {\n"
    "  float2 p = float2(id & 1, id >> 1);\n"
    "  return float4(rect.xy + p * rect.zw, 0.5, 1); }\n"
    "float4 ps() : SV_Target { return color; }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static IDXGISwapChain *swapchain;
static ID3D11RenderTargetView *target;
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

static double now(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER t;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1000.0 / freq.QuadPart;
}

static ID3DBlob *compile(const char *entry, const char *profile)
{
    ID3DBlob *code = NULL, *errors = NULL;
    HRESULT hr = D3DCompile(shader, sizeof(shader) - 1, NULL, NULL, NULL, entry, profile, 0, 0, &code, &errors);
    if (errors) fprintf(stderr, "%s", (char *)ID3D10Blob_GetBufferPointer(errors));
    check(hr, "D3DCompile");
    return code;
}

/* Rectangle i of count, in a grid that fills the window. */
static void draw(int i, int count, float blue)
{
    D3D11_MAPPED_SUBRESOURCE map;
    int columns = 1, rows;
    float data[8];

    while (columns * columns < count) columns++;
    rows = (count + columns - 1) / columns;
    data[0] = -1.0f + 2.0f * (i % columns) / columns;
    data[1] = 1.0f - 2.0f * (i / columns) / rows;
    data[2] = 2.0f / columns;
    data[3] = -2.0f / rows;
    data[4] = (float)(i % columns) / columns;
    data[5] = (float)(i / columns) / rows;
    data[6] = blue;
    data[7] = 1.0f;
    check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &map), "Map");
    memcpy(map.pData, data, sizeof(data));
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)constants, 0);
    ID3D11DeviceContext_Draw(context, 4, 0);
}

static void frame(int count, float blue)
{
    static const float black[4] = { 0, 0, 0, 1 };
    int i;
    ID3D11DeviceContext_OMSetRenderTargets(context, 1, &target, NULL);
    ID3D11DeviceContext_ClearRenderTargetView(context, target, black);
    for (i = 0; i < count; i++) draw(i, count, blue);
}

/* Draw a 2 by 2 grid and read it back: the four corners have known colours. */
static int check_picture(void)
{
    static const struct { int x, y; BYTE r, g; } want[] =
        { { 8, 8, 0, 0 }, { WIDTH - 8, 8, 128, 0 }, { 8, HEIGHT - 8, 0, 128 }, { WIDTH - 8, HEIGHT - 8, 128, 128 } };
    D3D11_MAPPED_SUBRESOURCE map;
    ID3D11Texture2D *back, *copy;
    D3D11_TEXTURE2D_DESC desc;
    int i, wrong = 0;

    frame(4, 1.0f);
    check(IDXGISwapChain_GetBuffer(swapchain, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
    ID3D11Texture2D_GetDesc(back, &desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    check(ID3D11Device_CreateTexture2D(device, &desc, NULL, &copy), "CreateTexture2D");
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy, (ID3D11Resource *)back);
    check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map), "Map for reading");
    for (i = 0; i < 4; i++)
    {
        BYTE *p = (BYTE *)map.pData + want[i].y * map.RowPitch + want[i].x * 4;
        if (abs(p[0] - want[i].r) > 1 || abs(p[1] - want[i].g) > 1 || p[2] != 255)
        {
            fprintf(stderr, "pixel %d,%d is %d %d %d, expected %d %d 255\n", want[i].x, want[i].y, p[0], p[1], p[2], want[i].r, want[i].g);
            wrong++;
        }
    }
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)copy, 0);
    ID3D11Texture2D_Release(copy);
    ID3D11Texture2D_Release(back);
    return wrong;
}

static UINT sync_interval;

static void scene(int count, double seconds)
{
    double start = now(), begin, drawing = 0, presenting = 0;
    int frames = 0, warm = 0;

    for (;;)
    {
        double a, b, c;
        pump();
        a = now();
        /* the first half second fills caches and is not counted */
        if (!warm && a - start > 500) { warm = 1; begin = a; frames = 0; drawing = presenting = 0; }
        if (warm && a - begin > seconds * 1000) break;
        frame(count, (frames & 255) / 255.0f);
        b = now();
        check(IDXGISwapChain_Present(swapchain, sync_interval, 0), "Present");
        c = now();
        drawing += b - a;
        presenting += c - b;
        frames++;
    }
    printf("%d\t%.1f\t%.3f\t%.3f\n", count, frames * 1000.0 / (now() - begin), drawing / frames, presenting / frames);
    fflush(stdout);
}

int main(int argc, char **argv)
{
    static const int counts[] = { 1, 1000, 5000, 20000 };
    double seconds = argc > 1 ? atof(argv[1]) : 3;
    WNDCLASSA wc = { 0 };
    DXGI_SWAP_CHAIN_DESC sd = { 0 };
    D3D11_BUFFER_DESC bd = { 0 };
    D3D11_VIEWPORT vp = { 0, 0, WIDTH, HEIGHT, 0, 1 };
    RECT rect = { 0, 0, WIDTH, HEIGHT };
    D3D_FEATURE_LEVEL level;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11RasterizerState *raster;
    D3D11_RASTERIZER_DESC rd = { D3D11_FILL_SOLID, D3D11_CULL_NONE };
    ID3D11Texture2D *back;
    ID3DBlob *code;
    IDXGIDevice *dxgi;
    IDXGIAdapter *adapter;
    DXGI_ADAPTER_DESC ad;
    HWND hwnd;
    int i, wrong;

    wc.lpfnWndProc = window_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3d11test";
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    RegisterClassA(&wc);
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    hwnd = CreateWindowA("d3d11test", "Direct3D 11 test", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                         rect.right - rect.left, rect.bottom - rect.top, NULL, NULL, wc.hInstance, NULL);
    if (getenv("WATCH")) ShowWindow(hwnd, SW_SHOW);
    pump();

    sd.BufferDesc.Width = WIDTH;
    sd.BufferDesc.Height = HEIGHT;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.OutputWindow = hwnd;
    sd.Windowed = TRUE;
    check(D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION,
                                        &sd, &swapchain, &device, &level, &context), "D3D11CreateDeviceAndSwapChain");
    check(ID3D11Device_QueryInterface(device, &IID_IDXGIDevice, (void **)&dxgi), "IDXGIDevice");
    check(IDXGIDevice_GetAdapter(dxgi, &adapter), "GetAdapter");
    check(IDXGIAdapter_GetDesc(adapter, &ad), "GetDesc");
    fprintf(stderr, "adapter %ls, feature level %x\n", ad.Description, level);

    check(IDXGISwapChain_GetBuffer(swapchain, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)back, NULL, &target), "CreateRenderTargetView");
    ID3D11Texture2D_Release(back);

    code = compile("vs", "vs_5_0");
    check(ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &vs), "CreateVertexShader");
    code = compile("ps", "ps_5_0");
    check(ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &ps), "CreatePixelShader");
    check(ID3D11Device_CreateRasterizerState(device, &rd, &raster), "CreateRasterizerState");

    bd.ByteWidth = 32;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    check(ID3D11Device_CreateBuffer(device, &bd, NULL, &constants), "CreateBuffer");

    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, ps, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 1, &constants);
    ID3D11DeviceContext_PSSetConstantBuffers(context, 0, 1, &constants);
    ID3D11DeviceContext_RSSetState(context, raster);
    ID3D11DeviceContext_RSSetViewports(context, 1, &vp);

    wrong = check_picture();
    fprintf(stderr, "picture: %s\n", wrong ? "WRONG" : "right");
    if (argc > 2)
    {
        /* frames held for the display, as a game's vertical sync setting does */
        DEVMODEA mode = { .dmSize = sizeof(mode) };
        EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &mode);
        sync_interval = atoi(argv[2]);
        fprintf(stderr, "Windows is told the display runs at %lu Hz\n", mode.dmDisplayFrequency);
        scene(1, seconds);
        return wrong ? 1 : 0;
    }
    for (i = 0; i < ARRAYSIZE(counts); i++) scene(counts[i], seconds);
    return wrong ? 1 : 0;
}
