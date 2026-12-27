/* How long does the picture stand still when a frame draws with shaders that
 * were never compiled before? Nothing is shown.
 *
 *   newshaders.exe <seed> <new shaders in a frame> <frames> [lines of math]
 *
 * The shaders are new for a new seed and the same for the same one, so a second
 * run with it tells what they cost once macOS has them. A frame here ends when
 * its result has come back from the GPU.
 *
 * Output, tab separated: new shaders in a frame, ms of the middle frame, ms of
 * the longest, ms the program's own thread spent in its draw calls (the most in
 * one frame), MB of addresses the run took. */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) return;
    fprintf(stderr, "%s failed: 0x%08lx\n", what, (unsigned long)hr);
    exit(2);
}

static double now(void)
{
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return t.QuadPart * 1000.0 / f.QuadPart;
}

/* MB of addresses nothing has taken: what a 32-bit game can run out of. */
static double room(void)
{
    MEMORY_BASIC_INFORMATION m;
    double bytes = 0;
    for (char *at = NULL; VirtualQuery(at, &m, sizeof(m)); at = (char *)m.BaseAddress + m.RegionSize)
    {
        if (m.State == MEM_FREE) bytes += m.RegionSize;
        if ((char *)m.BaseAddress + m.RegionSize <= at) break;
    }
    return bytes / 1048576.0;
}

static int by_value(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static ID3DBlob *compile(const char *text, const char *profile)
{
    ID3DBlob *code = NULL, *errors = NULL;
    HRESULT hr = D3DCompile(text, strlen(text), NULL, NULL, NULL, "main", profile, 0, 0, &code, &errors);
    if (FAILED(hr) && errors) fprintf(stderr, "%s", (char *)ID3D10Blob_GetBufferPointer(errors));
    check(hr, "D3DCompile");
    return code;
}

int main(int argc, char **argv)
{
    static const char vertex[] = "float4 main(uint id : SV_VertexID) : SV_Position { return float4(id & 1 ? 3 : -1, id & 2 ? -3 : 1, 0.5, 1); }";
    int each = argc > 2 ? atoi(argv[2]) : 16, frames = argc > 3 ? atoi(argv[3]) : 6, lines = argc > 4 ? atoi(argv[4]) : 60;
    D3D11_TEXTURE2D_DESC desc = { 16, 16, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    D3D11_VIEWPORT vp = { 0, 0, 16, 16, 0, 1 };
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    ID3D11PixelShader **pixel = calloc(each * frames, sizeof(*pixel));
    double *ms = calloc(frames, sizeof(*ms)), drawing = 0, before;
    char *text = malloc(200 * lines + 200);
    ID3D11RenderTargetView *target;
    ID3D11DeviceContext *context;
    ID3D11Texture2D *t, *copy;
    ID3D11VertexShader *vs;
    ID3D11Device *device;
    ID3DBlob *code;

    check(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context), "D3D11CreateDevice");
    check(ID3D11Device_CreateTexture2D(device, &desc, NULL, &t), "CreateTexture2D");
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check(ID3D11Device_CreateTexture2D(device, &desc, NULL, &copy), "CreateTexture2D");
    check(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)t, NULL, &target), "CreateRenderTargetView");
    code = compile(vertex, "vs_5_0");
    check(ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &vs), "CreateVertexShader");
    srand(argc > 1 ? atoi(argv[1]) : 1);
    for (int i = 0; i < each * frames; i++)
    {
        int at = sprintf(text, "float4 main(float4 p : SV_Position) : SV_Target { float4 a = p, b = p.yzwx;\n");
        for (int k = 0; k < lines; k++)
            at += sprintf(text + at, rand() & 1 ? "a = sin(a * %d.%d + b) * b.%c + %d.5;\n" : "b = sqrt(abs(b * %d.%d - a)) + a.%c * %d.25;\n",
                          1 + rand() % 9, rand() % 30000, "xyzw"[rand() & 3], rand() % 7);
        sprintf(text + at, "return a + b; }");
        code = compile(text, "ps_5_0");
        check(ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &pixel[i]), "CreatePixelShader");
        ID3D10Blob_Release(code);
    }
    ID3D11DeviceContext_OMSetRenderTargets(context, 1, &target, NULL);
    ID3D11DeviceContext_RSSetViewports(context, 1, &vp);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0);
    before = room();
    for (int i = 0; i < frames; i++)
    {
        D3D11_MAPPED_SUBRESOURCE map;
        double from = now(), drawn;
        for (int k = 0; k < each; k++)
        {
            ID3D11DeviceContext_PSSetShader(context, pixel[i * each + k], NULL, 0);
            ID3D11DeviceContext_Draw(context, 3, 0);
        }
        if ((drawn = now() - from) > drawing) drawing = drawn;
        ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy, (ID3D11Resource *)t);
        check(ID3D11DeviceContext_Map(context, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map), "Map");
        ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)copy, 0);
        ms[i] = now() - from;
    }
    qsort(ms, frames, sizeof(*ms), by_value);
    printf("%d\t%.1f\t%.1f\t%.2f\t%.0f\n", each, ms[frames / 2], ms[frames - 1], drawing, before - room());
    fflush(stdout);
    return 0;
}
