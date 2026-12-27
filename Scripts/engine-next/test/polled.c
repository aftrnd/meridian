// What it costs to wait for the graphics chip the way Unreal Engine does on
// Direct3D 11: ask GetData for an event query again and again until it is done.
//
//   polled.exe [turns of the long job; without it, as many as take 15 ms]
//
// Three programs in one. "a frame behind" has long frames and waits for the
// one before, as Unreal does when the chip is the limit. "at once" waits for
// every short job, which shows how late the answer comes. "in passing" asks
// once and does something else in between: such a question must not wait.
#define COBJMACROS
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
static const char *source = "RWBuffer<float> o : register(u0); cbuffer c : register(b0) { uint n; };"
    "[numthreads(64,1,1)] void main(uint3 i : SV_DispatchThreadID) { float a = i.x; for (uint k = 0; k < n; k++) a = a * 0.999 + 0.5; o[i.x] = a; }";
static ID3D11Device *device; static ID3D11DeviceContext *context; static ID3D11Buffer *constants;
static double now(void) { LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return t.QuadPart * 1e3 / f.QuadPart; }
static double spent(void) { FILETIME c, e, k, u; GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u); return ((k.dwLowDateTime + 4294967296.0 * k.dwHighDateTime) + (u.dwLowDateTime + 4294967296.0 * u.dwHighDateTime)) / 1e4; }
static void job(UINT turns, ID3D11Query *q) {
    UINT data[4] = {turns}; ID3D11DeviceContext_UpdateSubresource(context, (ID3D11Resource *)constants, 0, NULL, data, 0, 0);
    ID3D11DeviceContext_Dispatch(context, 4096, 1, 1); ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)q);
}
static unsigned asked;
static void until(ID3D11Query *q) { BOOL done = FALSE; do asked++; while (ID3D11DeviceContext_GetData(context, (ID3D11Asynchronous *)q, &done, sizeof done, 0) == S_FALSE); if (!done) { printf("WRONG: done, and says it is not\n"); ExitProcess(1); } }
int main(int argc, char **argv) {
    D3D11_QUERY_DESC qd = {D3D11_QUERY_EVENT}; ID3D11Query *q[2]; ID3DBlob *code, *err = NULL; ID3D11ComputeShader *cs; ID3D11Buffer *b; ID3D11UnorderedAccessView *u;
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {DXGI_FORMAT_R32_FLOAT, D3D11_UAV_DIMENSION_BUFFER, {.Buffer = {0, 4096 * 64}}};
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &device, NULL, &context))) return printf("no device\n"), 1;
    if (FAILED(D3DCompile(source, strlen(source), NULL, NULL, NULL, "main", "cs_5_0", 0, 0, &code, &err))) return printf("no shader %s\n", err ? (char *)ID3D10Blob_GetBufferPointer(err) : ""), 1;
    ID3D11Device_CreateComputeShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &cs);
    D3D11_BUFFER_DESC bd = {4096 * 64 * 4, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS}, cd = {16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER};
    ID3D11Device_CreateBuffer(device, &bd, NULL, &b); ID3D11Device_CreateBuffer(device, &cd, NULL, &constants); ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)b, &ud, &u);
    for (int i = 0; i < 2; i++) ID3D11Device_CreateQuery(device, &qd, &q[i]);
    ID3D11DeviceContext_CSSetShader(context, cs, NULL, 0); ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, &u, NULL); ID3D11DeviceContext_CSSetConstantBuffers(context, 0, 1, &constants);
    // as many turns as take about 15 ms
    UINT turns = argc > 1 ? atoi(argv[1]) : 2000; for (int k = 0; argc < 2 && k < 6; k++) { job(turns, q[0]); until(q[0]); double t = now(); job(turns, q[0]); until(q[0]); t = now() - t; turns = (UINT)(turns * 15 / (t < 0.5 ? 0.5 : t)); }
    enum { FRAMES = 200, JOBS = 3000 };
    for (int f = 0; f < 4; f++) { if (f > 0) until(q[(f + 1) & 1]); job(turns, q[f & 1]); }
    asked = 0; double t = now(), c = spent();
    for (int f = 0; f < FRAMES; f++) { until(q[f & 1]); job(turns, q[f & 1]); }
    t = now() - t; c = spent() - c; until(q[0]); until(q[1]);
    printf("a frame behind   %u turns, %6.2f ms a frame, %5.2f of it on the processor, asked %u times a frame\n", turns, t / FRAMES, c / FRAMES, asked / FRAMES);
    asked = 0; t = now(); c = spent();
    for (int f = 0; f < JOBS; f++) { job(20, q[0]); until(q[0]); }
    t = now() - t; c = spent() - c; printf("at once          %6.3f ms a job, %5.3f of it on the processor, asked %u times a job\n", t / JOBS, c / JOBS, asked / JOBS);
    double longest = 0; unsigned early = 0; BOOL done;
    for (int f = 0; f < 40; f++) { job(turns, q[0]); for (int k = 0; k < 400; k++) { double a = now(); HRESULT hr = ID3D11DeviceContext_GetData(context, (ID3D11Asynchronous *)q[0], &done, sizeof done, 0); a = now() - a; if (k && a > longest) longest = a; if (hr == S_OK) break; early++; double e = now() + 0.1; while (now() < e); } until(q[0]); }
    printf("in passing       asked %u times too early, the longest answer took %.3f ms\n", early, longest);
    return 0;
}
