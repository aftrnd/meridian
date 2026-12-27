/* Frames built like a game's, of work known in advance: is DXMT's frame log
 * (DXMT_FRAME_LOG) right about them, and what does writing it cost?
 *
 *   frames.exe [seconds] [name=value]...
 *
 * A frame is
 *   shadows   500 small draws into a 2048x2048 depth texture
 *   scene     a full-screen draw and 100 small ones, 2560x1440, colour and depth
 *             (draws=<n> for another number: the work of the game's thread)
 *   upscale   one dispatch over 5120x2880, in groups of 8x8 pixels
 *   post      a full-screen draw into the 5120x2880 back buffer
 * and each of the last two reads what the one before it made.
 *
 *   scene=<n> upscale=<n>   steps of work a pixel in each (200 and 50)
 *   queries=<n>             timestamp queries around every pass, as a game's own
 *                           profiler makes them, n pairs a pass (0)
 *   before=<n> after=<n>    n small dispatches (256x256 pixels) before the scene
 *                           and after the post pass, with a timestamp after each:
 *                           as many more command buffers. Unreal's profiler cuts
 *                           a frame like that, its heavy passes in the middle (0)
 *   list=<n>                before the scene, n boxes of 1 to 4 pixels a side in
 *                           256x256 pixels without any target, each pixel adding
 *                           one to a counter of its place: how Unreal lists the
 *                           objects whose shadows it traces (0)
 *   fog=<n>                 before the scene, n lights added into a volume of
 *                           214x120x96, each through all its layers (0)
 *   width=<n> height=<n>    the back buffer and the upscale (5120 2880)
 *   new=<n>                 once a second n more draws in the scene, each with a
 *                           pixel shader made at the start and never used (0)
 *   half=<n>                after n seconds the scene fills 1280x720 of its
 *                           texture, as a game's render scale does (0: never)
 *   show=1                  a window on screen; without it nothing is seen
 *   vsync=1                 wait for the display
 *
 * Prints: frames, frames a second, ms in the draw calls, ms in Present. With
 * queries, the ms the first of them gave for every pass, last frame. With a list
 * or fog, whether the last frame's has every pixel it should; if not, exit 1. */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>

static const char source[] =
    "cbuffer c : register(b0) { float4 rect; uint steps; uint3 pad; };\n"
    "float4 vs(uint id : SV_VertexID) : SV_Position {\n"
    "  float2 p = float2(id & 1, id >> 1);\n"
    "  return float4(rect.xy + p * rect.zw, 0.5, 1); }\n"
    "float work(float2 p) { float a = 0; for (uint i = 0; i < steps; i++) a += sin(p.x * i + p.y); return a; }\n"
    "float4 ps(float4 p : SV_Position) : SV_Target { float a = work(p.xy); return float4(a, p.x / 2560, p.y / 1440, 1); }\n"
    "Texture2D<float4> input : register(t0);\n"
    "RWTexture2D<float4> output : register(u0);\n"
    "[numthreads(8, 8, 1)] void cs(uint3 p : SV_DispatchThreadID) { output[p.xy] = input.Load(int3(p.xy / 2, 0)) + work(p.xy); }\n"
    "float4 ps_post(float4 p : SV_Position) : SV_Target { return input.Load(int3(p.xy, 0)); }\n"
    "RWStructuredBuffer<uint> counters : register(u0);\n"
    "struct box { float4 p : SV_Position; nointerpolation float id : ID; };\n"
    "box vs_list(uint id : SV_VertexID, uint i : SV_InstanceID) { box b; uint h = (i + 1) * 2654435761u;\n"
    "  float2 p = float2(60 + (h >> 8) % 110, 90 + (h >> 20) % 110) + float2(id & 1, id >> 1) * float2(1 + (h & 3), 1 + ((h >> 2) & 3));\n"
    "  b.p = float4(p.x / 128 - 1, 1 - p.y / 128, 0.5, 1); b.id = i; return b; }\n"
    "void ps_list(box b) { uint2 at = uint2(b.p.xy); uint was;\n"
    "  InterlockedAdd(counters[at.y * 256 + at.x], work(b.p.xy + b.id) > 1e6 ? 2 : 1, was); }\n"
    "struct layer { float4 p : SV_Position; uint z : SV_RenderTargetArrayIndex; };\n"
    "layer vs_fog(uint id : SV_VertexID, uint i : SV_InstanceID) { layer l; float2 p = float2(id & 1, id >> 1);\n"
    "  l.p = float4(rect.xy + p * rect.zw, 0.5, 1); l.z = i; return l; }\n"
    "float4 ps_fog(float4 p : SV_Position) : SV_Target { return float4(1, work(p.xy) > 1e6, 0, 0); }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static IDXGISwapChain *swapchain;
static ID3D11Buffer *constants;
static ID3D11UnorderedAccessView *output;
static int scene_steps = 200, upscale_steps = 50, draws = 100, queries, width = 5120, height = 2880, half, show, vsync, fresh, before, after, list, fog;

enum { SHADOWS, SCENE, UPSCALE, POST, PASSES };
static const char *const names[PASSES] = { "shadows", "scene", "upscale", "post" };
#define MOST_QUERIES 16
#define MOST_STEPS 256
static ID3D11Query *stamps[PASSES][MOST_QUERIES][2], *disjoint, *step_stamps[2][MOST_STEPS];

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
    return t.QuadPart * 1000.0 / freq.QuadPart;
}

static ID3DBlob *compile(const char *text, const char *entry, const char *profile)
{
    ID3DBlob *code = NULL, *errors = NULL;
    HRESULT hr = D3DCompile(text, strlen(text), NULL, NULL, NULL, entry, profile, 0, 0, &code, &errors);
    if (errors) fprintf(stderr, "%s", (char *)ID3D10Blob_GetBufferPointer(errors));
    check(hr, "D3DCompile");
    return code;
}

static void set(float x, float y, float w, float h, UINT steps)
{
    D3D11_MAPPED_SUBRESOURCE map;
    struct { float rect[4]; UINT steps, pad[3]; } data = { { x, y, w, h }, steps };
    check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &map), "Map");
    memcpy(map.pData, &data, sizeof(data));
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)constants, 0);
}

static void small_draws(int count)
{
    for (int i = 0; i < count; i++)
    {
        set(-1 + (i % 32) / 16.0f, -1 + (i / 32) / 16.0f, 1 / 32.0f, 1 / 32.0f, 1);
        ID3D11DeviceContext_Draw(context, 4, 0);
    }
}

/* A pixel shader no program has ever compiled: 40 lines of random math. */
static ID3D11PixelShader *new_shader(void)
{
    char text[8192];
    int at = sprintf(text, "float4 ps(float4 p : SV_Position) : SV_Target { float4 a = p, b = p.yzwx;\n");
    ID3D11PixelShader *shader;
    ID3DBlob *code;
    for (int i = 0; i < 40; i++)
        at += sprintf(text + at, rand() & 1 ? "a = sin(a * %d.%d + b) * b.%c;\n" : "b = sqrt(abs(b * %d.%d - a)) + a.%c;\n",
                      1 + rand() % 9, rand() % 30000, "xyzw"[rand() & 3]);
    sprintf(text + at, "return a + b; }");
    code = compile(text, "ps", "ps_5_0");
    check(ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &shader), "CreatePixelShader");
    ID3D10Blob_Release(code);
    return shader;
}

static ID3D11Texture2D *texture(int w, int h, DXGI_FORMAT format, UINT bind)
{
    ID3D11Texture2D *t;
    D3D11_TEXTURE2D_DESC desc = { w, h, 1, 1, format, { 1, 0 }, D3D11_USAGE_DEFAULT, bind };
    check(ID3D11Device_CreateTexture2D(device, &desc, NULL, &t), "CreateTexture2D");
    return t;
}

static void viewport(int w, int h)
{
    D3D11_VIEWPORT vp = { 0, 0, w, h, 0, 1 };
    ID3D11DeviceContext_RSSetViewports(context, 1, &vp);
}

static void small_steps(int count, ID3D11Query **queries_after)
{
    ID3D11UnorderedAccessView *none = NULL;
    set(0, 0, 0, 0, 50);
    for (int i = 0; i < count; i++)
    {
        ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, &output, NULL);
        ID3D11DeviceContext_Dispatch(context, 32, 32, 1);
        ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, &none, NULL);
        ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)queries_after[i]);
    }
}

/* The two kinds of small targets: see list= and fog= at the top. */
enum { PLACES = 256, FOG_W = 214, FOG_H = 120, FOG_D = 96 };
static ID3D11Buffer *counters;
static ID3D11UnorderedAccessView *counters_view;
static ID3D11Texture3D *volume;
static ID3D11RenderTargetView *volume_view;
static ID3D11VertexShader *vs_list, *vs_fog;
static ID3D11PixelShader *ps_list, *ps_fog;
static ID3D11BlendState *add;

static void make_small_targets(void)
{
    D3D11_BUFFER_DESC bd = { PLACES * PLACES * 4, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 };
    D3D11_TEXTURE3D_DESC td = { FOG_W, FOG_H, FOG_D, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    D3D11_BLEND_DESC blend = { 0 };
    ID3DBlob *code;
    check(ID3D11Device_CreateBuffer(device, &bd, NULL, &counters), "the list's counters");
    check(ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)counters, NULL, &counters_view), "the counters' view");
    check(ID3D11Device_CreateTexture3D(device, &td, NULL, &volume), "the fog");
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)volume, NULL, &volume_view), "the fog's view");
    blend.RenderTarget[0] = (D3D11_RENDER_TARGET_BLEND_DESC){ TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, 15 };
    check(ID3D11Device_CreateBlendState(device, &blend, &add), "CreateBlendState");
    code = compile(source, "vs_list", "vs_5_0");
    check(ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &vs_list), "CreateVertexShader");
    code = compile(source, "ps_list", "ps_5_0");
    check(ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &ps_list), "CreatePixelShader");
    code = compile(source, "vs_fog", "vs_5_0");
    check(ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &vs_fog), "CreateVertexShader");
    code = compile(source, "ps_fog", "ps_5_0");
    check(ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &ps_fog), "CreatePixelShader");
}

/* Where light i falls, in pixels: 96x54 of them, six beside and six above each other. */
static void light_at(int i, int *x, int *y) { *x = i % 6 * 23; *y = i / 6 % 6 * 13; }

static void draw_list(void)
{
    static const UINT zero[4];
    static ID3D11UnorderedAccessView *const none;
    ID3D11DeviceContext_ClearUnorderedAccessViewUint(context, counters_view, zero);
    viewport(PLACES, PLACES);
    set(0, 0, 0, 0, 90);
    ID3D11DeviceContext_VSSetShader(context, vs_list, NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, ps_list, NULL, 0);
    ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(context, 0, NULL, NULL, 0, 1, &counters_view, NULL);
    ID3D11DeviceContext_DrawInstanced(context, 4, list, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(context, 0, NULL, NULL, 0, 1, (ID3D11UnorderedAccessView **)&none, NULL);
}

static void draw_fog(void)
{
    static const float nothing[4];
    ID3D11DeviceContext_ClearRenderTargetView(context, volume_view, nothing);
    viewport(FOG_W, FOG_H);
    ID3D11DeviceContext_VSSetShader(context, vs_fog, NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, ps_fog, NULL, 0);
    ID3D11DeviceContext_OMSetBlendState(context, add, NULL, ~0u);
    ID3D11DeviceContext_OMSetRenderTargets(context, 1, &volume_view, NULL);
    for (int i = 0, x, y; i < fog; i++)
    {
        light_at(i, &x, &y);
        set(x * 2.0f / FOG_W - 1, 1 - (y + 54) * 2.0f / FOG_H, 96 * 2.0f / FOG_W, 54 * 2.0f / FOG_H, 40);
        ID3D11DeviceContext_DrawInstanced(context, 4, FOG_D, 0, 0);
    }
    ID3D11DeviceContext_OMSetBlendState(context, NULL, NULL, ~0u);
}

/* Every place and voxel of the last frame against what was drawn: how many are wrong. */
static int wrong_places(void)
{
    static UINT expected[PLACES * PLACES];
    D3D11_BUFFER_DESC bd = { PLACES * PLACES * 4, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
    D3D11_TEXTURE3D_DESC td = { FOG_W, FOG_H, FOG_D, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
    D3D11_MAPPED_SUBRESOURCE map;
    ID3D11Buffer *copy;
    ID3D11Texture3D *copy3;
    int wrong = 0, all = 0;
    if (list)
    {
        for (UINT i = 0; i < list; i++)
        {
            UINT h = (i + 1) * 2654435761u, x = 60 + (h >> 8) % 110, y = 90 + (h >> 20) % 110;
            for (UINT v = 0; v < 1 + ((h >> 2) & 3); v++)
                for (UINT u = 0; u < 1 + (h & 3); u++) expected[(y + v) * PLACES + x + u]++, all++;
        }
        check(ID3D11Device_CreateBuffer(device, &bd, NULL, &copy), "the counters' copy");
        ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy, (ID3D11Resource *)counters);
        check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map), "reading the counters");
        for (int i = 0; i < PLACES * PLACES; i++) wrong += ((UINT *)map.pData)[i] != expected[i];
        printf("list\t%d pixels of %d boxes, %d places wrong\n", all, list, wrong);
    }
    if (fog)
    {
        int bad = 0;
        check(ID3D11Device_CreateTexture3D(device, &td, NULL, &copy3), "the fog's copy");
        ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy3, (ID3D11Resource *)volume);
        check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)copy3, 0, D3D11_MAP_READ, 0, &map), "reading the fog");
        for (int z = 0; z < FOG_D; z++) for (int y = 0; y < FOG_H; y++) for (int x = 0; x < FOG_W; x++)
        {
            unsigned short h = *(unsigned short *)((char *)map.pData + z * map.DepthPitch + y * map.RowPitch + x * 8);
            int lights = 0, got = h ? (1024 + (h & 1023)) >> (25 - (h >> 10)) : 0; /* a whole number below 1024 as half a float */
            for (int i = 0, lx, ly; i < fog; i++) { light_at(i, &lx, &ly); lights += x >= lx && x < lx + 96 && y >= ly && y < ly + 54; }
            bad += got != lights;
        }
        printf("fog\t%d lights, %d places wrong\n", fog, bad);
        wrong += bad;
    }
    return wrong;
}

static void stamp(int pass, int end)
{
    for (int i = 0; i < queries; i++)
        ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)stamps[pass][i][end]);
}

int main(int argc, char **argv)
{
    double seconds = argc > 1 ? atof(argv[1]) : 3, start, begin = 0, drawing = 0, presenting = 0;
    const struct { const char *name; int *value; } options[] = {
        { "scene", &scene_steps }, { "upscale", &upscale_steps }, { "draws", &draws }, { "queries", &queries }, { "width", &width }, { "half", &half },
        { "height", &height }, { "show", &show }, { "vsync", &vsync }, { "new", &fresh },
        { "before", &before }, { "after", &after }, { "list", &list }, { "fog", &fog } };
    WNDCLASSA wc = { .lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "frames" };
    DXGI_SWAP_CHAIN_DESC sd = { 0 };
    D3D11_BUFFER_DESC bd = { 64, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE };
    D3D11_RASTERIZER_DESC rd = { D3D11_FILL_SOLID, D3D11_CULL_NONE };
    D3D11_QUERY_DESC qd = { D3D11_QUERY_TIMESTAMP };
    ID3D11RenderTargetView *colour, *target;
    ID3D11DepthStencilView *shadow, *depth;
    ID3D11ShaderResourceView *scene_read, *output_read;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps, *ps_post, **new_ones;
    ID3D11ComputeShader *cs;
    ID3D11RasterizerState *raster;
    ID3D11Texture2D *t;
    ID3DBlob *code;
    D3D_FEATURE_LEVEL level;
    HWND hwnd;
    int frames = 0, warm = 0, new_frames = 0;

    for (int i = 2; i < argc; i++)
        for (int k = 0; k < ARRAYSIZE(options); k++)
        {
            size_t length = strlen(options[k].name);
            if (!strncmp(argv[i], options[k].name, length) && argv[i][length] == '=') *options[k].value = atoi(argv[i] + length + 1);
        }
    if (queries > MOST_QUERIES) queries = MOST_QUERIES;
    if (before > MOST_STEPS) before = MOST_STEPS;
    if (after > MOST_STEPS) after = MOST_STEPS;

    RegisterClassA(&wc);
    hwnd = CreateWindowA("frames", "Frames", WS_POPUP | (show ? WS_VISIBLE : 0), 0, 0, 640, 360, NULL, NULL, wc.hInstance, NULL);
    sd.BufferDesc.Width = width;
    sd.BufferDesc.Height = height;
    sd.BufferDesc.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.OutputWindow = hwnd;
    sd.Windowed = TRUE;
    check(D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION,
                                        &sd, &swapchain, &device, &level, &context), "D3D11CreateDeviceAndSwapChain");

    check(IDXGISwapChain_GetBuffer(swapchain, 0, &IID_ID3D11Texture2D, (void **)&t), "GetBuffer");
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)t, NULL, &target), "the back buffer's view");
    t = texture(2048, 2048, DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL);
    check(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)t, NULL, &shadow), "the shadow's view");
    t = texture(2560, 1440, DXGI_FORMAT_R11G11B10_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)t, NULL, &colour), "the scene's view");
    check(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)t, NULL, &scene_read), "the scene's other view");
    t = texture(2560, 1440, DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL);
    check(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)t, NULL, &depth), "the depth's view");
    t = texture(width, height, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE);
    check(ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)t, NULL, &output), "the upscale's view");
    check(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)t, NULL, &output_read), "the upscale's other view");

    code = compile(source, "vs", "vs_5_0");
    check(ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &vs), "CreateVertexShader");
    code = compile(source, "ps", "ps_5_0");
    check(ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &ps), "CreatePixelShader");
    code = compile(source, "ps_post", "ps_5_0");
    check(ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &ps_post), "CreatePixelShader");
    code = compile(source, "cs", "cs_5_0");
    check(ID3D11Device_CreateComputeShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &cs), "CreateComputeShader");
    check(ID3D11Device_CreateRasterizerState(device, &rd, &raster), "CreateRasterizerState");
    check(ID3D11Device_CreateBuffer(device, &bd, NULL, &constants), "CreateBuffer");
    srand(GetTickCount());
    new_ones = calloc(fresh * (int)(seconds + 1), sizeof(*new_ones));
    for (int i = 0; i < fresh * (int)(seconds + 1); i++) new_ones[i] = new_shader();
    for (int p = 0; p < PASSES; p++)
        for (int i = 0; i < queries; i++)
            for (int e = 0; e < 2; e++) check(ID3D11Device_CreateQuery(device, &qd, &stamps[p][i][e]), "CreateQuery");
    for (int i = 0; i < before; i++) check(ID3D11Device_CreateQuery(device, &qd, &step_stamps[0][i]), "CreateQuery");
    for (int i = 0; i < after; i++) check(ID3D11Device_CreateQuery(device, &qd, &step_stamps[1][i]), "CreateQuery");
    qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
    check(ID3D11Device_CreateQuery(device, &qd, &disjoint), "CreateQuery");

    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0);
    ID3D11DeviceContext_CSSetShader(context, cs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 1, &constants);
    ID3D11DeviceContext_PSSetConstantBuffers(context, 0, 1, &constants);
    ID3D11DeviceContext_CSSetConstantBuffers(context, 0, 1, &constants);
    ID3D11DeviceContext_RSSetState(context, raster);

    if (list || fog) make_small_targets();

    start = now();
    for (;;)
    {
        static ID3D11UnorderedAccessView *const none;
        static ID3D11ShaderResourceView *const none_read;
        double a, b, c;
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        a = now();
        /* the first half second fills caches and is not counted */
        if (!warm && a - start > 500) { warm = 1; begin = a; frames = 0; drawing = presenting = 0; }
        if (warm && a - begin > seconds * 1000) break;
        if (queries) ID3D11DeviceContext_Begin(context, (ID3D11Asynchronous *)disjoint);

        stamp(SHADOWS, 0);
        viewport(2048, 2048);
        ID3D11DeviceContext_PSSetShader(context, NULL, NULL, 0);
        ID3D11DeviceContext_OMSetRenderTargets(context, 0, NULL, shadow);
        ID3D11DeviceContext_ClearDepthStencilView(context, shadow, D3D11_CLEAR_DEPTH, 1, 0);
        small_draws(500);
        stamp(SHADOWS, 1);

        small_steps(before, step_stamps[0]);
        if (list) draw_list();
        if (fog) draw_fog();
        if (list || fog) ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0);

        stamp(SCENE, 0);
        viewport(half && a - begin > half * 1000 ? 1280 : 2560, half && a - begin > half * 1000 ? 720 : 1440);
        ID3D11DeviceContext_PSSetShader(context, ps, NULL, 0);
        ID3D11DeviceContext_OMSetRenderTargets(context, 1, &colour, depth);
        ID3D11DeviceContext_ClearDepthStencilView(context, depth, D3D11_CLEAR_DEPTH, 1, 0);
        set(-1, -1, 2, 2, scene_steps);
        ID3D11DeviceContext_Draw(context, 4, 0);
        small_draws(draws);
        if (fresh && warm && a - begin > (new_frames + 0.5) * 1000)
        {
            for (int i = 0; i < fresh; i++)
            {
                ID3D11DeviceContext_PSSetShader(context, new_ones[new_frames * fresh + i], NULL, 0);
                small_draws(1);
            }
            new_frames++;
        }
        stamp(SCENE, 1);

        stamp(UPSCALE, 0);
        ID3D11DeviceContext_OMSetRenderTargets(context, 0, NULL, NULL);
        set(0, 0, 0, 0, upscale_steps);
        ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, &output, NULL);
        ID3D11DeviceContext_CSSetShaderResources(context, 0, 1, &scene_read);
        ID3D11DeviceContext_Dispatch(context, (width + 7) / 8, (height + 7) / 8, 1);
        ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, (ID3D11UnorderedAccessView **)&none, NULL);
        ID3D11DeviceContext_CSSetShaderResources(context, 0, 1, (ID3D11ShaderResourceView **)&none_read);
        stamp(UPSCALE, 1);

        stamp(POST, 0);
        viewport(width, height);
        ID3D11DeviceContext_OMSetRenderTargets(context, 1, &target, NULL);
        ID3D11DeviceContext_PSSetShader(context, ps_post, NULL, 0);
        ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, &output_read);
        set(-1, -1, 2, 2, 0);
        ID3D11DeviceContext_Draw(context, 4, 0);
        ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, (ID3D11ShaderResourceView **)&none_read);
        stamp(POST, 1);

        small_steps(after, step_stamps[1]);
        if (queries) ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)disjoint);

        b = now();
        check(IDXGISwapChain_Present(swapchain, vsync, 0), "Present");
        c = now();
        drawing += b - a;
        presenting += c - b;
        frames++;
    }
    printf("%d frames\t%.1f fps\t%.3f ms drawing\t%.3f ms in Present\n", frames, frames * 1000.0 / (now() - begin),
           drawing / frames, presenting / frames);
    if (queries)
    {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock;
        while (ID3D11DeviceContext_GetData(context, (ID3D11Asynchronous *)disjoint, &clock, sizeof(clock), 0) == S_FALSE) Sleep(1);
        for (int p = 0; p < PASSES; p++)
        {
            UINT64 times[2] = { 0, 0 };
            for (int e = 0; e < 2; e++)
                while (ID3D11DeviceContext_GetData(context, (ID3D11Asynchronous *)stamps[p][0][e], &times[e], 8, 0) == S_FALSE) Sleep(1);
            printf("query %s\t%.3f ms\n", names[p], (times[1] - times[0]) * 1000.0 / clock.Frequency);
        }
    }
    return wrong_places() != 0;
}
