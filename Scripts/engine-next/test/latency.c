/*
 * What a game is told when it sets how many frames may wait for the GPU
 * (IDXGIDevice1::SetMaximumFrameLatency), with no window: 3 until it asks,
 * what it asks for after, 0 for the default again, and over 16 refused, as
 * on Windows and in DXVK. DXMT kept a 0 and then waited for every frame
 * (Dec 18 2026). How many frames really wait needs a window: not tested here.
 */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdio.h>

static int wrong;

static void expect(IDXGIDevice1 *device, UINT set, HRESULT want_hr, UINT want_after)
{
    UINT after = 0;
    HRESULT hr = IDXGIDevice1_SetMaximumFrameLatency(device, set);
    IDXGIDevice1_GetMaximumFrameLatency(device, &after);
    int right = hr == want_hr && after == want_after;
    printf("    %-6s set %2u: %s, then %u (%s %u)\n", right ? "ok" : "WRONG", set,
           hr == S_OK ? "S_OK" : hr == DXGI_ERROR_INVALID_CALL ? "INVALID_CALL" : "other", after,
           "should be", want_after);
    wrong += !right;
}

int main(void)
{
    ID3D11Device *d3d;
    IDXGIDevice1 *device;
    UINT first = 0;

    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &d3d, NULL, NULL))
        || FAILED(ID3D11Device_QueryInterface(d3d, &IID_IDXGIDevice1, (void **)&device)))
        { printf("    WRONG  no device\n"); return 1; }
    IDXGIDevice1_GetMaximumFrameLatency(device, &first);
    printf("    %-6s before the game asks: %u\n", first == 3 ? "ok" : "WRONG", first);
    wrong += first != 3;
    expect(device, 1, S_OK, 1);
    expect(device, 0, S_OK, 3);
    expect(device, 16, S_OK, 16);
    expect(device, 17, DXGI_ERROR_INVALID_CALL, 16);
    expect(device, 2, S_OK, 2);
    IDXGIDevice1_Release(device);
    ID3D11Device_Release(d3d);
    return wrong ? 1 : 0;
}
