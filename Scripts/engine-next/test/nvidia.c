/* What a game gets when it finds an NVIDIA card and its driver's own calls
 * (nvapi). DXMT has a stand-in for that driver, seen by a program that has
 * DXMT_ENABLE_NVEXT=1. Nothing is shown.
 *
 *   nvidia.exe
 *
 * - The card's maker is NVIDIA, and the driver can be started.
 * - Compute jobs that write different parts of one buffer run side by side
 *   between Begin- and EndUAVOverlap, with the same result. Unreal does this for
 *   all its compute work, with the drivers of NVIDIA, AMD and Intel alone:
 *   without it each job waits until the one before is done. 45 jobs of 64
 *   threads are what the particles in a room of a game were.
 * - Jobs that need each other's results still wait for each other when the
 *   overlap is ended between them, even when it begins again at once, as in
 *   DXVK. Beginning it again without ending it is no wait.
 * - Depth bounds: a pixel is drawn only where the depth that is stored there is
 *   in a range. Unreal takes the calls for granted on NVIDIA's cards, for
 *   shadows, lights and fog. The range holds in the next pass, set through the
 *   device too; a pass begins without one after ClearState or after it was
 *   switched off, also where DXMT joins that pass to the one before.
 *
 * Each line ends with right or wrong; the exit code is 1 if one is wrong. */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JOBS 45
#define FRAMES 100
#define SIDE 256

static ID3D11Device *device;
static ID3D11DeviceContext *ctx;
static int failed;

typedef void *(__cdecl *nvapi_query)(unsigned int);
typedef int(__cdecl *nvapi_initialize)(void);
typedef int(__cdecl *nvapi_overlap)(IUnknown *);
typedef int(__cdecl *nvapi_bounds)(IUnknown *, unsigned int, float, float);

static void check(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) return;
    printf("%s failed: 0x%08lx\n", what, (unsigned long)hr);
    exit(2);
}

static void say(int right, const char *what)
{
    printf("%s\t%s\n", right ? "right" : "WRONG", what);
    failed |= !right;
}

static double now(void)
{
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return t.QuadPart * 1e6 / f.QuadPart;
}

static ID3DBlob *compile(const char *text, const char *entry, const char *profile)
{
    ID3DBlob *code = NULL, *errors = NULL;
    if (FAILED(D3DCompile(text, strlen(text), NULL, NULL, NULL, entry, profile, 0, 0, &code, &errors)))
    {
        printf("%s\n", errors ? (char *)ID3D10Blob_GetBufferPointer(errors) : "no shader");
        exit(2);
    }
    return code;
}

/* What is in <from>, copied where the program can read it. */
static void *read_back(ID3D11Resource *from, ID3D11Resource *to, D3D11_MAPPED_SUBRESOURCE *map)
{
    ID3D11DeviceContext_CopyResource(ctx, to, from);
    check(ID3D11DeviceContext_Map(ctx, to, 0, D3D11_MAP_READ, 0, map), "Map");
    return map->pData;
}

static const char *compute_text =
    "cbuffer c : register(b0) { uint base, steps, last, pad; };\n"
    "RWBuffer<float4> o : register(u0);\n"
    "[numthreads(64, 1, 1)] void own(uint3 t : SV_DispatchThreadID)\n"
    "{\n"
    "    float3 a = float3(t.x, base, 1);\n"
    "    for (uint i = 0; i < steps; i++) a = a * float3(1.0001, .9997, 1.0003) + sin(a.yzx);\n"
    "    o[base * 64 + t.x] = float4(a, base + 1);\n"
    "}\n";

/* Each job adds 1 to what the one before left. */
static const char *chain_text =
    "RWBuffer<float> o : register(u0);\n"
    "[numthreads(64, 1, 1)] void chain(uint3 t : SV_DispatchThreadID) { o[t.x] = o[t.x] + 1; }\n";

/* 500 jobs that each need the one before. <how>: 0 without the overlap, 1 all
 * in one overlap, 2 with the overlap ended and begun again between each two, 3
 * begun again between each two without being ended. Says how many of the 64
 * sums are 500. */
static int chain(int how, nvapi_overlap begin, nvapi_overlap end)
{
    static ID3D11ComputeShader *shader;
    static ID3D11Buffer *buffer, *back;
    static ID3D11UnorderedAccessView *view;
    ID3D11UnorderedAccessView *none = NULL;
    D3D11_MAPPED_SUBRESOURCE map;
    UINT zero[4] = {0};
    if (!shader)
    {
        ID3DBlob *code = compile(chain_text, "chain", "cs_5_0");
        D3D11_BUFFER_DESC bd = { 64 * 4, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS };
        D3D11_BUFFER_DESC rd = { 64 * 4, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
        D3D11_UNORDERED_ACCESS_VIEW_DESC ud = { DXGI_FORMAT_R32_FLOAT, D3D11_UAV_DIMENSION_BUFFER };
        ud.Buffer.NumElements = 64;
        check(ID3D11Device_CreateComputeShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &shader), "compute shader");
        check(ID3D11Device_CreateBuffer(device, &bd, NULL, &buffer), "buffer");
        check(ID3D11Device_CreateBuffer(device, &rd, NULL, &back), "staging buffer");
        check(ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)buffer, &ud, &view), "view");
    }
    ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, view, zero);
    ID3D11DeviceContext_CSSetShader(ctx, shader, NULL, 0);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &view, NULL);
    if (how) begin((IUnknown *)ctx);
    for (int j = 0; j < 500; j++)
    {
        ID3D11DeviceContext_Dispatch(ctx, 1, 1, 1);
        if (how >= 2 && j < 499)
        {
            if (how == 2) end((IUnknown *)ctx);
            begin((IUnknown *)ctx);
        }
    }
    if (how) end((IUnknown *)ctx);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &none, NULL);
    float *sums = read_back((ID3D11Resource *)buffer, (ID3D11Resource *)back, &map);
    int right = 0;
    for (int i = 0; i < 64; i++) right += sums[i] == 500.0f;
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
    return right;
}

static void overlap(nvapi_overlap begin, nvapi_overlap end)
{
    static float result[2][JOBS * 64 * 4];
    ID3D11ComputeShader *own;
    ID3D11Buffer *buffer, *back, *constants[JOBS];
    ID3D11UnorderedAccessView *view, *none = NULL;
    ID3D11Query *done;
    D3D11_MAPPED_SUBRESOURCE map;
    double us[2] = {0};
    char line[200];
    ID3DBlob *code = compile(compute_text, "own", "cs_5_0");
    check(ID3D11Device_CreateComputeShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &own), "compute shader");

    D3D11_BUFFER_DESC bd = { sizeof(result[0]), D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS };
    D3D11_BUFFER_DESC rd = { sizeof(result[0]), D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud = { DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_UAV_DIMENSION_BUFFER };
    ud.Buffer.NumElements = JOBS * 64;
    check(ID3D11Device_CreateBuffer(device, &bd, NULL, &buffer), "buffer");
    check(ID3D11Device_CreateBuffer(device, &rd, NULL, &back), "staging buffer");
    check(ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)buffer, &ud, &view), "view");
    for (UINT j = 0; j < JOBS; j++)
    {
        UINT values[4] = { j, 400 };
        D3D11_BUFFER_DESC cd = { sizeof(values), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
        D3D11_SUBRESOURCE_DATA data = { values };
        check(ID3D11Device_CreateBuffer(device, &cd, &data, &constants[j]), "constants");
    }
    D3D11_QUERY_DESC qd = { D3D11_QUERY_EVENT };
    check(ID3D11Device_CreateQuery(device, &qd, &done), "query");

    /* The first of six rounds only wakes the GPU. */
    for (int round = 0; round < 6; round++)
        for (int way = 0; way < 2; way++)
        {
            UINT zero[4] = {0};
            BOOL yes = FALSE;
            ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, view, zero);
            ID3D11DeviceContext_CSSetShader(ctx, own, NULL, 0);
            ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &view, NULL);
            ID3D11DeviceContext_Flush(ctx);
            double start = now();
            for (int frame = 0; frame < FRAMES; frame++)
            {
                if (way) begin((IUnknown *)ctx);
                for (int j = 0; j < JOBS; j++)
                {
                    ID3D11DeviceContext_CSSetConstantBuffers(ctx, 0, 1, &constants[j]);
                    ID3D11DeviceContext_Dispatch(ctx, 1, 1, 1);
                }
                if (way) end((IUnknown *)ctx);
            }
            ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)done);
            while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)done, &yes, sizeof(yes), 0) != S_OK) SwitchToThread();
            if (round) us[way] += (now() - start) / FRAMES / 5;
            ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &none, NULL);
            memcpy(result[way], read_back((ID3D11Resource *)buffer, (ID3D11Resource *)back, &map), sizeof(result[way]));
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
        }
    int same = !memcmp(result[0], result[1], sizeof(result[0]));
    for (int i = 0; i < JOBS * 64; i++) same &= result[0][i * 4 + 3] == i / 64 + 1;
    sprintf(line, "%d jobs: one after another %.0f us, side by side %.0f us, the same result", JOBS, us[0], us[1]);
    say(same && us[1] * 4 < us[0], line);

    int sums[4];
    for (int how = 0; how < 4; how++) sums[how] = chain(how, begin, end);
    sprintf(line, "500 jobs that need each other, without the overlap: %d of 64 sums are 500", sums[0]);
    say(sums[0] == 64, line);
    /* Side by side they add up wrongly, or this test could not see a missing wait. */
    sprintf(line, "the same, all in one overlap: %d of 64 sums are 500 (fewer: they ran side by side)", sums[1]);
    say(sums[1] < 64, line);
    sprintf(line, "the same, the overlap ended and begun again between each two: %d of 64 sums are 500", sums[2]);
    say(sums[2] == 64, line);
    sprintf(line, "the same, begun again between each two without being ended: %d of 64 sums are 500 (fewer: no wait)", sums[3]);
    say(sums[3] < 64, line);
}

static const char *draw_text =
    "cbuffer c : register(b0) { float depth, r, g, b; };\n"
    /* The depth of the first picture rises from left to right, 0 to 1. */
    "struct v { float4 p : SV_Position; };\n"
    "v ramp(uint i : SV_VertexID) { v o; float2 q = float2(i & 1, i >> 1); o.p = float4(q * float2(2, -2) + float2(-1, 1), q.x, 1); return o; }\n"
    "v flat(uint i : SV_VertexID) { v o; float2 q = float2(i & 1, i >> 1); o.p = float4(q * float2(2, -2) + float2(-1, 1), depth, 1); return o; }\n"
    "float4 colour(v i) : SV_Target { return float4(r, g, b, 1); }\n";

static ID3D11Texture2D *texture(DXGI_FORMAT format, UINT bind, D3D11_USAGE usage, UINT access)
{
    ID3D11Texture2D *t;
    D3D11_TEXTURE2D_DESC td = { SIDE, SIDE, 1, 1, format, { 1, 0 }, usage, bind, access };
    check(ID3D11Device_CreateTexture2D(device, &td, NULL, &t), "texture");
    return t;
}

/* Constants of a draw: the depth of a flat one, then the colour. Each colour
 * has a buffer of its own, so that nothing is copied between two draws: a copy
 * could keep DXMT from joining two passes into one. */
static ID3D11Buffer *paint(float depth, float r, float g, float b)
{
    float values[4] = { depth, r, g, b };
    D3D11_BUFFER_DESC cd = { sizeof(values), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
    D3D11_SUBRESOURCE_DATA data = { values };
    ID3D11Buffer *buffer;
    check(ID3D11Device_CreateBuffer(device, &cd, &data, &buffer), "constants");
    return buffer;
}

static struct
{
    ID3D11Texture2D *target, *other, *depth, *back;
    ID3D11RenderTargetView *rtv, *other_rtv;
    ID3D11DepthStencilView *dsv;
    ID3D11VertexShader *ramp, *flat;
    ID3D11PixelShader *colour;
    ID3D11DepthStencilState *write, *none;
    ID3D11Buffer *red, *green, *blue;
} d;
static char picture[SIDE][SIDE];

static void make_drawing(void)
{
    D3D11_DEPTH_STENCIL_DESC dd = { TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_ALWAYS };
    ID3DBlob *code;
    d.target = texture(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, 0);
    d.other = texture(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, 0);
    d.depth = texture(DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL, D3D11_USAGE_DEFAULT, 0);
    d.back = texture(DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)d.target, NULL, &d.rtv), "target view");
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)d.other, NULL, &d.other_rtv), "target view");
    check(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)d.depth, NULL, &d.dsv), "depth view");
    code = compile(draw_text, "ramp", "vs_5_0");
    check(ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &d.ramp), "vertex shader");
    code = compile(draw_text, "flat", "vs_5_0");
    check(ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &d.flat), "vertex shader");
    code = compile(draw_text, "colour", "ps_5_0");
    check(ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &d.colour), "pixel shader");
    check(ID3D11Device_CreateDepthStencilState(device, &dd, &d.write), "depth state");
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;   /* depth is bound, but neither tested nor written */
    check(ID3D11Device_CreateDepthStencilState(device, &dd, &d.none), "depth state");
    d.red = paint(0, 1, 0, 0);
    d.green = paint(0.5f, 0, 1, 0);
    d.blue = paint(0.5f, 0, 0, 1);
}

/* The picture and its depth as targets. */
static void targets(void)
{
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_PSSetShader(ctx, d.colour, NULL, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &d.rtv, d.dsv);
}

/* What the next draw is: none of it ends a pass. */
static void next_draw(ID3D11Buffer *colour, ID3D11VertexShader *shader, ID3D11DepthStencilState *depth, UINT rows)
{
    D3D11_VIEWPORT port = { 0, 0, SIDE, rows, 0, 1 };
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &port);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &colour);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &colour);
    ID3D11DeviceContext_VSSetShader(ctx, shader, NULL, 0);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, depth, 0);
}

/* A new picture: red all over, its depth rising from 0 at the left to 1. */
static void ramp(void)
{
    float black[4] = {0};
    ID3D11DeviceContext_ClearState(ctx);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, d.rtv, black);
    targets();
    next_draw(d.red, d.ramp, d.write, SIDE);
    ID3D11DeviceContext_Draw(ctx, 4, 0);
}

/* Whether the depth stored in the middle of column <x> is in the range; one
 * that lies on a bound is in. */
static int inside(int x, float min, float max)
{
    float stored = (x + 0.5f) / SIDE;
    return stored >= min && stored <= max;
}

/* Each pixel of the picture: r, g, b, or ? for any other colour. */
static void look(void)
{
    D3D11_MAPPED_SUBRESOURCE map;
    unsigned char *p = read_back((ID3D11Resource *)d.target, (ID3D11Resource *)d.back, &map);
    for (int y = 0; y < SIDE; y++)
        for (int x = 0; x < SIDE; x++)
        {
            const unsigned char *c = p + y * map.RowPitch + x * 4;
            picture[y][x] = c[0] == 255 && !c[1] && !c[2] ? 'r' : !c[0] && c[1] == 255 && !c[2] ? 'g'
                          : !c[0] && !c[1] && c[2] == 255 ? 'b' : '?';
        }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)d.back, 0);
}

/* The picture drawn green where the stored depth is in a range, set within the
 * pass or, with <new_pass>, between two passes; then the test switched off and
 * a strip at the top drawn blue, all of it. */
static void bounds(nvapi_bounds set, int new_pass)
{
    static const struct { float min, max; int enable, device; const char *what; } cases[] = {
        { 0.25f, 0.75f, 1, 0, "depth bounds 0.25 to 0.75" },
        { 0.0f, 0.5f, 1, 1, "depth bounds 0 to 0.5, set through the device" },
        { 0.9f, 1.0f, 1, 0, "depth bounds 0.9 to 1" },
        { 0.0f, 1.0f, 1, 0, "depth bounds 0 to 1" },
        { 0.25f, 0.75f, 0, 0, "depth bounds switched off" },
    };
    for (unsigned n = 0; n < sizeof(cases) / sizeof(cases[0]); n++)
    {
        IUnknown *who = cases[n].device ? (IUnknown *)device : (IUnknown *)ctx;
        int answer = 0, wrong = 0;
        char line[200];
        ramp();
        if (new_pass)
        {
            /* The pass ends here (a read of the target): the range is set
             * between two passes and has to hold in the next. */
            answer = set(who, cases[n].enable, cases[n].min, cases[n].max);
            ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)d.back, (ID3D11Resource *)d.target);
        }
        next_draw(d.green, d.flat, d.none, SIDE);
        if (!new_pass) answer = set(who, cases[n].enable, cases[n].min, cases[n].max);
        ID3D11DeviceContext_Draw(ctx, 4, 0);
        answer |= set(who, 0, 0, 1);
        next_draw(d.blue, d.flat, d.none, 8);
        ID3D11DeviceContext_Draw(ctx, 4, 0);
        look();
        for (int y = 0; y < SIDE; y++)
            for (int x = 0; x < SIDE; x++)
                wrong += picture[y][x] != (y < 8 ? 'b' : !cases[n].enable || inside(x, cases[n].min, cases[n].max) ? 'g' : 'r');
        sprintf(line, "%s%s: answer %d, %d of %d pixels wrong", cases[n].what, new_pass ? ", in the next pass" : "", answer, wrong, SIDE * SIDE);
        say(!wrong && !answer, line);
    }
}

/* The range 0.25 to 0.75 in one pass, which draws the picture green, then the
 * pass after it, which draws it blue. */
static void bounds_after(nvapi_bounds set)
{
    static const char *what[] = {
        "the range kept, the next pass after a read of the picture: blue in the range alone",
        "ClearState, then the same targets: blue everywhere",
        "the range switched off, a pass without depth, then the same targets: blue everywhere",
        "the range switched off, the next pass after a read of the picture: blue everywhere",
    };
    for (int how = 0; how < 4; how++)
    {
        int answer, wrong = 0;
        char line[200];
        ramp();
        next_draw(d.green, d.flat, d.none, SIDE);
        answer = set((IUnknown *)ctx, 1, 0.25f, 0.75f);
        ID3D11DeviceContext_Draw(ctx, 4, 0);
        if (how == 1)
        {
            ID3D11DeviceContext_ClearState(ctx);
            targets();
        }
        if (how >= 2) answer |= set((IUnknown *)ctx, 0, 0, 1);
        if (how == 2)
        {
            /* DXMT may move this pass out of the way and join the two around it. */
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &d.other_rtv, NULL);
            ID3D11DeviceContext_Draw(ctx, 4, 0);
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &d.rtv, d.dsv);
        }
        if (how == 0 || how == 3)
            ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)d.back, (ID3D11Resource *)d.target);
        next_draw(d.blue, d.flat, d.none, SIDE);
        ID3D11DeviceContext_Draw(ctx, 4, 0);
        look();
        for (int y = 0; y < SIDE; y++)
            for (int x = 0; x < SIDE; x++)
                wrong += picture[y][x] != (how || inside(x, 0.25f, 0.75f) ? 'b' : 'r');
        sprintf(line, "%s: answer %d, %d of %d pixels wrong", what[how], answer, wrong, SIDE * SIDE);
        say(!wrong && !answer, line);
    }
}

int main(void)
{
    IDXGIDevice *dxgi;
    IDXGIAdapter *adapter;
    DXGI_ADAPTER_DESC desc;
    char line[200];
    check(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &device, NULL, &ctx), "device");
    check(ID3D11Device_QueryInterface(device, &IID_IDXGIDevice, (void **)&dxgi), "DXGI device");
    check(IDXGIDevice_GetAdapter(dxgi, &adapter), "adapter");
    IDXGIAdapter_GetDesc(adapter, &desc);
    HMODULE driver = LoadLibraryA("nvapi64.dll");
    nvapi_query query = driver ? (nvapi_query)(void *)GetProcAddress(driver, "nvapi_QueryInterface") : NULL;
    nvapi_initialize initialize = query ? (nvapi_initialize)query(0x0150e828) : NULL;
    int answer = initialize ? initialize() : -1;
    sprintf(line, "the card's maker is %04x (NVIDIA is 10de), the driver says %d when it is started", desc.VendorId, answer);
    say(desc.VendorId == 0x10de && !answer, line);
    if (answer) return 1;

    overlap((nvapi_overlap)query(0x65b93ca8), (nvapi_overlap)query(0x2216a357));
    nvapi_bounds set = (nvapi_bounds)query(0x7aaf7a04);
    make_drawing();
    for (int new_pass = 0; new_pass < 2; new_pass++) bounds(set, new_pass);
    bounds_after(set);

    /* Metal needs the lower bound first, and no range of it lets nothing through. */
    int refused, wrong = 0;
    ramp();
    next_draw(d.green, d.flat, d.none, SIDE);
    refused = !set((IUnknown *)ctx, 1, 0.25f, 0.75f) && set((IUnknown *)ctx, 1, 0.75f, 0.25f) != 0;
    ID3D11DeviceContext_Draw(ctx, 4, 0);
    look();
    for (int y = 0; y < SIDE; y++)
        for (int x = 0; x < SIDE; x++)
            wrong += picture[y][x] != (inside(x, 0.25f, 0.75f) ? 'g' : 'r');
    sprintf(line, "a range that ends before it begins is refused, the one before stays: %d of %d pixels wrong", wrong, SIDE * SIDE);
    say(refused && !wrong, line);
    return failed;
}
