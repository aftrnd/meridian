/* What does each kind of change between two Direct3D 9 draw calls cost?
 *
 * states.c for Direct3D 9: thousands of small triangles a frame in a hidden
 * window, in scenes that each change one more kind of thing before every draw,
 * and in one that mixes them as a large game of that time does. Those games set
 * their shaders' constants by number, their states one at a time, and write the
 * vertices of everything that moves into one large buffer piece by piece.
 *
 *   states9.exe [seconds per scene] [draws per frame] [one scene's name]
 *
 * One line per scene, tab separated:
 *   its name, draws per frame, frames, ns a draw on this thread (the middle
 *   frame), ns a draw of the whole process's CPU, frames per second, and a
 *   checksum of the picture: the same from every engine that draws it right */

#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 640, HEIGHT = 360, OBJECTS = 512, TEXTURES = 256, SHADERS = 64, MOVING = 1 << 20 };

/* Each triangle lands on a cell of a 32 x 18 grid, so the picture shows what
 * every draw was given. NUMBER makes each pair of shaders its own. */
static const char shader[] =
    "float4 object[16] : register(c0);\n"
    "float4 material[8] : register(c0);\n"
    "sampler2D s0 : register(s0); sampler2D s1 : register(s1); sampler2D s2 : register(s2); sampler2D s3 : register(s3);\n"
    "struct V { float4 p : POSITION; float4 c : COLOR0; float2 t : TEXCOORD0; };\n"
    "V vs(float3 p : POSITION, float4 n : NORMAL, float2 t : TEXCOORD0) {\n"
    "  V o; o.p = float4(p.xy * 0.06 + object[0].xy, 0.5, 1); o.c = object[1] * 0.5 + n * 0.1 + object[NUMBER % 14 + 2] * 0.01; o.t = t; return o; }\n"
    "float4 ps(V v) : COLOR {\n"
    "  float4 c = v.c + material[NUMBER % 8] * 0.25;\n"
    "  c += tex2D(s0, v.t) * 0.1; c += tex2D(s1, v.t) * 0.1; c += tex2D(s2, v.t) * 0.1; c += tex2D(s3, v.t) * 0.1;\n"
    "  return c; }\n";

struct vertex { float p[3], n[4], t[2]; };

static IDirect3DDevice9 *device;
static IDirect3DVertexBuffer9 *vertices[OBJECTS], *moving;
static IDirect3DIndexBuffer9 *indices[OBJECTS];
static IDirect3DTexture9 *textures[TEXTURES + 4];
static IDirect3DVertexShader9 *vertex_shaders[SHADERS];
static IDirect3DPixelShader9 *pixel_shaders[SHADERS];
static struct vertex triangle[3];
static UINT written;
static int moved;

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
    if (errors && FAILED(hr)) fprintf(stderr, "%s", (char *)ID3D10Blob_GetBufferPointer(errors));
    check(hr, "D3DCompile");
    return code;
}

/* Where the object goes, and its colour. */
static void place(int i, int vectors)
{
    float c[16][4];
    for (int k = 0; k < vectors; k++) for (int j = 0; j < 4; j++) c[k][j] = ((i * 7 + k * 3 + j) & 63) / 64.0f;
    c[0][0] = (i % 32) / 16.0f - 1;
    c[0][1] = (i / 32 % 18) / 9.0f - 1;
    IDirect3DDevice9_SetVertexShaderConstantF(device, 0, c[0], vectors);
}

static void nothing(int i) { }
static void constants(int i) { place(i, 4); }
static void more_constants(int i)
{
    float c[8][4];
    place(i, 16);
    for (int k = 0; k < 32; k++) c[0][k] = ((i + k) & 31) / 32.0f;
    IDirect3DDevice9_SetPixelShaderConstantF(device, 0, c[0], 8);
}
static void pictures(int i)
{
    for (int k = 0; k < 4; k++) IDirect3DDevice9_SetTexture(device, k, (IDirect3DBaseTexture9 *)textures[i * 5 % TEXTURES + k]);
}
static void meshes(int i)
{
    IDirect3DDevice9_SetStreamSource(device, 0, vertices[i % OBJECTS], 0, sizeof(struct vertex));
    IDirect3DDevice9_SetIndices(device, indices[i % OBJECTS]);
}
static void shaders(int i)
{
    IDirect3DDevice9_SetVertexShader(device, vertex_shaders[i % SHADERS]);
    IDirect3DDevice9_SetPixelShader(device, pixel_shaders[i % SHADERS]);
}
static void states(int i)
{
    IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHABLENDENABLE, i & 1);
    IDirect3DDevice9_SetRenderState(device, D3DRS_SRCBLEND, D3DBLEND_ONE);
    IDirect3DDevice9_SetRenderState(device, D3DRS_DESTBLEND, i & 2 ? D3DBLEND_ONE : D3DBLEND_INVSRCALPHA);
    IDirect3DDevice9_SetRenderState(device, D3DRS_ZFUNC, i & 4 ? D3DCMP_ALWAYS : D3DCMP_LESSEQUAL);
    IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHATESTENABLE, i >> 3 & 1);
    IDirect3DDevice9_SetSamplerState(device, 0, D3DSAMP_MAGFILTER, i & 1 ? D3DTEXF_POINT : D3DTEXF_LINEAR);
}
/* New vertices for this draw, in the one buffer for everything that moves. */
static void movement(int i)
{
    struct vertex *v;
    if (written + sizeof(triangle) > MOVING) written = 0;
    check(IDirect3DVertexBuffer9_Lock(moving, written, sizeof(triangle), (void **)&v, written ? D3DLOCK_NOOVERWRITE : D3DLOCK_DISCARD), "Lock");
    memcpy(v, triangle, sizeof(triangle));
    for (int k = 0; k < 3; k++) v[k].n[0] = (i & 15) / 16.0f;
    IDirect3DVertexBuffer9_Unlock(moving);
    IDirect3DDevice9_SetStreamSource(device, 0, moving, written, sizeof(struct vertex));
    written += sizeof(triangle);
    moved = 1;
}
/* Objects sorted by material: each has its own constants and mesh, every second
 * its own textures, every fourth other shaders, every eighth moves, every
 * sixteenth has other states. */
static void a_game(int i)
{
    if (i % 4 == 0) shaders(i / 4);
    if (i % 16 == 0) states(i / 16);
    if (i % 2 == 0) pictures(i / 2);
    meshes(i);
    if (i % 8 == 7) movement(i);
    if (i % 3) constants(i); else more_constants(i);
}

static const struct { const char *name; void (*change)(int); } scenes[] = {
    { "nothing", nothing }, { "4 constants", constants }, { "24 constants", more_constants }, { "4 textures", pictures },
    { "a mesh", meshes }, { "shaders", shaders }, { "6 states", states }, { "new vertices", movement }, { "a game", a_game },
};

static int by_size(const void *a, const void *b) { return (*(double *)a > *(double *)b) - (*(double *)a < *(double *)b); }

static void start_frame(void)
{
    static const float still[16][4] = { { -0.5f, -0.5f }, { 1, 0.5f, 0.25f, 1 } }, plain[8][4] = { { 0.5f, 0.5f, 0.5f, 1 } };
    IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, D3DCOLOR_XRGB(16, 32, 48), 1, 0);
    shaders(0);
    states(0);
    pictures(0);
    meshes(0);
    IDirect3DDevice9_SetVertexShaderConstantF(device, 0, still[0], 16);
    IDirect3DDevice9_SetPixelShaderConstantF(device, 0, plain[0], 8);
}

static void draw(int scene, int count)
{
    for (int i = 0; i < count; i++)
    {
        scenes[scene].change(i);
        if (moved) { IDirect3DDevice9_DrawPrimitive(device, D3DPT_TRIANGLELIST, 0, 1); moved = 0; }
        else IDirect3DDevice9_DrawIndexedPrimitive(device, D3DPT_TRIANGLELIST, 0, 0, 3, 0, 1);
    }
}

/* The picture of one frame of the scene, as one number. */
static unsigned picture(int scene, IDirect3DSurface9 *target, IDirect3DSurface9 *copy)
{
    D3DLOCKED_RECT lock;
    unsigned sum = 2166136261u;
    start_frame();
    IDirect3DDevice9_BeginScene(device);
    draw(scene, 576);
    IDirect3DDevice9_EndScene(device);
    check(IDirect3DDevice9_GetRenderTargetData(device, target, copy), "GetRenderTargetData");
    check(IDirect3DSurface9_LockRect(copy, &lock, NULL, D3DLOCK_READONLY), "LockRect");
    for (int y = 0; y < HEIGHT; y++) for (int x = 0; x < WIDTH; x++)
        sum = (sum ^ (((DWORD *)((BYTE *)lock.pBits + y * lock.Pitch))[x] & 0xffffff)) * 16777619u;
    if (getenv("PICTURE"))
    {
        char name[64];
        FILE *f;
        sprintf(name, "%s-%d.ppm", getenv("PICTURE"), scene);
        if ((f = fopen(name, "wb")))
        {
            fprintf(f, "P6 %d %d 255\n", WIDTH, HEIGHT);
            for (int y = 0; y < HEIGHT; y++) for (int x = 0; x < WIDTH; x++)
            {
                DWORD p = ((DWORD *)((BYTE *)lock.pBits + y * lock.Pitch))[x];
                fputc(p >> 16 & 255, f); fputc(p >> 8 & 255, f); fputc(p & 255, f);
            }
            fclose(f);
        }
    }
    IDirect3DSurface9_UnlockRect(copy);
    return sum;
}

int main(int argc, char **argv)
{
    double seconds = argc > 1 ? atof(argv[1]) : 2;
    int draws = argc > 2 ? atoi(argv[2]) : 5000;
    const char *only = argc > 3 ? argv[3] : NULL;
    WNDCLASSA wc = { .lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "states9" };
    static const D3DVERTEXELEMENT9 elements[] = {
        { 0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0 }, { 0, 12, D3DDECLTYPE_FLOAT4, 0, D3DDECLUSAGE_NORMAL, 0 },
        { 0, 28, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0 }, D3DDECL_END() };
    static double frame_ns[200000];
    D3DPRESENT_PARAMETERS pp = { WIDTH, HEIGHT, D3DFMT_X8R8G8B8, 1, 0, 0, D3DSWAPEFFECT_DISCARD, NULL, TRUE, TRUE, D3DFMT_D24S8, 0, 0,
                                 D3DPRESENT_INTERVAL_IMMEDIATE };
    D3DADAPTER_IDENTIFIER9 id;
    IDirect3DVertexDeclaration9 *layout;
    IDirect3DSurface9 *target, *copy;
    IDirect3D9 *d3d;
    void *data;

    RegisterClassA(&wc);
    pp.hDeviceWindow = CreateWindowA("states9", "States", WS_POPUP, 0, 0, WIDTH, HEIGHT, NULL, NULL, wc.hInstance, NULL);
    if (!(d3d = Direct3DCreate9(D3D_SDK_VERSION))) { fprintf(stderr, "no Direct3D 9\n"); return 2; }
    check(IDirect3D9_GetAdapterIdentifier(d3d, 0, 0, &id), "GetAdapterIdentifier");
    fprintf(stderr, "%s\n", id.Description);
    check(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, pp.hDeviceWindow, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device), "CreateDevice");

    for (int k = 0; k < 3; k++)
    {
        triangle[k].p[0] = k == 2; triangle[k].p[1] = k == 1;
        triangle[k].n[0] = 1; triangle[k].n[3] = 1;
        triangle[k].t[0] = k == 2; triangle[k].t[1] = k == 1;
    }
    for (int i = 0; i < OBJECTS; i++)
    {
        check(IDirect3DDevice9_CreateVertexBuffer(device, sizeof(triangle), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &vertices[i], NULL), "CreateVertexBuffer");
        check(IDirect3DVertexBuffer9_Lock(vertices[i], 0, 0, &data, 0), "Lock");
        memcpy(data, triangle, sizeof(triangle));
        IDirect3DVertexBuffer9_Unlock(vertices[i]);
        check(IDirect3DDevice9_CreateIndexBuffer(device, 6, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &indices[i], NULL), "CreateIndexBuffer");
        check(IDirect3DIndexBuffer9_Lock(indices[i], 0, 0, &data, 0), "Lock");
        for (int k = 0; k < 3; k++) ((WORD *)data)[k] = k;
        IDirect3DIndexBuffer9_Unlock(indices[i]);
    }
    check(IDirect3DDevice9_CreateVertexBuffer(device, MOVING, D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC, 0, D3DPOOL_DEFAULT, &moving, NULL), "CreateVertexBuffer");
    for (int i = 0; i < TEXTURES + 4; i++)
    {
        D3DLOCKED_RECT lock;
        check(IDirect3DDevice9_CreateTexture(device, 8, 8, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &textures[i], NULL), "CreateTexture");
        check(IDirect3DTexture9_LockRect(textures[i], 0, &lock, NULL, 0), "LockRect");
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++)
            ((DWORD *)((BYTE *)lock.pBits + y * lock.Pitch))[x] = D3DCOLOR_ARGB(255, i & 255, x * 32, y * 32);
        IDirect3DTexture9_UnlockRect(textures[i], 0);
    }
    for (int i = 0; i < SHADERS; i++)
    {
        ID3DBlob *code = compile("vs", "vs_3_0", i);
        check(IDirect3DDevice9_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), &vertex_shaders[i]), "CreateVertexShader");
        ID3D10Blob_Release(code);
        code = compile("ps", "ps_3_0", i);
        check(IDirect3DDevice9_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), &pixel_shaders[i]), "CreatePixelShader");
        ID3D10Blob_Release(code);
    }
    check(IDirect3DDevice9_CreateVertexDeclaration(device, elements, &layout), "CreateVertexDeclaration");
    check(IDirect3DDevice9_SetVertexDeclaration(device, layout), "SetVertexDeclaration");
    IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHAREF, 64);
    IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
    check(IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &target), "GetBackBuffer");
    check(IDirect3DDevice9_CreateOffscreenPlainSurface(device, WIDTH, HEIGHT, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, NULL), "CreateOffscreenPlainSurface");

    for (int s = 0; s < ARRAYSIZE(scenes); s++)
    {
        double start, begin = 0, cpu = 0, end;
        int frames = 0, warm = 0, count = draws + s;
        unsigned sum;
        if (only && strcmp(only, scenes[s].name)) continue;
        sum = picture(s, target, copy);
        start = now();
        for (;;)
        {
            double a;
            MSG msg;
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
            /* the first second makes the pipelines and is not counted */
            if (!warm && now() - start > 1e9) { warm = 1; begin = now(); cpu = process_time(); frames = 0; }
            if (warm && now() - begin > seconds * 1e9) break;

            start_frame();
            IDirect3DDevice9_BeginScene(device);
            a = now();
            draw(s, count);
            frame_ns[frames++ % ARRAYSIZE(frame_ns)] = (now() - a) / count;
            IDirect3DDevice9_EndScene(device);
            check(IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL), "Present");
        }
        end = now();
        cpu = process_time() - cpu;
        if (frames > ARRAYSIZE(frame_ns)) frames = ARRAYSIZE(frame_ns);
        qsort(frame_ns, frames, sizeof(*frame_ns), by_size);
        printf("%s\t%d\t%d\t%.0f\t%.0f\t%.1f\t%08x\n", scenes[s].name, count, frames, frame_ns[frames / 2], cpu / frames / count,
               frames * 1e9 / (end - begin), sum);
        fflush(stdout);
    }
    return 0;
}
