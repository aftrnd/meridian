/* An HDR picture of known brightness: hdr pq|scrgb|sdr <milliseconds>. Eight fields side by side:
 * 0, 1, 50, 100, 200, 400, 1000 and 1600 nits of white. sdr: 0 to 255 in the same places, the last ones white. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <math.h>
#include <stdio.h>
static float pq(double n) { double y = pow(n / 10000, 0.1593017578125); return (float)pow((0.8359375 + 18.8515625 * y) / (1 + 18.6875 * y), 78.84375); }
int main(int argc, char **argv)
{
    static const double nits[8] = { 0, 1, 50, 100, 200, 400, 1000, 1600 };
    int is_pq = !strcmp(argv[1], "pq"), is_sc = !strcmp(argv[1], "scrgb"), i;
    HWND w = CreateWindowExW(WS_EX_TOPMOST, L"Static", L"hdr", WS_POPUP | WS_VISIBLE, 200, 200, 1600, 400, NULL, NULL, NULL, NULL);
    DXGI_SWAP_CHAIN_DESC1 d = { 1600, 400, is_pq ? DXGI_FORMAT_R10G10B10A2_UNORM : is_sc ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM, FALSE, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, DXGI_SCALING_STRETCH, DXGI_SWAP_EFFECT_FLIP_DISCARD };
    ID3D11Device *dev; ID3D11DeviceContext *ctx; ID3D11DeviceContext1 *c1; IDXGIFactory2 *f; IDXGISwapChain1 *s; IDXGISwapChain3 *s3; IDXGIOutput *o; IDXGIOutput6 *o6; DXGI_OUTPUT_DESC1 od; MSG msg; DWORD end; HRESULT hr;
    if (FAILED(hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx))) return printf("no device %08lx\n", hr), 1;
    ID3D11DeviceContext_QueryInterface(ctx, &IID_ID3D11DeviceContext1, (void **)&c1);
    CreateDXGIFactory1(&IID_IDXGIFactory2, (void **)&f);
    if (FAILED(hr = IDXGIFactory2_CreateSwapChainForHwnd(f, (IUnknown *)dev, w, &d, NULL, NULL, &s))) return printf("no swap chain %08lx\n", hr), 1;
    IDXGISwapChain1_QueryInterface(s, &IID_IDXGISwapChain3, (void **)&s3);
    if (is_pq) hr = IDXGISwapChain3_SetColorSpace1(s3, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
    if (is_sc) hr = IDXGISwapChain3_SetColorSpace1(s3, DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
    if (SUCCEEDED(IDXGISwapChain1_GetContainingOutput(s, &o)) && SUCCEEDED(IDXGIOutput_QueryInterface(o, &IID_IDXGIOutput6, (void **)&o6)) && SUCCEEDED(IDXGIOutput6_GetDesc1(o6, &od)))
        printf("told: %u bits, colour space %d, up to %.0f nits; colour space set: %08lx\n", od.BitsPerColor, od.ColorSpace, od.MaxLuminance, hr);
    fflush(stdout);
    for (end = GetTickCount() + atoi(argv[2]); (int)(end - GetTickCount()) > 0; ) {
        ID3D11Texture2D *t; ID3D11RenderTargetView *v; D3D11_RECT r = { 0, 0, 0, 400 };
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        IDXGISwapChain1_GetBuffer(s, 0, &IID_ID3D11Texture2D, (void **)&t);
        ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, NULL, &v);
        for (i = 0; i < 8; i++) {
            float x = is_pq ? pq(nits[i]) : is_sc ? (float)(nits[i] / 80) : (float)(nits[i] > 100 ? 1 : pow(nits[i] / 100, 1 / 2.2)), c[4] = { x, x, x, 1 };
            r.left = i * 200; r.right = r.left + 200; ID3D11DeviceContext1_ClearView(c1, (ID3D11View *)v, c, &r, 1);
        }
        ID3D11RenderTargetView_Release(v); ID3D11Texture2D_Release(t);
        IDXGISwapChain1_Present(s, 1, 0);
    }
    return 0;
}
