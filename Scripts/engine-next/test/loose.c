/* What Direct3D 11 draws although its parts do not quite fit together. Metal
 * makes a pipeline only from parts that fit, so DXMT has to see to the rest.
 * A triangle over a small picture, and a pixel of it read back; a window (a small
 * empty one, for a moment) only for "presents".
 *
 *   textures   a texture starts with its data, whatever the pitch says where it
 *              means nothing (one row, one slice), and however wide it is
 *   inputs     a pixel shader reads what the stage before it doesn't write (0),
 *              or writes as another type (the same bits)
 *   vertices   a vertex shader has inputs and no input layout is set: they are 0
 *   outputs    a pixel shader writes another type than the target has: the bits
 *   refused    a draw that Metal has no pipeline for, or that has no vertex
 *              shader, is left out, and nothing else
 *   borders    a border colour Metal doesn't have: the nearest one it has
 *   stream     stream output goes into the buffer set for the draw, whatever is
 *              drawn between
 *   presents   a frame for a window without a size, as a minimised one is, is
 *              not shown, and the game draws on
 *
 *   loose.exe [part]...
 *
 * It prints a line for each case. Exit code 0 means all of it was right. */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIDE 16

static const char source[] =
    "float4 place(uint id) { return float4(id & 1 ? 3 : -1, id & 2 ? -3 : 1, 0.5, 1); }\n"
    "float4 vs_all(uint id : SV_VertexID) : SV_Position { return place(id); }\n"
    /* what a vertex shader writes ... */
    "struct A4 { float4 at : SV_Position; float4 a : A; };\n"
    "struct A2 { float4 at : SV_Position; float2 a : A; };\n"
    "struct A3 { float4 at : SV_Position; float3 a : A; };\n"
    "struct AU { float4 at : SV_Position; nointerpolation uint4 a : A; };\n"
    "struct AI { float4 at : SV_Position; nointerpolation int4 a : A; };\n"
    "A4 vs_a4(uint id : SV_VertexID) { A4 v = { place(id), 0.25, 0.5, 0.75, 1 }; return v; }\n"
    "A2 vs_a2(uint id : SV_VertexID) { A2 v = { place(id), 0.25, 0.5 }; return v; }\n"
    "A3 vs_a3(uint id : SV_VertexID) { A3 v = { place(id), 0.25, 0.5, 0.75 }; return v; }\n"
    "AU vs_au(uint id : SV_VertexID) { AU v = { place(id), asuint(float4(0.25, 0.5, 0.75, 1)) }; return v; }\n"
    "AI vs_ai(uint id : SV_VertexID) { AI v = { place(id), asint(float4(0.25, 0.5, 0.75, 1)) }; return v; }\n"
    /* ... and what the pixel shader reads. Alpha 1 says that it ran. */
    "float4 ps_ab(float4 at : SV_Position, float4 a : A, float4 b : B) : SV_Target { return float4(a.xy, b.x, 1); }\n"
    "float4 ps_alone(float4 b : B) : SV_Target { return float4(b.xyz, 1); }\n"
    "float4 ps_packed(float4 at : SV_Position, float2 a : A, float2 b : B) : SV_Target { return float4(a, b.x, 1); }\n"
    "float4 ps_a4(float4 at : SV_Position, float4 a : A) : SV_Target { return float4(a.xyz, 1); }\n"
    "float4 ps_au(float4 at : SV_Position, nointerpolation uint4 a : A) : SV_Target { return float4(asfloat(a.xyz), 1); }\n"
    "float4 ps_ai(float4 at : SV_Position, nointerpolation int4 a : A) : SV_Target { return float4(asfloat(a.xyz), 1); }\n"
    "float4 ps_both(float4 at : SV_Position, nointerpolation uint4 a : A, float4 b : B) : SV_Target { return float4(asfloat(a.xy), b.x, 1); }\n"
    /* the same after a geometry shader and after a domain shader */
    "[maxvertexcount(3)] void gs_a4(triangle A4 v[3], inout TriangleStream<A4> s) { for (uint i = 0; i < 3; i++) s.Append(v[i]); }\n"
    "struct P { float4 p : P; };\n"
    "struct F { float edge[3] : SV_TessFactor; float inside : SV_InsideTessFactor; };\n"
    "P vs_patch(uint id : SV_VertexID) { P p = { place(id) }; return p; }\n"
    "F factors(InputPatch<P, 3> p) { F f; f.edge[0] = f.edge[1] = f.edge[2] = f.inside = 1; return f; }\n"
    "[domain(\"tri\")][partitioning(\"integer\")][outputtopology(\"triangle_cw\")][outputcontrolpoints(3)][patchconstantfunc(\"factors\")]\n"
    "P hs_pass(InputPatch<P, 3> p, uint i : SV_OutputControlPointID) { return p[i]; }\n"
    "[domain(\"tri\")] A4 ds_a4(F f, float3 at : SV_DomainLocation, const OutputPatch<P, 3> p) {\n"
    "  A4 v = { p[0].p * at.x + p[1].p * at.y + p[2].p * at.z, 0.25, 0.5, 0.75, 1 }; return v; }\n"
    /* vertices */
    "A4 vs_reads(uint id : SV_VertexID, float4 p : POSITION, uint2 q : TEXCOORD) { A4 v = { place(id), p.xyz + float3(0.25, 0.5, 0.75) + q.x, 1 }; return v; }\n"
    "P vs_patch_reads(uint id : SV_VertexID, float4 p : POSITION) { P o = { place(id) + float4(p.xyz, 0) }; return o; }\n"
    /* outputs */
    "float4 ps_float() : SV_Target { return float4(0.6, 0.2, 1, 1); }\n"
    "uint4 ps_uint() : SV_Target { return asuint(float4(0.6, 0.2, 1, 1)); }\n"
    "int4 ps_int() : SV_Target { return int4(-5, 6, 7, 8); }\n"
    "uint4 ps_nine() : SV_Target { return 9; }\n"
    "struct Two { float4 a : SV_Target0; uint4 b : SV_Target1; };\n"
    "Two ps_two() { Two t = { 0.6, 0.2, 1, 1, 9, 9, 9, 9 }; return t; }\n"
    /* refused: nothing writes the clip distance */
    "float4 ps_green() : SV_Target { return float4(0, 1, 0, 1); }\n"
    "float4 ps_refused(float4 at : SV_Position, float d : SV_ClipDistance0) : SV_Target { return float4(1, d, 0, 1); }\n"
    /* borders */
    "Texture2D t : register(t0); SamplerState s : register(s0);\n"
    "float4 ps_outside() : SV_Target { return t.SampleLevel(s, float2(5, 5), 0); }\n"
    /* stream */
    "cbuffer c : register(b0) { float4 value; };\n"
    "struct O { float4 at : SV_Position; float4 v : VALUE; };\n"
    "O vs_out(uint id : SV_VertexID) { O o = { place(id), value + id }; return o; }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static int wrong;

static void check(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) return;
    fprintf(stderr, "%s failed: 0x%08lx\n", what, (unsigned long)hr);
    exit(2);
}

static void said(const char *what, BOOL right, const char *detail)
{
    printf("%-72s %s%s%s\n", what, right ? "right" : "WRONG", right ? "" : ": ", right ? "" : detail);
    wrong |= !right;
}

static ID3DBlob *compile(const char *entry, const char *profile)
{
    ID3DBlob *code = NULL, *errors = NULL;
    HRESULT hr = D3DCompile(source, sizeof(source) - 1, NULL, NULL, NULL, entry, profile, 0, 0, &code, &errors);
    if (FAILED(hr) && errors) fprintf(stderr, "%s: %s", entry, (char *)ID3D10Blob_GetBufferPointer(errors));
    check(hr, "D3DCompile");
    return code;
}

/* The compiler has no EvaluateAttributeAtCentroid. It has the operands of a mov, so
 * the first mov from an input becomes one. */
static void evaluate(ID3DBlob *code)
{
    const unsigned int mov = 54, eval_centroid = 205, input = 1;
    BYTE *dxbc = ID3D10Blob_GetBufferPointer(code);
    const DWORD *offsets = (DWORD *)(dxbc + 32);
    for (DWORD i = 0; i < ((DWORD *)dxbc)[7]; i++)
    {
        DWORD *chunk = (DWORD *)(dxbc + offsets[i]), *at = chunk + 4;
        if (memcmp(chunk, "SHEX", 4) && memcmp(chunk, "SHDR", 4)) continue;
        for (; at < chunk + 2 + chunk[1] / 4; at += at[0] >> 24 & 127)
        {
            if ((at[0] & 2047) != mov || (at[3] >> 12 & 255) != input) continue;
            at[0] = (at[0] & ~2047u) | eval_centroid;
            return;
        }
    }
    check(E_FAIL, "no mov from an input");
}

/* "@name" is the shader with its first input evaluated at the pixel's centroid. */
static void *shader(const char *entry, const char *profile)
{
    static struct { const char *entry; void *shader; } made[64];
    ID3DBlob *code;
    void *result = NULL;
    HRESULT hr = E_FAIL;
    int i;

    if (!entry) return NULL;
    for (i = 0; made[i].entry; i++) if (!strcmp(made[i].entry, entry)) return made[i].shader;
    code = compile(entry + (entry[0] == '@'), profile);
    if (entry[0] == '@') evaluate(code);
#define MAKE(kind) ID3D11Device_Create##kind##Shader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, (void *)&result)
    switch (profile[0])
    {
    case 'v': hr = MAKE(Vertex); break;
    case 'p': hr = MAKE(Pixel); break;
    case 'g': hr = MAKE(Geometry); break;
    case 'h': hr = MAKE(Hull); break;
    case 'd': hr = MAKE(Domain); break;
    }
    check(hr, entry);
    ID3D10Blob_Release(code);
    made[i].entry = entry;
    return made[i].shader = result;
}

static void set_shaders(const char *vs, const char *hs, const char *ds, const char *gs, const char *ps)
{
    ID3D11DeviceContext_VSSetShader(context, shader(vs, "vs_5_0"), NULL, 0);
    ID3D11DeviceContext_HSSetShader(context, shader(hs, "hs_5_0"), NULL, 0);
    ID3D11DeviceContext_DSSetShader(context, shader(ds, "ds_5_0"), NULL, 0);
    ID3D11DeviceContext_GSSetShader(context, shader(gs, "gs_5_0"), NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, shader(ps, "ps_5_0"), NULL, 0);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, hs ? D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

static ID3D11Texture2D *picture(DXGI_FORMAT format, ID3D11RenderTargetView **view)
{
    D3D11_TEXTURE2D_DESC desc = { SIDE, SIDE, 1, 1, format, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    ID3D11Texture2D *texture;
    static const float clear[4];
    check(ID3D11Device_CreateTexture2D(device, &desc, NULL, &texture), "the picture");
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)texture, NULL, view), "its view");
    ID3D11DeviceContext_ClearRenderTargetView(context, *view, clear);
    return texture;
}

static void set_picture(ID3D11RenderTargetView *const *views, UINT count)
{
    D3D11_VIEWPORT viewport = { 0, 0, SIDE, SIDE, 0, 1 };
    ID3D11DeviceContext_OMSetRenderTargets(context, count, views, NULL);
    ID3D11DeviceContext_RSSetViewports(context, 1, &viewport);
}

/* A pixel of a picture, its bytes as they are. */
static void read_pixel(ID3D11Texture2D *texture, UINT x, void *bytes, UINT size)
{
    D3D11_MAPPED_SUBRESOURCE map;
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D *copy;
    ID3D11Texture2D_GetDesc(texture, &desc);
    desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check(ID3D11Device_CreateTexture2D(device, &desc, NULL, &copy), "a copy to read");
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy, (ID3D11Resource *)texture);
    check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map), "Map");
    memcpy(bytes, (char *)map.pData + map.RowPitch * (SIDE / 2) + x * size, size);
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)copy, 0);
    ID3D11Texture2D_Release(copy);
}

/* What is drawn with the shaders that are set comes out as this colour. A number
 * below 0 is one that nothing is promised about. */
static void draws(const char *what, float r, float g, float b)
{
    const float wanted[4] = { r, g, b, 1 };
    ID3D11RenderTargetView *view;
    ID3D11Texture2D *texture = picture(DXGI_FORMAT_R32G32B32A32_FLOAT, &view);
    char detail[200];
    BOOL right = TRUE;
    float is[4];

    set_picture(&view, 1);
    ID3D11DeviceContext_Draw(context, 3, 0);
    read_pixel(texture, SIDE / 2, is, sizeof(is));
    for (int i = 0; i < 4; i++) if (wanted[i] >= 0 && !(fabsf(is[i] - wanted[i]) < 0.001f)) right = FALSE;
    sprintf(detail, is[3] == 0 ? "nothing was drawn" : "%g %g %g %g", is[0], is[1], is[2], is[3]);
    said(what, right, detail);
    ID3D11RenderTargetView_Release(view);
    ID3D11Texture2D_Release(texture);
}

/* textures */

static BYTE starting[1 << 16];

/* A texture of 4-byte pixels (or of 8-byte blocks, 4 pixels each way) made with
 * data whose rows and slices lie as far apart as the pitches say. */
static void one_texture(const char *what, int dimension, UINT width, UINT height, UINT depth, BOOL blocks, D3D11_USAGE usage, UINT pitch, UINT slice)
{
    UINT row = blocks ? (width + 3) / 4 * 8 : width * 4, rows = blocks ? (height + 3) / 4 : height;
    UINT row_step = rows > 1 ? pitch : row, slice_step = depth > 1 ? slice : row_step * rows;
    DXGI_FORMAT format = blocks ? DXGI_FORMAT_BC1_UNORM : DXGI_FORMAT_R8G8B8A8_UINT;
    UINT bind = usage == D3D11_USAGE_STAGING ? 0 : D3D11_BIND_SHADER_RESOURCE;
    UINT access = usage == D3D11_USAGE_DYNAMIC ? D3D11_CPU_ACCESS_WRITE : usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0;
    static const char *usages[] = { "default", "immutable", "dynamic", "staging" };
    D3D11_SUBRESOURCE_DATA data = { starting, pitch, slice };
    ID3D11Resource *texture = NULL, *copy = NULL;
    D3D11_MAPPED_SUBRESOURCE map;
    static BYTE made;
    char name[160], detail[100];
    UINT bad = 0;
    HRESULT hr;

    /* its own data: a new texture often gets the memory of the one before it */
    made += 37;
    for (UINT i = 0; i < sizeof(starting); i++) starting[i] = made + i * 7 + i / 256;

#define TEXTURE(result, first, its_usage, its_bind, its_access) \
    if (dimension == 1) \
    { \
        D3D11_TEXTURE1D_DESC desc = { width, 1, 1, format, its_usage, its_bind, its_access }; \
        hr = ID3D11Device_CreateTexture1D(device, &desc, first, (ID3D11Texture1D **)&result); \
    } \
    else if (dimension == 2) \
    { \
        D3D11_TEXTURE2D_DESC desc = { width, height, 1, 1, format, { 1, 0 }, its_usage, its_bind, its_access }; \
        hr = ID3D11Device_CreateTexture2D(device, &desc, first, (ID3D11Texture2D **)&result); \
    } \
    else \
    { \
        D3D11_TEXTURE3D_DESC desc = { width, height, depth, 1, format, its_usage, its_bind, its_access }; \
        hr = ID3D11Device_CreateTexture3D(device, &desc, first, (ID3D11Texture3D **)&result); \
    }

    sprintf(name, "%s, %s, pitch %u%s", what, usages[usage], pitch, dimension == 3 ? slice ? ", slice pitch given" : ", slice pitch 0" : "");
    TEXTURE(texture, &data, usage, bind, access)
    if (FAILED(hr)) { sprintf(detail, "not made, 0x%08lx", (unsigned long)hr); said(name, FALSE, detail); return; }
    TEXTURE(copy, NULL, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ)
    check(hr, "a copy to read");
    ID3D11DeviceContext_CopyResource(context, copy, texture);
    check(ID3D11DeviceContext_Map(context, copy, 0, D3D11_MAP_READ, 0, &map), "Map");
    for (UINT z = 0; z < depth; z++)
        for (UINT y = 0; y < rows; y++)
            for (UINT x = 0; x < row; x++)
                bad += ((BYTE *)map.pData)[z * map.DepthPitch + y * map.RowPitch + x] != starting[z * slice_step + y * row_step + x];
    ID3D11DeviceContext_Unmap(context, copy, 0);
    sprintf(detail, "%u of %u bytes", bad, row * rows * depth);
    said(name, !bad, detail);
    ID3D11Resource_Release(copy);
    ID3D11Resource_Release(texture);
}

static void textures(void)
{
    for (D3D11_USAGE usage = D3D11_USAGE_DEFAULT; usage <= D3D11_USAGE_STAGING; usage++)
    {
        BOOL dynamic = usage == D3D11_USAGE_DYNAMIC;
        one_texture("1D, 256", 1, 256, 1, 1, FALSE, usage, 0, 0);
        one_texture("1D, 256", 1, 256, 1, 1, FALSE, usage, 4, 0);
        one_texture("2D, 256 x 1", 2, 256, 1, 1, FALSE, usage, 0, 0);
        one_texture("2D, 256 x 1", 2, 256, 1, 1, FALSE, usage, 4, 0);
        one_texture("2D, 60 x 16", 2, 60, 16, 1, FALSE, usage, 240, 0);
        one_texture("2D, 60 x 16", 2, 60, 16, 1, FALSE, usage, 400, 0);
        one_texture("2D, blocks, 64 x 4", 2, 64, 4, 1, TRUE, usage, 0, 0);
        one_texture("2D, blocks, 64 x 16", 2, 64, 16, 1, TRUE, usage, 200, 0);
        if (dynamic) continue;
        one_texture("3D, 60 x 16 x 1", 3, 60, 16, 1, FALSE, usage, 240, 0);
        one_texture("3D, 60 x 16 x 4", 3, 60, 16, 4, FALSE, usage, 256, 5000);
    }
}

/* inputs, vertices */

static void inputs(void)
{
    set_shaders("vs_a4", NULL, NULL, NULL, "ps_a4");
    draws("a pixel shader that reads what is written", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_a3", NULL, NULL, NULL, "ps_a4");
    draws("three of the four numbers it reads are written", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_a4", NULL, NULL, NULL, "ps_ab");
    draws("one of its two inputs is not written", 0.25f, 0.5f, 0);
    set_shaders("vs_a4", NULL, NULL, NULL, "ps_alone");
    draws("its only input is not written (the position has its register)", 0, 0, 0);
    set_shaders("vs_a2", NULL, NULL, NULL, "ps_packed");
    draws("two inputs in one register, the second not written", 0.25f, 0.5f, 0);
    set_shaders("vs_au", NULL, NULL, NULL, "ps_a4");
    draws("written as uint, read as float", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_a4", NULL, NULL, NULL, "ps_au");
    draws("written as float, read as uint", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_ai", NULL, NULL, NULL, "ps_au");
    draws("written as int, read as uint", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_au", NULL, NULL, NULL, "ps_ai");
    draws("written as uint, read as int", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_a4", NULL, NULL, NULL, "ps_both");
    draws("one input written as another type, one not written", 0.25f, 0.5f, 0);
    set_shaders("vs_a4", NULL, NULL, NULL, "@ps_a4");
    draws("evaluated at the centroid: what is written", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_a4", NULL, NULL, NULL, "@ps_alone");
    draws("evaluated at the centroid: it is not written", 0, 0, 0);
    set_shaders("vs_au", NULL, NULL, NULL, "@ps_a4");
    draws("evaluated at the centroid: written as uint", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_a4", NULL, NULL, "gs_a4", "ps_a4");
    draws("after a geometry shader: what is written", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_a4", NULL, NULL, "gs_a4", "ps_ab");
    draws("after a geometry shader: one input is not written", 0.25f, 0.5f, 0);
    set_shaders("vs_a4", NULL, NULL, "gs_a4", "ps_both");
    draws("after a geometry shader: another type, and one not written", 0.25f, 0.5f, 0);
    set_shaders("vs_patch", "hs_pass", "ds_a4", NULL, "ps_a4");
    draws("after tessellation: what is written", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_patch", "hs_pass", "ds_a4", NULL, "ps_ab");
    draws("after tessellation: one input is not written", 0.25f, 0.5f, 0);
    set_shaders("vs_patch", "hs_pass", "ds_a4", NULL, "ps_both");
    draws("after tessellation: another type, and one not written", 0.25f, 0.5f, 0);
}

static void vertices(void)
{
    ID3D11DeviceContext_IASetInputLayout(context, NULL);
    set_shaders("vs_reads", NULL, NULL, NULL, "ps_a4");
    draws("vertex inputs and no input layout", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_reads", NULL, NULL, "gs_a4", "ps_a4");
    draws("the same, with a geometry shader", 0.25f, 0.5f, 0.75f);
    set_shaders("vs_patch_reads", "hs_pass", "ds_a4", NULL, "ps_a4");
    draws("the same, with tessellation", 0.25f, 0.5f, 0.75f);
}

/* outputs */

static void one_output(const char *what, const char *ps, DXGI_FORMAT format, BOOL blend, const void *wanted, UINT size)
{
    ID3D11RenderTargetView *view;
    ID3D11Texture2D *texture = picture(format, &view);
    ID3D11BlendState *state = NULL;
    unsigned int is[4] = { 0 };
    char detail[100];

    if (blend)
    {
        D3D11_BLEND_DESC desc = { .RenderTarget = { { TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
                                                      D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, 15 } } };
        check(ID3D11Device_CreateBlendState(device, &desc, &state), "a blend state");
    }
    ID3D11DeviceContext_OMSetBlendState(context, state, NULL, ~0u);
    set_shaders("vs_all", NULL, NULL, NULL, ps);
    set_picture(&view, 1);
    ID3D11DeviceContext_Draw(context, 3, 0);
    read_pixel(texture, SIDE / 2, is, size);
    sprintf(detail, "%08x %08x %08x %08x", is[0], is[1], is[2], is[3]);
    said(what, !memcmp(is, wanted, size), detail);
    ID3D11DeviceContext_OMSetBlendState(context, NULL, NULL, ~0u);
    if (state) ID3D11BlendState_Release(state);
    ID3D11RenderTargetView_Release(view);
    ID3D11Texture2D_Release(texture);
}

static void outputs(void)
{
    static const float colour[4] = { 0.6f, 0.2f, 1, 1 };
    static const int five[4] = { -5, 6, 7, 8 };
    static const unsigned int nine[4] = { 9, 9, 9, 9 };
    ID3D11RenderTargetView *views[2];
    ID3D11Texture2D *textures[2];
    unsigned int first[4], second[4];
    char detail[100];

    one_output("float into R32G32B32A32_FLOAT", "ps_float", DXGI_FORMAT_R32G32B32A32_FLOAT, FALSE, colour, 16);
    one_output("float into R32G32B32A32_UINT", "ps_float", DXGI_FORMAT_R32G32B32A32_UINT, FALSE, colour, 16);
    one_output("float into R8_UINT (too large a number: the largest)", "ps_float", DXGI_FORMAT_R8_UINT, FALSE, "\xff", 1);
    one_output("uint into R8G8B8A8_UNORM", "ps_uint", DXGI_FORMAT_R8G8B8A8_UNORM, FALSE, "\x99\x33\xff\xff", 4);
    one_output("uint into R32G32B32A32_FLOAT", "ps_uint", DXGI_FORMAT_R32G32B32A32_FLOAT, FALSE, colour, 16);
    one_output("int into R32G32B32A32_UINT", "ps_int", DXGI_FORMAT_R32G32B32A32_UINT, FALSE, five, 16);
    one_output("uint into R32G32B32A32_SINT", "ps_uint", DXGI_FORMAT_R32G32B32A32_SINT, FALSE, colour, 16);
    one_output("uint into R32G32B32A32_UINT with blending on (it has none)", "ps_nine", DXGI_FORMAT_R32G32B32A32_UINT, TRUE, nine, 16);

    textures[0] = picture(DXGI_FORMAT_R32G32B32A32_UINT, &views[0]);
    textures[1] = picture(DXGI_FORMAT_R32G32B32A32_UINT, &views[1]);
    set_shaders("vs_all", NULL, NULL, NULL, "ps_two");
    set_picture(views, 2);
    ID3D11DeviceContext_Draw(context, 3, 0);
    read_pixel(textures[0], SIDE / 2, first, 16);
    read_pixel(textures[1], SIDE / 2, second, 16);
    sprintf(detail, "%08x and %u", first[0], second[0]);
    said("two targets, one of them of another type", !memcmp(first, colour, 16) && !memcmp(second, nine, 16), detail);
    for (int i = 0; i < 2; i++) { ID3D11RenderTargetView_Release(views[i]); ID3D11Texture2D_Release(textures[i]); }
}

/* refused */

static void strip(int third)
{
    D3D11_VIEWPORT viewport = { third * 5, 0, 5, SIDE, 0, 1 };
    ID3D11DeviceContext_RSSetViewports(context, 1, &viewport);
}

static void refused(void)
{
    static const struct { const char *what, *shaders[3]; } orders[] =
    {
        { "the second of three draws has no pipeline", { "ps_green", "ps_refused", "ps_green" } },
        { "the first and last of three draws have no pipeline", { "ps_refused", "ps_green", "ps_refused" } },
        { "the second of three draws has no vertex shader", { "ps_green", NULL, "ps_green" } },
        { "the first and last of three draws have no vertex shader", { NULL, "ps_green", NULL } },
    };
    for (int order = 0; order < ARRAYSIZE(orders); order++)
    {
        ID3D11RenderTargetView *view;
        ID3D11Texture2D *texture = picture(DXGI_FORMAT_R8G8B8A8_UNORM, &view);
        unsigned int is[3], right = 0;
        char detail[100];
        set_picture(&view, 1);
        for (int i = 0; i < 3; i++)
        {
            strip(i);
            set_shaders(orders[order].shaders[i] ? "vs_all" : NULL, NULL, NULL, NULL, orders[order].shaders[i] ? orders[order].shaders[i] : "ps_green");
            ID3D11DeviceContext_Draw(context, 3, 0);
        }
        for (int i = 0; i < 3; i++)
        {
            read_pixel(texture, i * 5 + 2, &is[i], 4);
            right += is[i] == (orders[order].shaders[i] && orders[order].shaders[i][3] == 'g' ? 0xff00ff00 : 0);
        }
        sprintf(detail, "%08x %08x %08x", is[0], is[1], is[2]);
        said(orders[order].what, right == 3, detail);
        ID3D11RenderTargetView_Release(view);
        ID3D11Texture2D_Release(texture);
    }
}

/* borders */

static void borders(void)
{
    static const struct { float is[4], wanted[4]; } colours[] =
    {
        { { 0, 0, 0, 0 }, { 0, 0, 0, 0 } }, { { 0, 0, 0, 1 }, { 0, 0, 0, 1 } }, { { 1, 1, 1, 1 }, { 1, 1, 1, 1 } },
        { { 1, 1, 1, 0 }, { 1, 1, 1, 1 } }, { { 1, 0, 0, 0 }, { 1, 1, 1, 1 } }, { { 32, 32, 32, 32 }, { 1, 1, 1, 1 } },
        { { 0.5f, 0.5f, 0.5f, 0 }, { 0, 0, 0, 0 } }, { { 0.2f, 0.2f, 0.2f, 1 }, { 0, 0, 0, 1 } },
        { { -3.4e38f, 0, 0, 0 }, { 0, 0, 0, 0 } }, { { 0.5f, 0.5f, 0.5f, 1 }, { 1, 1, 1, 1 } },
    };
    static const unsigned int grey[4] = { 0x80808080, 0x80808080, 0x80808080, 0x80808080 };
    D3D11_TEXTURE2D_DESC desc = { 2, 2, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
    D3D11_SUBRESOURCE_DATA data = { grey, 8 };
    ID3D11ShaderResourceView *seen;
    ID3D11Texture2D *texture;

    check(ID3D11Device_CreateTexture2D(device, &desc, &data, &texture), "a grey texture");
    check(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)texture, NULL, &seen), "its view");
    ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, &seen);
    for (int i = 0; i < ARRAYSIZE(colours); i++)
    {
        const float *c = colours[i].is, *w = colours[i].wanted;
        D3D11_SAMPLER_DESC sampler = { D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_BORDER, D3D11_TEXTURE_ADDRESS_BORDER,
                                       D3D11_TEXTURE_ADDRESS_BORDER, 0, 1, D3D11_COMPARISON_NEVER, { c[0], c[1], c[2], c[3] }, 0, 0 };
        ID3D11RenderTargetView *view;
        ID3D11Texture2D *result = picture(DXGI_FORMAT_R32G32B32A32_FLOAT, &view);
        ID3D11SamplerState *state;
        char name[120], detail[100];
        float is[4];
        check(ID3D11Device_CreateSamplerState(device, &sampler, &state), "a sampler");
        ID3D11DeviceContext_PSSetSamplers(context, 0, 1, &state);
        set_shaders("vs_all", NULL, NULL, NULL, "ps_outside");
        set_picture(&view, 1);
        ID3D11DeviceContext_Draw(context, 3, 0);
        read_pixel(result, SIDE / 2, is, sizeof(is));
        sprintf(name, "border %g %g %g %g", c[0], c[1], c[2], c[3]);
        sprintf(detail, "%g %g %g %g", is[0], is[1], is[2], is[3]);
        said(name, !memcmp(is, w, sizeof(is)), detail);
        ID3D11SamplerState_Release(state);
        ID3D11RenderTargetView_Release(view);
        ID3D11Texture2D_Release(result);
    }
    ID3D11ShaderResourceView_Release(seen);
    ID3D11Texture2D_Release(texture);
}

/* stream */

static void stream(void)
{
    static const D3D11_SO_DECLARATION_ENTRY entry = { 0, "VALUE", 0, 0, 4, 0 };
    D3D11_BUFFER_DESC desc = { 48, D3D11_USAGE_DEFAULT, D3D11_BIND_STREAM_OUTPUT }, constants = { 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
    D3D11_BUFFER_DESC readable = { 48, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
    ID3D11Buffer *target[2], *copy, *value[2];
    ID3D11RenderTargetView *view;
    ID3D11Texture2D *texture = picture(DXGI_FORMAT_R32G32B32A32_FLOAT, &view);
    ID3DBlob *code = compile("vs_out", "vs_5_0");
    ID3D11GeometryShader *out;
    UINT stride = 16, offset = 0;
    char detail[200] = "";
    BOOL right = TRUE;

    check(ID3D11Device_CreateGeometryShaderWithStreamOutput(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code),
          &entry, 1, &stride, 1, D3D11_SO_NO_RASTERIZED_STREAM, NULL, &out), "stream output");
    check(ID3D11Device_CreateBuffer(device, &readable, NULL, &copy), "a buffer to read");
    for (int i = 0; i < 2; i++)
    {
        const float numbers[4] = { 10 + i * 10, 11 + i * 10, 12 + i * 10, 13 + i * 10 };
        D3D11_SUBRESOURCE_DATA data = { numbers };
        check(ID3D11Device_CreateBuffer(device, &desc, NULL, &target[i]), "a stream output buffer");
        check(ID3D11Device_CreateBuffer(device, &constants, &data, &value[i]), "a constant buffer");
    }
    set_picture(&view, 1);
    for (int i = 0; i < 2; i++)
    {
        ID3D11DeviceContext_SOSetTargets(context, 1, &target[i], &offset);
        if (i) /* a draw of another kind, with the second target already set */
        {
            set_shaders("vs_a4", NULL, NULL, "gs_a4", "ps_a4");
            ID3D11DeviceContext_Draw(context, 3, 0);
        }
        set_shaders("vs_out", NULL, NULL, NULL, NULL);
        ID3D11DeviceContext_GSSetShader(context, out, NULL, 0);
        ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 1, &value[i]);
        ID3D11DeviceContext_Draw(context, 3, 0);
    }
    ID3D11DeviceContext_SOSetTargets(context, 0, NULL, NULL);
    for (int i = 0; i < 2; i++)
    {
        D3D11_MAPPED_SUBRESOURCE map;
        ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy, (ID3D11Resource *)target[i]);
        check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map), "Map");
        for (int n = 0; n < 12; n++) if (((float *)map.pData)[n] != 10 + i * 10 + n % 4 + n / 4) right = FALSE;
        sprintf(detail + strlen(detail), "%s%g %g %g %g", i ? ", then " : "", ((float *)map.pData)[0], ((float *)map.pData)[1], ((float *)map.pData)[4], ((float *)map.pData)[8]);
        ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)copy, 0);
    }
    said("two buffers, with a geometry shader's draw between", right, detail);
    ID3D10Blob_Release(code);
    ID3D11GeometryShader_Release(out);
    ID3D11RenderTargetView_Release(view);
    ID3D11Texture2D_Release(texture);
}

/* presents */

static void presents(void)
{
    const WNDCLASSW window_class = { 0, DefWindowProcW, 0, 0, NULL, NULL, NULL, NULL, NULL, L"loose" };
    DXGI_SWAP_CHAIN_DESC desc = { { 0, 0, { 0, 0 }, DXGI_FORMAT_R8G8B8A8_UNORM }, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, NULL, TRUE, DXGI_SWAP_EFFECT_FLIP_DISCARD };
    static const struct { const char *what; int size; } windows[] =
    {
        { "100 frames in a window of 0 by 0, then a draw", 0 },
        { "100 frames in it at 64 by 64, then a draw", 64 },
        { "100 frames in it at 0 by 0 again, then a draw", 0 },
    };
    IDXGISwapChain *chain;
    IDXGIFactory *factory;
    IDXGIAdapter *adapter;
    IDXGIDevice *dxgi;

    RegisterClassW(&window_class);
    desc.OutputWindow = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"loose", L"", WS_POPUP, 40, 60, 0, 0, NULL, NULL, NULL, NULL);
    ShowWindow(desc.OutputWindow, SW_SHOWNOACTIVATE);
    check(ID3D11Device_QueryInterface(device, &IID_IDXGIDevice, (void **)&dxgi), "the DXGI device");
    check(IDXGIDevice_GetAdapter(dxgi, &adapter), "its adapter");
    check(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory, (void **)&factory), "its factory");
    check(IDXGIFactory_CreateSwapChain(factory, (IUnknown *)device, &desc, &chain), "a swap chain for a window without a size");
    for (int i = 0; i < ARRAYSIZE(windows); i++)
    {
        static const float grey[4] = { 0.5f, 0.5f, 0.5f, 1 };
        ID3D11RenderTargetView *view;
        ID3D11Texture2D *back;
        SetWindowPos(desc.OutputWindow, NULL, 0, 0, windows[i].size, windows[i].size, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
        if (i) check(IDXGISwapChain_ResizeBuffers(chain, 0, 0, 0, DXGI_FORMAT_UNKNOWN, 0), "ResizeBuffers to the window's size");
        check(IDXGISwapChain_GetBuffer(chain, 0, &IID_ID3D11Texture2D, (void **)&back), "the back buffer");
        check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)back, NULL, &view), "its view");
        for (int frame = 0; frame < 100; frame++)
        {
            MSG msg;
            while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
            ID3D11DeviceContext_ClearRenderTargetView(context, view, grey);
            check(IDXGISwapChain_Present(chain, 0, 0), "Present");
        }
        set_shaders("vs_all", NULL, NULL, NULL, "ps_green");
        draws(windows[i].what, 0, 1, 0);
        ID3D11RenderTargetView_Release(view);
        ID3D11Texture2D_Release(back);
    }
    IDXGISwapChain_Release(chain);
    DestroyWindow(desc.OutputWindow);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } parts[] =
    {
        { "textures", textures }, { "inputs", inputs }, { "vertices", vertices }, { "outputs", outputs },
        { "refused", refused }, { "borders", borders }, { "stream", stream }, { "presents", presents },
    };
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;

    setvbuf(stdout, NULL, _IONBF, 0);
    check(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context), "D3D11CreateDevice");
    for (int i = 0; i < ARRAYSIZE(parts); i++)
    {
        BOOL wanted = argc < 2;
        for (int j = 1; j < argc; j++) wanted |= !strcmp(argv[j], parts[i].name);
        if (!wanted) continue;
        printf("%s\n", parts[i].name);
        parts[i].run();
    }
    return wrong;
}
