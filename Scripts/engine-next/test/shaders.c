/* Does a shader compute what Direct3D 11 says it must? No window, no picture:
 * numbers go in, numbers come back, and each is compared with what the
 * specification allows.
 *
 *   division   x / y and 1 / y in vertex, pixel and compute shaders:
 *              x * (1 / y) with 1 ULP for the reciprocal is allowed, which is
 *              2.5 ULP at worst; zeros, infinities and NaN are exact
 *   position   a depth pass, then the same triangles from a shader that does much
 *              more with the same math: every pixel must pass the EQUAL test
 *   buffers    structured, raw and typed reads, writes and atomics inside a view,
 *              at its last element and past it: 0 comes back, nothing is written
 *
 * Arithmetic is tried twice: as a compiler marks it for games, free to be
 * refactored, and precise.
 *
 *   shaders.exe [only]
 *
 * It prints a line for each part. Exit code 0 means all of it was right. */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIDE      64                /* pairs of numbers, one pixel each */
#define PAIRS     (SIDE * SIDE)
#define VIEW      1024              /* the depth test's picture */
#define TRIANGLES 20000
#define WORDS     256               /* a buffer under test */
#define PROBES    24                /* addresses tried */

static const char source[] =
    /* division */
    "StructuredBuffer<float2> pairs : register(t0);\n"
    "float2 divide(uint i) { float2 p = pairs[i]; return float2(p.x / p.y, 1 / p.y); }\n"
    "RWStructuredBuffer<float2> results : register(u0);\n"
    "[numthreads(64, 1, 1)] void cs_divide(uint3 id : SV_DispatchThreadID) { results[id.x] = divide(id.x); }\n"
    "struct V { float4 at : SV_Position; nointerpolation float2 r : R; };\n"
    "V vs_divide(uint id : SV_VertexID) { V v; v.r = divide(id);\n"
    "  v.at = float4((id % 64 + 0.5) / 32 - 1, 1 - (id / 64 + 0.5) / 32, 0.5, 1); return v; }\n"
    "float4 ps_value(V v) : SV_Target { return v.r.xyxy; }\n"
    "float4 vs_all(uint id : SV_VertexID) : SV_Position { return float4(id & 1 ? 3 : -1, id & 2 ? -3 : 1, 0.5, 1); }\n"
    "float4 ps_divide(float4 at : SV_Position) : SV_Target { return divide((uint)at.y * 64 + (uint)at.x).xyxy; }\n"
    "float4 vs_w(uint id : SV_VertexID) : SV_Position { return float4(id & 1 ? 3 : -1, id & 2 ? -3 : 1, 0.5, 1) * 7; }\n"
    "float4 ps_w(float4 at : SV_Position) : SV_Target { return at; }\n"
    /* position */
    "StructuredBuffer<float4> corners : register(t0);\n"
    "cbuffer c : register(b0) { float4x4 world, view; float4 scale; };\n"
    "float4 place(float4 v, out float3 w) { w = v.xyz / v.w; w = w * scale.xyz / scale.w + world[3].xyz;\n"
    "  float4 q = mul(world, float4(w, 1)); q.xyz = q.xyz / q.w; q.w = 1; return mul(view, q); }\n"
    "struct Q { float4 at : SV_Position; float4 a : A; float4 b : B; float4 c : C; };\n"
    "Q more(float4 at, float4 v, float3 w) { Q q; q.at = at; q.a = float4(w / length(w), at.z / at.w); q.b = at / at.w + at.x * view[0];\n"
    "  q.c = float4(v.xyz / v.w, 1 / v.w) * scale + float4(w * scale.xyz / scale.w, 1); return q; }\n"
    "float4 vs_depth(uint id : SV_VertexID) : SV_Position { float3 w; return place(corners[id], w); }\n"
    "Q vs_scene(uint id : SV_VertexID) { float3 w; float4 v = corners[id]; float4 at = place(v, w); return more(at, v, w); }\n"
    "float4 ps_scene(Q q) : SV_Target { return 1 + 0.0001 * saturate(q.a + q.b + q.c); }\n"
    /* buffers: what each probe reads goes into eight rows of four numbers */
    "struct S { uint a; uint2 b; uint4 c; uint d; };\n"
    "StructuredBuffer<uint> probes : register(t0);\n"
    "StructuredBuffer<uint4> four : register(t1);\n"
    "StructuredBuffer<uint3> three : register(t2);\n"
    "StructuredBuffer<S> mixed : register(t3);\n"
    "ByteAddressBuffer raw : register(t4);\n"
    "Buffer<uint> typed : register(t5);\n"
    "RWStructuredBuffer<uint4> seen : register(u0);\n"
    "groupshared uint4 shared_four[8];\n"
    "[numthreads(8, 1, 1)] void cs_read(uint3 id : SV_DispatchThreadID, uint l : SV_GroupIndex) {\n"
    "  shared_four[l] = uint4(id.x, id.x + 1, id.x + 2, id.x + 3); GroupMemoryBarrierWithGroupSync();\n"
    "  if (id.x >= 24) return; uint p = probes[id.x], r = id.x * 8;\n"
    "  seen[r + 0] = four[p]; seen[r + 1] = uint4(three[p], four[p].w); S s = mixed[p];\n"
    "  seen[r + 2] = s.c.wzyx; seen[r + 3] = uint4(s.b, s.a, s.d);\n"
    "  seen[r + 4] = raw.Load4(p * 4); seen[r + 5] = uint4(raw.Load3(p * 4), raw.Load(p * 4));\n"
    "  seen[r + 6] = uint4(raw.Load2(p * 4), typed[p], four[p].y); seen[r + 7] = shared_four[l ^ 1]; }\n"
    "RWStructuredBuffer<uint4> to_four : register(u1);\n"
    "RWStructuredBuffer<uint3> to_three : register(u2);\n"
    "RWByteAddressBuffer to_raw : register(u3);\n"
    "RWBuffer<uint> to_typed : register(u4);\n"
    "RWStructuredBuffer<uint2> to_two : register(u5);\n"
    "[numthreads(8, 1, 1)] void cs_write(uint3 id : SV_DispatchThreadID) { if (id.x >= 24) return; uint p = probes[id.x], v = 5000 + id.x * 4;\n"
    "  to_four[p] = uint4(v, v + 1, v + 2, v + 3); to_three[p] = uint3(v, v + 1, v + 2); to_two[p] = uint2(v, v + 1); to_typed[p] = v;\n"
    "  to_raw.Store4(min(p, 0x0fffffff) * 16, uint4(v, v + 1, v + 2, v + 3)); }\n"
    "[numthreads(1, 1, 1)] void cs_tail(uint3 id : SV_DispatchThreadID) { to_raw.Store4(probes[0] * 4, uint4(1, 2, 3, 4)); to_raw.Store3(probes[1] * 4, uint3(5, 6, 7)); }\n"
    /* a number is swapped only where it still is what it was (raw buffers have
     * no atomics in Wine's compiler; to DXMT they are raw writes) */
    "[numthreads(8, 1, 1)] void cs_atomic(uint3 id : SV_DispatchThreadID) { if (id.x >= 24) return; uint p = probes[id.x], v = 5000 + id.x; uint4 was;\n"
    "  InterlockedAdd(to_four[p].y, v, was.x); InterlockedCompareExchange(to_four[p].z, 1022 + p * 4, v, was.y); InterlockedMax(to_three[p].z, v);\n"
    "  InterlockedExchange(to_two[p].y, v, was.z);\n"
    "  if (id.x & 1) InterlockedAdd(to_typed[p], v, was.w); else InterlockedCompareExchange(to_typed[p], 1020 + p, v, was.w);\n"
    "  seen[id.x] = was; }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static int wrong;
static int refactor; /* shaders are made as a game's are: their arithmetic may be refactored */

static void check(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) return;
    fprintf(stderr, "%s failed: 0x%08lx\n", what, (unsigned long)hr);
    exit(2);
}

static void said(const char *part, int bad, const char *detail)
{
    printf("%-44s %s%s%s\n", part, bad ? "WRONG" : "right", detail[0] ? ": " : "", detail);
    wrong |= bad != 0;
}

static ID3DBlob *compile(const char *entry, const char *profile)
{
    ID3DBlob *code = NULL, *errors = NULL;
    HRESULT hr = D3DCompile(source, sizeof(source) - 1, NULL, NULL, NULL, entry, profile, 0, 0, &code, &errors);
    if (FAILED(hr) && errors) fprintf(stderr, "%s: %s", entry, (char *)ID3D10Blob_GetBufferPointer(errors));
    check(hr, "D3DCompile");
    return code;
}

/* Microsoft's compiler starts a shader with dcl_globalFlags refactoringAllowed.
 * Wine's leaves it out, so it is put in: one more word in the code's chunk. */
static void *with_refactoring(const void *code, SIZE_T *size)
{
    const UINT flag = 106 | 1 << 11 | 1 << 24;
    UINT *made = malloc(*size + 4), *chunks = made + 8, count, at = 0;
    memcpy(made, code, *size);
    count = made[7];
    for (UINT i = 0; i < count; i++)
        if (!memcmp((char *)made + chunks[i], "SHEX", 4) || !memcmp((char *)made + chunks[i], "SHDR", 4)) at = chunks[i];
    if (!at) exit(2);
    for (UINT i = 0; i < count; i++) if (chunks[i] > at) chunks[i] += 4;
    at /= 4; /* the chunk: name, size, version, words, code */
    memmove(made + at + 5, made + at + 4, *size - (at + 4) * 4);
    made[at + 4] = flag;
    made[at + 3]++; made[at + 1] += 4; made[6] += 4; *size += 4;
    return made;
}

/* A shader by its name: vs_, ps_ or cs_. */
static void *shader(const char *entry)
{
    ID3DBlob *code = compile(entry, entry[0] == 'v' ? "vs_5_0" : entry[0] == 'p' ? "ps_5_0" : "cs_5_0");
    SIZE_T size = ID3D10Blob_GetBufferSize(code);
    const void *bytes = ID3D10Blob_GetBufferPointer(code);
    if (refactor) bytes = with_refactoring(bytes, &size);
    void *made = NULL;
    const char *folder = getenv("KEEP_SHADERS");
    if (folder)
    {
        char path[MAX_PATH];
        FILE *f;
        snprintf(path, sizeof(path), "%s/%s%s.cso", folder, entry, refactor ? "" : "_precise");
        if ((f = fopen(path, "wb"))) { fwrite(bytes, 1, size, f); fclose(f); }
    }
    if (entry[0] == 'v') check(ID3D11Device_CreateVertexShader(device, bytes, size, NULL, (ID3D11VertexShader **)&made), entry);
    else if (entry[0] == 'p') check(ID3D11Device_CreatePixelShader(device, bytes, size, NULL, (ID3D11PixelShader **)&made), entry);
    else check(ID3D11Device_CreateComputeShader(device, bytes, size, NULL, (ID3D11ComputeShader **)&made), entry);
    ID3D10Blob_Release(code);
    return made;
}

static ID3D11Buffer *buffer(const void *data, UINT size, UINT stride, UINT bind, UINT misc)
{
    ID3D11Buffer *made;
    D3D11_BUFFER_DESC desc = { size, D3D11_USAGE_DEFAULT, bind, 0, misc, stride };
    D3D11_SUBRESOURCE_DATA from = { data };
    check(ID3D11Device_CreateBuffer(device, &desc, data ? &from : NULL, &made), "CreateBuffer");
    return made;
}

static ID3D11ShaderResourceView *reading(ID3D11Buffer *b, DXGI_FORMAT format, UINT first, UINT count, UINT flags)
{
    ID3D11ShaderResourceView *made;
    D3D11_SHADER_RESOURCE_VIEW_DESC desc = { format, D3D11_SRV_DIMENSION_BUFFEREX };
    desc.BufferEx.FirstElement = first; desc.BufferEx.NumElements = count; desc.BufferEx.Flags = flags;
    check(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)b, &desc, &made), "CreateShaderResourceView");
    return made;
}

static ID3D11UnorderedAccessView *writing(ID3D11Buffer *b, DXGI_FORMAT format, UINT first, UINT count, UINT flags)
{
    ID3D11UnorderedAccessView *made;
    D3D11_UNORDERED_ACCESS_VIEW_DESC desc = { format, D3D11_UAV_DIMENSION_BUFFER };
    desc.Buffer.FirstElement = first; desc.Buffer.NumElements = count; desc.Buffer.Flags = flags;
    check(ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)b, &desc, &made), "CreateUnorderedAccessView");
    return made;
}

static void read_buffer(ID3D11Buffer *b, void *to, UINT size)
{
    ID3D11Buffer *copy;
    D3D11_BUFFER_DESC desc = { size, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
    D3D11_MAPPED_SUBRESOURCE map;
    check(ID3D11Device_CreateBuffer(device, &desc, NULL, &copy), "CreateBuffer");
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy, (ID3D11Resource *)b);
    check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map), "Map");
    memcpy(to, map.pData, size);
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)copy, 0);
    ID3D11Buffer_Release(copy);
}

static ID3D11Texture2D *texture(UINT side, DXGI_FORMAT format, UINT bind)
{
    ID3D11Texture2D *made;
    D3D11_TEXTURE2D_DESC desc = { side, side, 1, 1, format, { 1, 0 }, bind ? D3D11_USAGE_DEFAULT : D3D11_USAGE_STAGING, bind,
                                  bind ? 0 : D3D11_CPU_ACCESS_READ };
    check(ID3D11Device_CreateTexture2D(device, &desc, NULL, &made), "CreateTexture2D");
    return made;
}

static void read_texture(ID3D11Texture2D *t, void *to, UINT side, UINT pixel, DXGI_FORMAT format)
{
    ID3D11Texture2D *copy = texture(side, format, 0);
    D3D11_MAPPED_SUBRESOURCE map;
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy, (ID3D11Resource *)t);
    check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map), "Map");
    for (UINT y = 0; y < side; y++) memcpy((char *)to + y * side * pixel, (char *)map.pData + y * map.RowPitch, side * pixel);
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)copy, 0);
    ID3D11Texture2D_Release(copy);
}

static UINT random_bits(void)
{
    static UINT64 state = 0x9e3779b97f4a7c15ull;
    state ^= state << 13; state ^= state >> 7; state ^= state << 17;
    return (UINT)(state >> 32);
}
static float random_between(float low, float high) { return low + (high - low) * (random_bits() >> 8) / 16777216.0f; }

/* How far a quotient is from the right one, in units of its last place. */
static double off_by(float got, double right)
{
    float nearest = (float)right;
    if (isnan(right)) return isnan(got) ? 0 : 1e9;
    if (isinf(nearest) || nearest == 0) return got == nearest ? 0 : 1e9;
    return fabs(got - right) / fabs(nextafterf(nearest, INFINITY) - nearest);
}

static void division(void)
{
    static float pairs[PAIRS][2], got[PAIRS][4];
    static float computed[PAIRS][2];
    static const float odd[] = { 0, -0.0f, 1, -1, INFINITY, -INFINITY, NAN, 3 };
    static const char *const names[] = { "division in compute shaders", "division in vertex shaders", "division in pixel shaders" };
    D3D11_VIEWPORT vp = { 0, 0, SIDE, SIDE, 0, 1 };
    ID3D11Texture2D *t = texture(SIDE, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
    ID3D11RenderTargetView *target;
    ID3D11ShaderResourceView *in;
    ID3D11UnorderedAccessView *out;
    ID3D11Buffer *b, *r;
    char text[160];

    for (int i = 0; i < PAIRS; i++)
        for (int k = 0; k < 2; k++)
        {
            pairs[i][k] = ldexpf(random_between(1, 2), (int)(random_bits() % 60) - 30) * (random_bits() & 1 ? -1 : 1);
            if (i < 64) pairs[i][k] = odd[k ? i % 8 : i / 8];
        }
    b = buffer(pairs, sizeof(pairs), 8, D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED);
    in = reading(b, DXGI_FORMAT_UNKNOWN, 0, PAIRS, 0);
    r = buffer(NULL, sizeof(computed), 8, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED);
    out = writing(r, DXGI_FORMAT_UNKNOWN, 0, PAIRS, 0);
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)t, NULL, &target), "CreateRenderTargetView");
    ID3D11DeviceContext_CSSetShaderResources(context, 0, 1, &in);
    ID3D11DeviceContext_VSSetShaderResources(context, 0, 1, &in);
    ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, &in);
    ID3D11DeviceContext_RSSetViewports(context, 1, &vp);

    for (int run = 0; run < 6; run++)
    {
        double worst = 0;
        int bad = 0, stage = run / 2;
        refactor = !(run & 1);
        if (stage == 0)
        {
            static ID3D11UnorderedAccessView *const none;
            ID3D11DeviceContext_CSSetShader(context, shader("cs_divide"), NULL, 0);
            ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, &out, NULL);
            ID3D11DeviceContext_Dispatch(context, PAIRS / 64, 1, 1);
            ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, (ID3D11UnorderedAccessView **)&none, NULL);
            read_buffer(r, computed, sizeof(computed));
            for (int i = 0; i < PAIRS; i++) memcpy(got[i], computed[i], sizeof(computed[i]));
        }
        else
        {
            ID3D11DeviceContext_OMSetRenderTargets(context, 1, &target, NULL);
            ID3D11DeviceContext_VSSetShader(context, shader(stage == 1 ? "vs_divide" : "vs_all"), NULL, 0);
            ID3D11DeviceContext_PSSetShader(context, shader(stage == 1 ? "ps_value" : "ps_divide"), NULL, 0);
            ID3D11DeviceContext_IASetPrimitiveTopology(context, stage == 1 ? D3D11_PRIMITIVE_TOPOLOGY_POINTLIST : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ID3D11DeviceContext_Draw(context, stage == 1 ? PAIRS : 3, 0);
            read_texture(t, got, SIDE, 16, DXGI_FORMAT_R32G32B32A32_FLOAT);
        }
        text[0] = 0;
        for (int i = 0; i < PAIRS; i++)
            for (int k = 0; k < 2; k++)
            {
                double over = k ? 1 : pairs[i][0], off = off_by(got[i][k], over / pairs[i][1]);
                if (off > worst && off < 1e9) worst = off;
                if (off <= 2.5) continue;
                if (!bad++) snprintf(text, sizeof(text), "%g / %g gave %g, ", over, pairs[i][1], got[i][k]);
            }
        snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s%d of %d out of bounds, the rest within %.2f ULP", refactor ? "" : "precise, ", bad, PAIRS * 2, worst);
        said(names[stage], bad, text);
    }
    refactor = 1;

    ID3D11DeviceContext_VSSetShader(context, shader("vs_w"), NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, shader("ps_w"), NULL, 0);
    ID3D11DeviceContext_Draw(context, 3, 0);
    read_texture(t, got, SIDE, 16, DXGI_FORMAT_R32G32B32A32_FLOAT);
    snprintf(text, sizeof(text), "%.7g for 7", got[PAIRS / 2 + 9][3]);
    said("a pixel's own w", off_by(got[PAIRS / 2 + 9][3], 7) > 2.5 || got[0][0] != 0.5f, text);
}

static void position(void)
{
    static float corners[TRIANGLES * 3][4], depths[VIEW][VIEW];
    static UINT colours[VIEW][VIEW];
    static const float black[4];
    const float numbers[] = {
        0.83f, 0.17f, -0.31f, 0.011f,  -0.23f, 0.91f, 0.07f, -0.023f,  0.29f, -0.13f, 0.87f, 0.31f,  0.011f, 0.017f, 0.013f, 1.07f,
        1.13f, 0.019f, 0.07f, 0.003f,  -0.029f, 1.21f, 0.05f, 0.007f,  0.003f, 0.011f, 0.43f, 0.47f,  0.05f, 0.07f, 0.31f, 1.17f,
        0.97f, 1.03f, 0.89f, 1.11f };
    D3D11_VIEWPORT vp = { 0, 0, VIEW, VIEW, 0, 1 };
    D3D11_RASTERIZER_DESC rd = { D3D11_FILL_SOLID, D3D11_CULL_NONE };
    D3D11_DEPTH_STENCIL_DESC first = { TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS }, second = { TRUE, D3D11_DEPTH_WRITE_MASK_ZERO, D3D11_COMPARISON_EQUAL };
    D3D11_DEPTH_STENCIL_VIEW_DESC dd = { DXGI_FORMAT_D32_FLOAT, D3D11_DSV_DIMENSION_TEXTURE2D };
    ID3D11Texture2D *d = texture(VIEW, DXGI_FORMAT_R32_TYPELESS, D3D11_BIND_DEPTH_STENCIL), *t = texture(VIEW, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET);
    ID3D11DepthStencilState *write, *equal;
    ID3D11DepthStencilView *depth;
    ID3D11RenderTargetView *target;
    ID3D11RasterizerState *raster;
    ID3D11ShaderResourceView *in;
    ID3D11Buffer *constants;
    char text[96];

    for (int i = 0; i < TRIANGLES; i++)
    {
        float x = random_between(-1, 1), y = random_between(-1, 1), z = random_between(0.1f, 0.9f);
        for (int k = 0; k < 3; k++)
        {
            float w = random_between(0.3f, 3), *c = corners[i * 3 + k];
            c[0] = (x + random_between(-0.04f, 0.04f)) * w; c[1] = (y + random_between(-0.04f, 0.04f)) * w;
            c[2] = (z + random_between(-0.04f, 0.04f)) * w; c[3] = w;
        }
    }
    in = reading(buffer(corners, sizeof(corners), 16, D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED), DXGI_FORMAT_UNKNOWN, 0, TRIANGLES * 3, 0);
    constants = buffer(numbers, sizeof(numbers), 0, D3D11_BIND_CONSTANT_BUFFER, 0);
    check(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)d, &dd, &depth), "CreateDepthStencilView");
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)t, NULL, &target), "CreateRenderTargetView");
    check(ID3D11Device_CreateDepthStencilState(device, &first, &write), "CreateDepthStencilState");
    check(ID3D11Device_CreateDepthStencilState(device, &second, &equal), "CreateDepthStencilState");
    check(ID3D11Device_CreateRasterizerState(device, &rd, &raster), "CreateRasterizerState");
    ID3D11DeviceContext_RSSetState(context, raster);
    ID3D11DeviceContext_RSSetViewports(context, 1, &vp);
    ID3D11DeviceContext_VSSetShaderResources(context, 0, 1, &in);
    ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 1, &constants);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for (refactor = 1; refactor >= 0; refactor--)
    {
        int covered = 0, missed = 0;
        ID3D11DeviceContext_ClearDepthStencilView(context, depth, D3D11_CLEAR_DEPTH, 1, 0);
        ID3D11DeviceContext_ClearRenderTargetView(context, target, black);
        ID3D11DeviceContext_OMSetRenderTargets(context, 0, NULL, depth);
        ID3D11DeviceContext_OMSetDepthStencilState(context, write, 0);
        ID3D11DeviceContext_VSSetShader(context, shader("vs_depth"), NULL, 0);
        ID3D11DeviceContext_PSSetShader(context, NULL, NULL, 0);
        ID3D11DeviceContext_Draw(context, TRIANGLES * 3, 0);
        ID3D11DeviceContext_OMSetRenderTargets(context, 1, &target, depth);
        ID3D11DeviceContext_OMSetDepthStencilState(context, equal, 0);
        ID3D11DeviceContext_VSSetShader(context, shader("vs_scene"), NULL, 0);
        ID3D11DeviceContext_PSSetShader(context, shader("ps_scene"), NULL, 0);
        ID3D11DeviceContext_Draw(context, TRIANGLES * 3, 0);
        read_texture(d, depths, VIEW, 4, DXGI_FORMAT_R32_TYPELESS);
        read_texture(t, colours, VIEW, 4, DXGI_FORMAT_R8G8B8A8_UNORM);
        for (int i = 0; i < VIEW * VIEW; i++) if (depths[0][i] < 1) { covered++; missed += !colours[0][i]; }
        snprintf(text, sizeof(text), "%s%d of %d pixels missed", refactor ? "" : "precise, ", missed, covered);
        said("the same position in two shaders", missed || covered < VIEW * VIEW / 4, text);
    }
    refactor = 1;
    ID3D11DeviceContext_OMSetRenderTargets(context, 0, NULL, NULL);
}

/* The views start some way into their buffers and end before them: what lies
 * around a view must neither be seen nor touched. */
enum { FIRST = 5, COUNT = 9 };
enum { SHADERS = D3D11_BIND_SHADER_RESOURCE, WRITES = D3D11_BIND_UNORDERED_ACCESS, STRUCTS = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, RAW = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS };
static const UINT strides[] = { 16, 12, 4, 4, 8 }; /* to_four, to_three, to_raw, to_typed, to_two */
static UINT words[WORDS];

/* The five buffers shaders write to, as they were, bound after the first one. */
static void fresh(ID3D11Buffer **to, ID3D11UnorderedAccessView **out)
{
    for (int i = 0; i < 5; i++)
    {
        UINT whole = i == 2 || i == 3;
        to[i] = buffer(words, WORDS * 4 / strides[i] * strides[i], whole ? 0 : strides[i], WRITES, i == 2 ? RAW : i == 3 ? 0 : STRUCTS);
        out[i + 1] = writing(to[i], i == 2 ? DXGI_FORMAT_R32_TYPELESS : i == 3 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_UNKNOWN, whole ? FIRST * 4 : FIRST,
                             whole ? COUNT * 4 : COUNT, i == 2 ? D3D11_BUFFER_UAV_FLAG_RAW : 0);
    }
    ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 6, out, NULL);
}

static void compare(const char *part, ID3D11Buffer *b, const UINT *model, UINT size)
{
    static UINT after[WORDS];
    char text[96] = "";
    int wrongs = 0;
    read_buffer(b, after, size * 4);
    for (UINT k = 0; k < size; k++)
        if (after[k] != model[k] && !wrongs++) snprintf(text, sizeof(text), "number %u is %u for %u", k, after[k], model[k]);
    said(part, wrongs, text);
}

static void buffers(void)
{
    static const UINT probes[PROBES] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 33, 34, 35, 36, 37, 1000, 0x3fffffff, 0x7fffffff, 0x80000000, 0xfffffffe, 0xffffffff };
    static UINT seen[PROBES * 8][4], after[WORDS], model[WORDS];
    static const char *const reads[] = { "read four numbers", "read three", "read four, backwards", "read two and two ones", "raw, four", "raw, three and one", "raw two, typed one", "shared memory" };
    static const char *const writes[] = { "write four numbers", "write three", "raw, write four", "typed, write one", "write two", "raw, over the end" };
    static const char *const atomics[] = { "atomics, four numbers", "atomics, three", NULL, "atomics, typed", "atomics, two" };
    ID3D11ShaderResourceView *in[6];
    ID3D11UnorderedAccessView *out[6];
    ID3D11Buffer *to[5], *results;
    UINT tails[2];
    int bad[8] = { 0 }, wrongs = 0;
    char text[96], first_bad[8][96] = { { 0 } };

    for (UINT i = 0; i < WORDS; i++) words[i] = 1000 + i;
    in[0] = reading(buffer(probes, sizeof(probes), 4, SHADERS, STRUCTS), DXGI_FORMAT_UNKNOWN, 0, PROBES, 0);
    in[1] = reading(buffer(words, sizeof(words), 16, SHADERS, STRUCTS), DXGI_FORMAT_UNKNOWN, FIRST, COUNT, 0);
    in[2] = reading(buffer(words, sizeof(words) / 12 * 12, 12, SHADERS, STRUCTS), DXGI_FORMAT_UNKNOWN, FIRST, COUNT, 0);
    in[3] = reading(buffer(words, sizeof(words), 32, SHADERS, STRUCTS), DXGI_FORMAT_UNKNOWN, FIRST, COUNT, 0);
    /* a raw view starts on 16 bytes */
    in[4] = reading(buffer(words, sizeof(words), 0, SHADERS, RAW), DXGI_FORMAT_R32_TYPELESS, 8, COUNT * 4, D3D11_BUFFEREX_SRV_FLAG_RAW);
    in[5] = reading(buffer(words, sizeof(words), 0, SHADERS, 0), DXGI_FORMAT_R32_UINT, 16, COUNT * 4, 0);
    results = buffer(NULL, sizeof(seen), 16, WRITES, STRUCTS);
    out[0] = writing(results, DXGI_FORMAT_UNKNOWN, 0, PROBES * 8, 0);
    ID3D11DeviceContext_CSSetShaderResources(context, 0, 6, in);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, out, NULL);
    ID3D11DeviceContext_CSSetShader(context, shader("cs_read"), NULL, 0);
    ID3D11DeviceContext_Dispatch(context, (PROBES + 7) / 8, 1, 1);
    read_buffer(results, seen, sizeof(seen));
    for (UINT i = 0; i < PROBES; i++)
    {
#define WORD(view, n, count) ((n) < (count) ? 1000 + (view) + (n) : 0) /* what a checked word reads */
        UINT p = probes[i], inside = p < COUNT, f = 1000 + (FIRST + p) * 4, t = 1000 + (FIRST + p) * 3, s = 1000 + (FIRST + p) * 8;
#define AT(n) ((UINT64)(p & 0x3fffffff) + (n) < 0x40000000 ? (p & 0x3fffffff) + (n) : ~0u) /* a byte address wraps at 32 bits */
        UINT right[8][4] = {
            { f, f + 1, f + 2, f + 3 }, { t, t + 1, t + 2, f + 3 }, { s + 6, s + 5, s + 4, s + 3 }, { s + 1, s + 2, s, s + 7 },
            { WORD(8, AT(0), 36), WORD(8, AT(1), 36), WORD(8, AT(2), 36), WORD(8, AT(3), 36) },
            { WORD(8, AT(0), 36), WORD(8, AT(1), 36), WORD(8, AT(2), 36), WORD(8, AT(0), 36) },
            { WORD(8, AT(0), 36), WORD(8, AT(1), 36), WORD(16, p, 36), f + 1 },
            { i ^ 1, (i ^ 1) + 1, (i ^ 1) + 2, (i ^ 1) + 3 } };
        for (int row = 0; row < 8; row++)
            for (int k = 0; k < 4; k++)
            {
                UINT want = row < 4 || (row == 6 && k == 3) ? inside ? right[row][k] : 0 : right[row][k], got = seen[i * 8 + row][k];
                if (got != want && !bad[row]++) snprintf(first_bad[row], 96, "element %#x, number %d: %u for %u", p, k, got, want);
            }
    }
    for (int row = 0; row < 8; row++) said(reads[row], bad[row], first_bad[row]);

    fresh(to, out);
    ID3D11DeviceContext_CSSetShader(context, shader("cs_write"), NULL, 0);
    ID3D11DeviceContext_Dispatch(context, (PROBES + 7) / 8, 1, 1);
    for (int i = 0; i < 5; i++)
    {
        UINT raw = i == 2, typed = i == 3, each = raw ? 4 : typed ? 1 : strides[i] / 4;
        memcpy(model, words, sizeof(model));
        for (UINT k = 0; k < PROBES; k++)
        {
            UINT at = raw && probes[k] > 0x0fffffff ? 0x0fffffff : probes[k];
            if (at < (typed ? COUNT * 4 : COUNT)) for (UINT n = 0; n < each; n++) model[(typed ? FIRST * 4 : FIRST * each) + at * each + n] = 5000 + k * 4 + n;
        }
        compare(writes[i], to[i], model, WORDS / each * each);
    }
    /* four numbers from the last but one, three from the last: what still fits is written */
    tails[0] = COUNT * 4 - 2;
    tails[1] = COUNT * 4 - 1;
    in[0] = reading(buffer(tails, sizeof(tails), 4, SHADERS, STRUCTS), DXGI_FORMAT_UNKNOWN, 0, 2, 0);
    ID3D11DeviceContext_CSSetShaderResources(context, 0, 1, in);
    ID3D11DeviceContext_CSSetShader(context, shader("cs_tail"), NULL, 0);
    ID3D11DeviceContext_Dispatch(context, 1, 1, 1);
    read_buffer(to[2], after, sizeof(after));
    snprintf(text, sizeof(text), "%u %u %u", after[FIRST * 4 + COUNT * 4 - 2], after[FIRST * 4 + COUNT * 4 - 1], after[FIRST * 4 + COUNT * 4]);
    said(writes[5], after[FIRST * 4 + COUNT * 4 - 2] != 1 || after[FIRST * 4 + COUNT * 4 - 1] != 5 || after[FIRST * 4 + COUNT * 4] != 1000 + FIRST * 4 + COUNT * 4, text);

    in[0] = reading(buffer(probes, sizeof(probes), 4, SHADERS, STRUCTS), DXGI_FORMAT_UNKNOWN, 0, PROBES, 0);
    ID3D11DeviceContext_CSSetShaderResources(context, 0, 1, in);
    fresh(to, out);
    ID3D11DeviceContext_CSSetShader(context, shader("cs_atomic"), NULL, 0);
    ID3D11DeviceContext_Dispatch(context, (PROBES + 7) / 8, 1, 1);
    read_buffer(results, seen, sizeof(seen));
    text[0] = 0;
    for (int i = 0; i < 5; i++)
    {
        UINT n = strides[i] / 4;
        if (!atomics[i]) continue;
        memcpy(model, words, sizeof(model));
        for (UINT k = 0; k < PROBES; k++)
        {
            UINT p = probes[k], v = 5000 + k, *m, *was = seen[k], right;
            if (p >= (n == 1 ? COUNT * 4 : COUNT)) continue;
            m = &model[n == 1 ? FIRST * 4 + p : (FIRST + p) * n];
            if (i == 0) { right = was[0] == m[1] && was[1] == m[2]; m[1] += v; m[2] = v; }
            else if (i == 3) { right = was[3] == m[0]; m[0] = k & 1 ? m[0] + v : v; }
            else { right = i == 1 || was[2] == m[1]; m[n - 1] = v; }
            if (!right && !wrongs++) snprintf(text, sizeof(text), "%s, element %u: %u %u %u %u", atomics[i], p, was[0], was[1], was[2], was[3]);
        }
        compare(atomics[i], to[i], model, WORDS / n * n);
    }
    said("atomics, what they return", wrongs, text);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } parts[] = { { "division", division }, { "position", position }, { "buffers", buffers } };
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    check(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context), "D3D11CreateDevice");
    for (int i = 0; i < ARRAYSIZE(parts); i++) if (argc < 2 || !strcmp(argv[1], parts[i].name)) parts[i].run();
    fflush(stdout);
    return wrong;
}
