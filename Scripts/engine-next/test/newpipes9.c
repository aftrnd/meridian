/* Does the picture stand still when a Direct3D 9 frame draws with shaders that
 * were never used before?
 *
 * A driver without pipeline libraries compiles a pipeline in full at its first
 * draw. DXVK can hand that to its worker threads and leave the draw out until
 * the pipeline is there (dxvk.compilePipelinesInBackground). Three things have
 * to hold then: the frames go on, the picture is whole once the compiles are
 * done, and a picture that is drawn only once does not lose a draw.
 *
 *   newpipes9.exe <seed> [frames] [lines of math]
 *
 * 24 pairs of shaders, new for a new seed. The first is drawn in every frame.
 * From frame 35 on, another is drawn for the first time every fifth frame. In
 * frame 60 a pair is drawn for its first time into a render target that is
 * used once, and in frame 90 a pair goes first to the back buffer and at once
 * to another such target. After the frames and a second of plain ones,
 * everything is drawn once more for the picture. Nothing is shown.
 *
 * The frames that have to wait for a compile are not counted: 60 and 90, and
 * the first, because a back buffer that has never been drawn to could be a
 * picture made once, too. Its wait is seen in frame 1, where the program meets
 * the thread that replays its draws. Each frame over 50 ms is named on stderr.
 *
 * Output, tab separated: frames, ms of the middle frame, ms of the longest
 * that is counted, counted frames over 50 ms, the picture's checksum, and for
 * each of the two targets the pixels that were drawn in it (0 means the draw
 * was left out). */

#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 1280, HEIGHT = 720, PAIRS = 24, EXTRA = 2, COLUMNS = 8, ROWS = 4 };

struct vertex { float p[3]; };
static const struct vertex quad[4] = { { { 0, 0 } }, { { 1, 0 } }, { { 0, 1 } }, { { 1, 1 } } };

static IDirect3DDevice9 *device;
static IDirect3DVertexShader9 *vertex_shaders[PAIRS + EXTRA];
static IDirect3DPixelShader9 *pixel_shaders[PAIRS + EXTRA];

static void check(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) return;
    fprintf(stderr, "%s failed: 0x%08lx\n", what, (unsigned long)hr);
    exit(2);
}

static double now(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER t;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1e3 / freq.QuadPart;
}

/* A pair's own code: lines of arithmetic that no other pair and no other seed has. */
static void make_pair(int seed, int pair, int lines)
{
    static char text[65536];
    ID3DBlob *code = NULL, *errors = NULL;
    char *p = text;
    HRESULT hr;

    p += sprintf(p, "float4 place : register(c0);\n"
                    "struct V { float4 p : POSITION; float4 c : COLOR0; };\n"
                    "V vs(float3 q : POSITION) { V o; float4 a = float4(q.xy, %d.5, %d.25);\n", seed % 1000, pair);
    for (int i = 0; i < lines; i++)
        p += sprintf(p, "  a = a * %d.%03d + sin(a.yzwx * %d.%03d) * 0.001;\n", 1, (seed + pair * 37 + i * 11) % 7, (seed * 3 + i) % 9 + 1, (pair * 101 + i * 13) % 1000);
    p += sprintf(p, "  o.p = float4(q.xy * place.zw + place.xy, 0.5, 1); o.c = float4(frac(a.xyz * 0.001) * 0.001 + float3(%d, %d, %d) / 64.0, 1); return o; }\n",
                 (seed + pair * 7) & 63, (seed / 7 + pair * 13) & 63, (seed / 49 + pair * 29) & 63);
    p += sprintf(p, "float4 ps(V v) : COLOR { float4 a = v.c;\n");
    for (int i = 0; i < lines; i++)
        p += sprintf(p, "  a.xyz += cos(a.zxy * %d.%03d) * 0.00001;\n", (seed + i) % 5 + 1, (seed + pair * 53 + i * 17) % 1000);
    p += sprintf(p, "  return float4(v.c.xyz + a.xyz * 0.00001, 1); }\n");

    hr = D3DCompile(text, p - text, NULL, NULL, NULL, "vs", "vs_3_0", 0, 0, &code, &errors);
    if (errors && FAILED(hr)) fprintf(stderr, "%s", (char *)ID3D10Blob_GetBufferPointer(errors));
    check(hr, "D3DCompile vs");
    check(IDirect3DDevice9_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), &vertex_shaders[pair]), "CreateVertexShader");
    ID3D10Blob_Release(code);
    hr = D3DCompile(text, p - text, NULL, NULL, NULL, "ps", "ps_3_0", 0, 0, &code, &errors);
    if (errors && FAILED(hr)) fprintf(stderr, "%s", (char *)ID3D10Blob_GetBufferPointer(errors));
    check(hr, "D3DCompile ps");
    check(IDirect3DDevice9_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), &pixel_shaders[pair]), "CreatePixelShader");
    ID3D10Blob_Release(code);
}

/* One quad with a pair's shaders, in the pair's cell of the grid. */
static void draw_pair(int pair)
{
    float c[4] = { (pair % COLUMNS) * 2.0f / COLUMNS - 1, (pair / COLUMNS % ROWS) * 2.0f / ROWS - 1, 1.6f / COLUMNS, 1.6f / ROWS };
    IDirect3DDevice9_SetVertexShaderConstantF(device, 0, c, 1);
    IDirect3DDevice9_SetVertexShader(device, vertex_shaders[pair]);
    IDirect3DDevice9_SetPixelShader(device, pixel_shaders[pair]);
    IDirect3DDevice9_DrawPrimitiveUP(device, D3DPT_TRIANGLESTRIP, 2, quad, sizeof(struct vertex));
}

static void clear(void)
{
    IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, D3DCOLOR_XRGB(0, 0, 0), 1, 0);
}

/* The pixels of a surface that are not the black it was cleared to, and their checksum. */
static int drawn(IDirect3DSurface9 *from, IDirect3DSurface9 *copy, unsigned *sum)
{
    D3DLOCKED_RECT lock;
    int count = 0;
    check(IDirect3DDevice9_GetRenderTargetData(device, from, copy), "GetRenderTargetData");
    check(IDirect3DSurface9_LockRect(copy, &lock, NULL, D3DLOCK_READONLY), "LockRect");
    *sum = 2166136261u;
    for (int y = 0; y < HEIGHT; y++) for (int x = 0; x < WIDTH; x++)
    {
        DWORD pixel = ((DWORD *)((BYTE *)lock.pBits + y * lock.Pitch))[x] & 0xffffff;
        count += pixel != 0;
        *sum = (*sum ^ pixel) * 16777619u;
    }
    IDirect3DSurface9_UnlockRect(copy);
    return count;
}

/* A pair's quad in a render target of its own, which is drawn this once. */
static int once(int pair, IDirect3DSurface9 *back, IDirect3DSurface9 *copy)
{
    IDirect3DSurface9 *target;
    unsigned sum;
    int count;
    check(IDirect3DDevice9_CreateRenderTarget(device, WIDTH, HEIGHT, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &target, NULL), "CreateRenderTarget");
    check(IDirect3DDevice9_SetRenderTarget(device, 0, target), "SetRenderTarget");
    clear();
    draw_pair(pair);
    count = drawn(target, copy, &sum);
    check(IDirect3DDevice9_SetRenderTarget(device, 0, back), "SetRenderTarget");
    IDirect3DSurface9_Release(target);
    return count;
}

static int by_size(const void *a, const void *b) { return (*(double *)a > *(double *)b) - (*(double *)a < *(double *)b); }

int main(int argc, char **argv)
{
    int seed = argc > 1 ? atoi(argv[1]) : 1, frames = argc > 2 ? atoi(argv[2]) : 200, lines = argc > 3 ? atoi(argv[3]) : 40;
    WNDCLASSA wc = { .lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "newpipes9" };
    static const D3DVERTEXELEMENT9 elements[] = { { 0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0 }, D3DDECL_END() };
    static double ms[4096];
    D3DPRESENT_PARAMETERS pp = { 0 };
    IDirect3DVertexDeclaration9 *layout;
    IDirect3DSurface9 *back, *copy;
    IDirect3D9 *d3d;
    int over = 0, counted = 0, first = 0, second = 0;
    unsigned sum;
    double end;

    if (frames > ARRAYSIZE(ms)) frames = ARRAYSIZE(ms);
    pp.BackBufferWidth = WIDTH; pp.BackBufferHeight = HEIGHT; pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD; pp.Windowed = TRUE; pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D24S8; pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    RegisterClassA(&wc);
    pp.hDeviceWindow = CreateWindowA("newpipes9", "New pipelines", WS_POPUP, 0, 0, WIDTH, HEIGHT, NULL, NULL, wc.hInstance, NULL);
    if (!(d3d = Direct3DCreate9(D3D_SDK_VERSION))) { fprintf(stderr, "no Direct3D 9\n"); return 2; }
    check(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, pp.hDeviceWindow, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device), "CreateDevice");
    for (int pair = 0; pair < PAIRS + EXTRA; pair++) make_pair(seed, pair, lines);
    check(IDirect3DDevice9_CreateVertexDeclaration(device, elements, &layout), "CreateVertexDeclaration");
    check(IDirect3DDevice9_SetVertexDeclaration(device, layout), "SetVertexDeclaration");
    IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE);
    check(IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &back), "GetBackBuffer");
    check(IDirect3DDevice9_CreateOffscreenPlainSurface(device, WIDTH, HEIGHT, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, NULL), "CreateOffscreenPlainSurface");

    for (int f = 0; f < frames; f++)
    {
        double start = now();
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        IDirect3DDevice9_BeginScene(device);
        clear();
        for (int pair = 0; pair < PAIRS; pair++)
            if (!pair || f >= 30 + pair * 5) draw_pair(pair);
        /* its first draw ever, into a picture that is made once */
        if (f == 60) first = once(PAIRS, back, copy);
        /* first to the back buffer, where it can wait, and at once to a picture that is made once */
        if (f == 90) { draw_pair(PAIRS + 1); second = once(PAIRS + 1, back, copy); }
        IDirect3DDevice9_EndScene(device);
        check(IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL), "Present");
        ms[counted] = now() - start;
        if (ms[counted] > 50) fprintf(stderr, "frame %d took %.0f ms\n", f, ms[counted]);
        if (f > 1 && f != 60 && f != 90) over += ms[counted++] > 50;
    }

    /* a second for the last compiles, then the picture */
    end = now() + 1000;
    while (now() < end)
    {
        IDirect3DDevice9_BeginScene(device);
        clear();
        for (int pair = 0; pair < PAIRS; pair++) draw_pair(pair);
        IDirect3DDevice9_EndScene(device);
        check(IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL), "Present");
    }
    IDirect3DDevice9_BeginScene(device);
    clear();
    for (int pair = 0; pair < PAIRS; pair++) draw_pair(pair);
    IDirect3DDevice9_EndScene(device);
    drawn(back, copy, &sum);

    qsort(ms, counted, sizeof(*ms), by_size);
    printf("%d\t%.1f\t%.1f\t%d\t%08x\t%d\t%d\n", frames, ms[counted / 2], ms[counted - 1], over, sum, first, second);
    return 0;
}
