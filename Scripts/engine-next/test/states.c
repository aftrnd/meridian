/* What does each kind of change between two draw calls cost?
 *
 * A game's frame is thousands of small draws, and between two of them it changes
 * something: the object's constants, its textures, its vertex buffers, the
 * shaders. Each change costs time twice: on the game's thread, inside Direct3D,
 * and on the thread that turns Direct3D into Metal. This program draws one small
 * triangle again and again into a hidden window's frame, in scenes that each
 * change one more kind of thing at every draw, and in one that mixes them as a
 * large game does.
 *
 *   states.exe [seconds per scene] [draws per frame] [one scene's name]
 *
 * One line per scene, tab separated:
 *   its name, draws per frame, frames, ns a draw on this thread (the middle
 *   frame), ns a draw of the whole process's CPU, frames per second
 *
 * Every scene draws one time more per frame than the one before it, so a frame
 * in DXMT's frame log says by itself which scene it belongs to. */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { OBJECTS = 512, TEXTURES = 256, SHADERS = 64, STATES = 4 };

/* A shader of a game reads several constant buffers, three vertex streams and a
 * handful of textures. NUMBER makes each pair of shaders its own. */
static const char shader[] =
    "cbuffer view : register(b0) { float4x4 world_to_clip; float4 view[12]; };\n"
    "cbuffer object : register(b1) { float4x4 object_to_world; float4 object[12]; };\n"
    "cbuffer material : register(b2) { float4 material[16]; };\n"
    "cbuffer frame : register(b3) { float4 fog[16]; };\n"
    "struct V { float4 p : SV_Position; float4 n : NORMAL; float4 t : TEXCOORD; };\n"
    "V vs(float3 p : POSITION, float4 n : NORMAL, float2 t : TEXCOORD) {\n"
    "  V o; float4 w = float4(p, 1) + object_to_world[3] * 0 + object[0] * 0 + view[NUMBER % 12] * 0;\n"
    "  o.p = float4(w.xy * 0.01, 0.5, 1); o.n = mul(object_to_world, n) + world_to_clip[0] + NUMBER; o.t = t.xyxy; return o; }\n"
    "Texture2D textures[8] : register(t0);\n"
    "SamplerState samplers[2] : register(s0);\n"
    "float4 ps(V v) : SV_Target {\n"
    "  float4 c = material[NUMBER % 16] + fog[0] + v.n * 0.01;\n"
    "  c += textures[0].Sample(samplers[0], v.t.xy); c += textures[1].Sample(samplers[0], v.t.xy);\n"
    "  c += textures[2].Sample(samplers[1], v.t.xy); c += textures[3].Sample(samplers[1], v.t.xy);\n"
    "  c += textures[4].Sample(samplers[0], v.t.xy); c += textures[5].Sample(samplers[0], v.t.xy);\n"
    "  c += textures[6].Sample(samplers[1], v.t.xy); c += textures[7].Sample(samplers[1], v.t.xy);\n"
    "  return c; }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static IDXGISwapChain *swapchain;
static ID3D11Buffer *changing[4], *filled[OBJECTS], *vertices[OBJECTS][3], *indices[OBJECTS];
static ID3D11ShaderResourceView *textures[TEXTURES + 8];
static ID3D11VertexShader *vertex_shaders[SHADERS];
static ID3D11PixelShader *pixel_shaders[SHADERS];
static ID3D11InputLayout *layout;
static ID3D11BlendState *blends[STATES];
static ID3D11DepthStencilState *depths[STATES];
static ID3D11RasterizerState *rasters[STATES];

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
    return t.QuadPart * 1e9 / freq.QuadPart;
}

/* CPU time of every thread of the process, in ns */
static double process_time(void)
{
    FILETIME made, gone, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &made, &gone, &kernel, &user);
    return ((((ULONGLONG)kernel.dwHighDateTime + user.dwHighDateTime) << 32) + kernel.dwLowDateTime + user.dwLowDateTime) * 100.0;
}

static ID3DBlob *compile(const char *entry, const char *profile, int number)
{
    char text[8];
    D3D_SHADER_MACRO macros[] = { { "NUMBER", text }, { NULL } };
    ID3DBlob *code = NULL, *errors = NULL;
    HRESULT hr;
    sprintf(text, "%d", number);
    hr = D3DCompile(shader, sizeof(shader) - 1, NULL, macros, NULL, entry, profile, 0, 0, &code, &errors);
    if (errors) fprintf(stderr, "%s", (char *)ID3D10Blob_GetBufferPointer(errors));
    check(hr, "D3DCompile");
    return code;
}

static ID3D11Buffer *buffer(UINT size, UINT bind, D3D11_USAGE usage, const void *data)
{
    ID3D11Buffer *b;
    D3D11_BUFFER_DESC desc = { size, usage, bind, usage == D3D11_USAGE_DYNAMIC ? D3D11_CPU_ACCESS_WRITE : 0 };
    D3D11_SUBRESOURCE_DATA init = { data };
    check(ID3D11Device_CreateBuffer(device, &desc, data ? &init : NULL, &b), "CreateBuffer");
    return b;
}

/* What a game does for new constants: ask for fresh memory, fill it. */
static void fill(ID3D11Buffer *b, int value)
{
    D3D11_MAPPED_SUBRESOURCE map;
    check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &map), "Map");
    for (int i = 0; i < 64; i++) ((float *)map.pData)[i] = value * 0.001f;
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)b, 0);
}

static void nothing(int i) { }
static void constants(int i) { fill(changing[1], i); }
static void constants_4(int i) { for (int k = 0; k < 4; k++) fill(changing[k], i); }
static void constant_buffers(int i)
{
    ID3D11DeviceContext_VSSetConstantBuffers(context, 1, 1, &filled[i % OBJECTS]);
    ID3D11DeviceContext_PSSetConstantBuffers(context, 2, 1, &filled[(i + 7) % OBJECTS]);
}
static void pictures(int i) { ID3D11DeviceContext_PSSetShaderResources(context, 0, 8, &textures[i * 5 % TEXTURES]); }
static void meshes(int i)
{
    static const UINT strides[3] = { 12, 16, 8 }, offsets[3];
    ID3D11DeviceContext_IASetVertexBuffers(context, 0, 3, vertices[i % OBJECTS], strides, offsets);
    ID3D11DeviceContext_IASetIndexBuffer(context, indices[i % OBJECTS], DXGI_FORMAT_R16_UINT, 0);
}
static void shaders(int i)
{
    ID3D11DeviceContext_VSSetShader(context, vertex_shaders[i % SHADERS], NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, pixel_shaders[i % SHADERS], NULL, 0);
}
static void states(int i)
{
    static const float factor[4];
    ID3D11DeviceContext_OMSetBlendState(context, blends[i % STATES], factor, ~0u);
    ID3D11DeviceContext_OMSetDepthStencilState(context, depths[i % STATES], 0);
    ID3D11DeviceContext_RSSetState(context, rasters[i % STATES]);
}
/* Objects sorted by material: each has its own constants and mesh, every second
 * its own textures, every fourth other shaders, every sixteenth other states. */
static void a_game(int i)
{
    if (i % 4 == 0) shaders(i / 4);
    if (i % 16 == 0) states(i / 16);
    if (i % 2 == 0) { pictures(i / 2); constant_buffers(i / 2); }
    meshes(i);
    constants(i);
}

static const struct { const char *name; void (*change)(int); } scenes[] = {
    { "nothing", nothing }, { "constants", constants }, { "4 constants", constants_4 }, { "2 constant buffers", constant_buffers },
    { "8 textures", pictures }, { "3 vertex buffers", meshes }, { "shaders", shaders }, { "states", states }, { "a game", a_game },
};

static int by_size(const void *a, const void *b) { return (*(double *)a > *(double *)b) - (*(double *)a < *(double *)b); }

int main(int argc, char **argv)
{
    double seconds = argc > 1 ? atof(argv[1]) : 2;
    int draws = argc > 2 ? atoi(argv[2]) : 5000;
    const char *only = argc > 3 ? argv[3] : NULL;
    WNDCLASSA wc = { .lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "states" };
    DXGI_SWAP_CHAIN_DESC sd = { 0 };
    static const D3D11_INPUT_ELEMENT_DESC elements[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0 }, { "NORMAL", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 2 } };
    static const float positions[9] = { 0, 0, 0, 0, 1, 0, 1, 0, 0 }, rest[64] = { 1 };
    static const WORD triangle[3] = { 0, 1, 2 };
    static double frame_ns[200000];
    D3D11_TEXTURE2D_DESC td = { 8, 8, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
    D3D11_SAMPLER_DESC samp = { D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP,
                                0, 1, D3D11_COMPARISON_NEVER, { 0 }, 0, D3D11_FLOAT32_MAX };
    static char pixels[8 * 8 * 4];
    ID3D11RenderTargetView *target;
    ID3D11DepthStencilView *depth;
    ID3D11SamplerState *samplers[2];
    ID3D11Texture2D *t;
    ID3DBlob *code;
    D3D11_VIEWPORT vp = { 0, 0, 640, 360, 0, 1 };
    HWND hwnd;

    RegisterClassA(&wc);
    hwnd = CreateWindowA("states", "States", WS_POPUP, 0, 0, 640, 360, NULL, NULL, wc.hInstance, NULL);
    sd.BufferDesc.Width = 640;
    sd.BufferDesc.Height = 360;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.OutputWindow = hwnd;
    sd.Windowed = TRUE;
    check(D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION,
                                        &sd, &swapchain, &device, NULL, &context), "D3D11CreateDeviceAndSwapChain");
    check(IDXGISwapChain_GetBuffer(swapchain, 0, &IID_ID3D11Texture2D, (void **)&t), "GetBuffer");
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)t, NULL, &target), "CreateRenderTargetView");
    {
        D3D11_TEXTURE2D_DESC desc = { 640, 360, 1, 1, DXGI_FORMAT_D32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL };
        check(ID3D11Device_CreateTexture2D(device, &desc, NULL, &t), "CreateTexture2D");
        check(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)t, NULL, &depth), "CreateDepthStencilView");
    }
    for (int i = 0; i < 4; i++) changing[i] = buffer(256, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DYNAMIC, NULL);
    for (int i = 0; i < OBJECTS; i++)
    {
        filled[i] = buffer(256, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DEFAULT, rest);
        vertices[i][0] = buffer(36, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE, positions);
        vertices[i][1] = buffer(48, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE, rest);
        vertices[i][2] = buffer(24, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE, rest);
        indices[i] = buffer(6, D3D11_BIND_INDEX_BUFFER, D3D11_USAGE_IMMUTABLE, triangle);
    }
    for (int i = 0; i < TEXTURES + 8; i++)
    {
        D3D11_SUBRESOURCE_DATA init = { pixels, 8 * 4 };
        check(ID3D11Device_CreateTexture2D(device, &td, &init, &t), "CreateTexture2D");
        check(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)t, NULL, &textures[i]), "CreateShaderResourceView");
        ID3D11Texture2D_Release(t);
    }
    for (int i = 0; i < SHADERS; i++)
    {
        code = compile("vs", "vs_5_0", i);
        check(ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &vertex_shaders[i]), "CreateVertexShader");
        if (!layout) check(ID3D11Device_CreateInputLayout(device, elements, 3, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), &layout), "CreateInputLayout");
        ID3D10Blob_Release(code);
        code = compile("ps", "ps_5_0", i);
        check(ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &pixel_shaders[i]), "CreatePixelShader");
        ID3D10Blob_Release(code);
    }
    for (int i = 0; i < STATES; i++)
    {
        D3D11_BLEND_DESC bd = { 0 };
        D3D11_DEPTH_STENCIL_DESC dd = { i & 1, D3D11_DEPTH_WRITE_MASK_ZERO, i & 2 ? D3D11_COMPARISON_ALWAYS : D3D11_COMPARISON_LESS_EQUAL };
        D3D11_RASTERIZER_DESC rd = { D3D11_FILL_SOLID, D3D11_CULL_NONE, i & 1, 0, 0, 0, TRUE, i & 2 };
        bd.RenderTarget[0].RenderTargetWriteMask = 15;
        bd.RenderTarget[0].BlendEnable = i & 1;
        bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = i & 2 ? D3D11_BLEND_ONE : D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        check(ID3D11Device_CreateBlendState(device, &bd, &blends[i]), "CreateBlendState");
        check(ID3D11Device_CreateDepthStencilState(device, &dd, &depths[i]), "CreateDepthStencilState");
        check(ID3D11Device_CreateRasterizerState(device, &rd, &rasters[i]), "CreateRasterizerState");
    }
    for (int i = 0; i < 2; i++)
    {
        samp.MaxAnisotropy = 1 + i;
        check(ID3D11Device_CreateSamplerState(device, &samp, &samplers[i]), "CreateSamplerState");
    }

    for (int s = 0; s < ARRAYSIZE(scenes); s++)
    {
        double start, begin = 0, cpu = 0, end;
        int frames = 0, warm = 0, count = draws + s;
        if (only && strcmp(only, scenes[s].name)) continue;
        start = now();
        for (;;)
        {
            static const float black[4];
            double a;
            MSG msg;
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
            /* the first second makes the pipelines and is not counted */
            if (!warm && now() - start > 1e9) { warm = 1; begin = now(); cpu = process_time(); frames = 0; }
            if (warm && now() - begin > seconds * 1e9) break;

            ID3D11DeviceContext_ClearRenderTargetView(context, target, black);
            ID3D11DeviceContext_ClearDepthStencilView(context, depth, D3D11_CLEAR_DEPTH, 1, 0);
            ID3D11DeviceContext_OMSetRenderTargets(context, 1, &target, depth);
            ID3D11DeviceContext_RSSetViewports(context, 1, &vp);
            ID3D11DeviceContext_IASetInputLayout(context, layout);
            ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ID3D11DeviceContext_PSSetSamplers(context, 0, 2, samplers);
            shaders(0);
            states(0);
            pictures(0);
            meshes(0);
            for (int k = 0; k < 4; k++) fill(changing[k], 0);
            ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 2, &changing[0]);
            ID3D11DeviceContext_PSSetConstantBuffers(context, 2, 2, &changing[2]);

            a = now();
            for (int i = 0; i < count; i++)
            {
                scenes[s].change(i);
                ID3D11DeviceContext_DrawIndexed(context, 3, 0, 0);
            }
            frame_ns[frames++ % ARRAYSIZE(frame_ns)] = (now() - a) / count;
            check(IDXGISwapChain_Present(swapchain, 0, 0), "Present");
        }
        end = now();
        cpu = process_time() - cpu;
        if (frames > ARRAYSIZE(frame_ns)) frames = ARRAYSIZE(frame_ns);
        qsort(frame_ns, frames, sizeof(*frame_ns), by_size);
        printf("%s\t%d\t%d\t%.0f\t%.0f\t%.1f\n", scenes[s].name, count, frames, frame_ns[frames / 2], cpu / frames / count, frames * 1e9 / (end - begin));
        fflush(stdout);
    }
    return 0;
}
