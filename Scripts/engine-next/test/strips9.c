/* Does a strip of triangles stay inside its render pass?
 *
 * Direct3D 9 has no restart index: in a strip, 0xFFFF is a vertex like any
 * other. Metal always restarts a strip at the highest index. A Vulkan driver on
 * Metal that is told "restart off" therefore rewrites the indices of the draw
 * with a compute pass first, and Metal has to end the render pass for that. A
 * game that draws its world as strips then loads and stores the whole picture
 * once for every draw. Metal has no fans either, so a fan is rewritten always.
 *
 * Each scene draws the same quads, one draw each, in another way. Every scene
 * gives the same picture, whichever engine draws it.
 *
 *   strips9.exe [seconds] [draws per frame] [width] [height] [one scene's name]
 *
 * One line per scene, tab separated: its name, draws per frame, frames, frames
 * per second, and a checksum of the picture. */

#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { COLUMNS = 40, ROWS = 25, FAR_VERTICES = 65536 };

static const char shader[] =
    "float4 place : register(c0); float4 colour : register(c1);\n"
    "struct V { float4 p : POSITION; float4 c : COLOR0; };\n"
    "V vs(float3 p : POSITION) { V o; o.p = float4(p.xy * place.zw + place.xy, 0.5, 1); o.c = colour; return o; }\n"
    "float4 ps(V v) : COLOR { return v.c; }\n";

struct vertex { float p[3]; };

/* A quad as a strip, and going round as a fan. */
static const struct vertex as_strip[4] = { { { 0, 0 } }, { { 1, 0 } }, { { 0, 1 } }, { { 1, 1 } } };
static const struct vertex as_fan[4] = { { { 0, 0 } }, { { 1, 0 } }, { { 1, 1 } }, { { 0, 1 } } };
static const WORD in_order[4] = { 0, 1, 2, 3 };

static IDirect3DDevice9 *device;
static IDirect3DVertexBuffer9 *strip_vertices, *fan_vertices, *far_vertices;
static IDirect3DIndexBuffer9 *list_indices, *strip_indices, *wide_indices, *far_indices;
static int width = 2560, height = 1440;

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

static ID3DBlob *compile(const char *entry, const char *profile)
{
    ID3DBlob *code = NULL, *errors = NULL;
    HRESULT hr = D3DCompile(shader, sizeof(shader) - 1, NULL, NULL, NULL, entry, profile, 0, 0, &code, &errors);
    if (errors && FAILED(hr)) fprintf(stderr, "%s", (char *)ID3D10Blob_GetBufferPointer(errors));
    check(hr, "D3DCompile");
    return code;
}

static void *vertex_buffer(IDirect3DVertexBuffer9 **buffer, UINT count)
{
    void *data;
    check(IDirect3DDevice9_CreateVertexBuffer(device, count * sizeof(struct vertex), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, buffer, NULL), "CreateVertexBuffer");
    check(IDirect3DVertexBuffer9_Lock(*buffer, 0, 0, &data, 0), "Lock");
    memset(data, 0, count * sizeof(struct vertex));
    return data;
}

static void *index_buffer(IDirect3DIndexBuffer9 **buffer, UINT count, D3DFORMAT format)
{
    void *data;
    check(IDirect3DDevice9_CreateIndexBuffer(device, count * (format == D3DFMT_INDEX16 ? 2 : 4), D3DUSAGE_WRITEONLY, format, D3DPOOL_MANAGED, buffer, NULL), "CreateIndexBuffer");
    check(IDirect3DIndexBuffer9_Lock(*buffer, 0, 0, &data, 0), "Lock");
    return data;
}

static void use(IDirect3DVertexBuffer9 *vertices, IDirect3DIndexBuffer9 *indices)
{
    IDirect3DDevice9_SetStreamSource(device, 0, vertices, 0, sizeof(struct vertex));
    IDirect3DDevice9_SetIndices(device, indices);
}

static void lists(int i)
{
    use(strip_vertices, list_indices);
    IDirect3DDevice9_DrawIndexedPrimitive(device, D3DPT_TRIANGLELIST, 0, 0, 4, 0, 2);
}
static void strips(int i)
{
    use(strip_vertices, strip_indices);
    IDirect3DDevice9_DrawIndexedPrimitive(device, D3DPT_TRIANGLESTRIP, 0, 0, 4, 0, 2);
}
static void wide_strips(int i)
{
    use(strip_vertices, wide_indices);
    IDirect3DDevice9_DrawIndexedPrimitive(device, D3DPT_TRIANGLESTRIP, 0, 0, 4, 0, 2);
}
/* The quad's last corner is vertex 0xFFFF: here that index has to stay a vertex. */
static void far_strips(int i)
{
    use(far_vertices, far_indices);
    IDirect3DDevice9_DrawIndexedPrimitive(device, D3DPT_TRIANGLESTRIP, 0, FAR_VERTICES - 4, 4, 0, 2);
}
static void handed_strips(int i)
{
    IDirect3DDevice9_DrawIndexedPrimitiveUP(device, D3DPT_TRIANGLESTRIP, 0, 4, 2, in_order, D3DFMT_INDEX16, as_strip, sizeof(struct vertex));
}
static void plain_strips(int i)
{
    use(strip_vertices, NULL);
    IDirect3DDevice9_DrawPrimitive(device, D3DPT_TRIANGLESTRIP, 0, 2);
}
static void in_turns(int i)
{
    if (i & 1) strips(i); else lists(i);
}
static void fans(int i)
{
    use(fan_vertices, NULL);
    IDirect3DDevice9_DrawPrimitive(device, D3DPT_TRIANGLEFAN, 0, 2);
}
static void indexed_fans(int i)
{
    use(fan_vertices, strip_indices);
    IDirect3DDevice9_DrawIndexedPrimitive(device, D3DPT_TRIANGLEFAN, 0, 0, 4, 0, 2);
}

static const struct { const char *name; void (*draw)(int); } scenes[] = {
    { "lists", lists }, { "strips", strips }, { "strips, 32-bit", wide_strips }, { "strips to 0xFFFF", far_strips },
    { "strips handed over", handed_strips }, { "strips, no indices", plain_strips }, { "lists and strips", in_turns },
    { "fans", fans }, { "fans, indexed", indexed_fans },
};

static void frame(int scene, int count)
{
    IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, D3DCOLOR_XRGB(16, 32, 48), 1, 0);
    IDirect3DDevice9_BeginScene(device);
    for (int i = 0; i < count; i++)
    {
        float c[2][4] = { { (i % COLUMNS) * 2.0f / COLUMNS - 1, (i / COLUMNS % ROWS) * 2.0f / ROWS - 1, 1.6f / COLUMNS, 1.6f / ROWS },
                          { (i * 7 & 63) / 64.0f, (i * 13 & 63) / 64.0f, (i * 29 & 63) / 64.0f, 1 } };
        IDirect3DDevice9_SetVertexShaderConstantF(device, 0, c[0], 2);
        scenes[scene].draw(i);
    }
    IDirect3DDevice9_EndScene(device);
}

int main(int argc, char **argv)
{
    double seconds = argc > 1 ? atof(argv[1]) : 2;
    int draws = argc > 2 ? atoi(argv[2]) : COLUMNS * ROWS;
    const char *only = argc > 5 ? argv[5] : NULL;
    WNDCLASSA wc = { .lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "strips9" };
    static const D3DVERTEXELEMENT9 elements[] = { { 0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0 }, D3DDECL_END() };
    static const WORD as_list[6] = { 0, 1, 2, 1, 3, 2 };
    D3DPRESENT_PARAMETERS pp = { 0 };
    IDirect3DVertexDeclaration9 *layout;
    IDirect3DVertexShader9 *vs;
    IDirect3DPixelShader9 *ps;
    IDirect3DSurface9 *target, *copy;
    IDirect3D9 *d3d;
    ID3DBlob *code;
    struct vertex *distant;
    WORD *words;

    if (argc > 3) width = atoi(argv[3]);
    if (argc > 4) height = atoi(argv[4]);
    pp.BackBufferWidth = width; pp.BackBufferHeight = height; pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD; pp.Windowed = TRUE; pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D24S8; pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;

    RegisterClassA(&wc);
    pp.hDeviceWindow = CreateWindowA("strips9", "Strips", WS_POPUP, 0, 0, width, height, NULL, NULL, wc.hInstance, NULL);
    if (!(d3d = Direct3DCreate9(D3D_SDK_VERSION))) { fprintf(stderr, "no Direct3D 9\n"); return 2; }
    check(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, pp.hDeviceWindow, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device), "CreateDevice");

    memcpy(vertex_buffer(&strip_vertices, 4), as_strip, sizeof(as_strip));
    IDirect3DVertexBuffer9_Unlock(strip_vertices);
    memcpy(vertex_buffer(&fan_vertices, 4), as_fan, sizeof(as_fan));
    IDirect3DVertexBuffer9_Unlock(fan_vertices);
    distant = vertex_buffer(&far_vertices, FAR_VERTICES);
    memcpy(distant + FAR_VERTICES - 4, as_strip, sizeof(as_strip));
    IDirect3DVertexBuffer9_Unlock(far_vertices);

    memcpy(index_buffer(&list_indices, 6, D3DFMT_INDEX16), as_list, sizeof(as_list));
    IDirect3DIndexBuffer9_Unlock(list_indices);
    memcpy(index_buffer(&strip_indices, 4, D3DFMT_INDEX16), in_order, sizeof(in_order));
    IDirect3DIndexBuffer9_Unlock(strip_indices);
    {
        DWORD *wide = index_buffer(&wide_indices, 4, D3DFMT_INDEX32);
        for (int k = 0; k < 4; k++) wide[k] = k;
        IDirect3DIndexBuffer9_Unlock(wide_indices);
    }
    words = index_buffer(&far_indices, 4, D3DFMT_INDEX16);
    for (int k = 0; k < 4; k++) words[k] = FAR_VERTICES - 4 + k;
    IDirect3DIndexBuffer9_Unlock(far_indices);

    code = compile("vs", "vs_3_0");
    check(IDirect3DDevice9_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), &vs), "CreateVertexShader");
    ID3D10Blob_Release(code);
    code = compile("ps", "ps_3_0");
    check(IDirect3DDevice9_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), &ps), "CreatePixelShader");
    ID3D10Blob_Release(code);
    check(IDirect3DDevice9_CreateVertexDeclaration(device, elements, &layout), "CreateVertexDeclaration");
    check(IDirect3DDevice9_SetVertexDeclaration(device, layout), "SetVertexDeclaration");
    IDirect3DDevice9_SetVertexShader(device, vs);
    IDirect3DDevice9_SetPixelShader(device, ps);
    IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE);
    check(IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &target), "GetBackBuffer");
    check(IDirect3DDevice9_CreateOffscreenPlainSurface(device, width, height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, NULL), "CreateOffscreenPlainSurface");

    for (int s = 0; s < ARRAYSIZE(scenes); s++)
    {
        double start, begin = 0, end;
        int frames = 0, warm = 0;
        unsigned sum = 2166136261u;
        D3DLOCKED_RECT lock;
        if (only && strcmp(only, scenes[s].name)) continue;

        /* the picture: every quad once */
        frame(s, COLUMNS * ROWS);
        check(IDirect3DDevice9_GetRenderTargetData(device, target, copy), "GetRenderTargetData");
        check(IDirect3DSurface9_LockRect(copy, &lock, NULL, D3DLOCK_READONLY), "LockRect");
        for (int y = 0; y < height; y++) for (int x = 0; x < width; x++)
            sum = (sum ^ (((DWORD *)((BYTE *)lock.pBits + y * lock.Pitch))[x] & 0xffffff)) * 16777619u;
        IDirect3DSurface9_UnlockRect(copy);

        start = now();
        for (;;)
        {
            MSG msg;
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
            /* the first half second makes the pipelines and is not counted */
            if (!warm && now() - start > 5e8) { warm = 1; begin = now(); frames = 0; }
            if (warm && now() - begin > seconds * 1e9) break;
            frame(s, draws);
            check(IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL), "Present");
            frames++;
        }
        end = now();
        printf("%s\t%d\t%d\t%.1f\t%08x\n", scenes[s].name, draws, frames, frames * 1e9 / (end - begin), sum);
        fflush(stdout);
    }
    return 0;
}
