/*
 * d3d11probe — headless check of which D3D11 implementation Wine loads.
 *
 * Creates a hardware D3D11 device (no window, no swap chain), then prints the
 * path of the d3d11.dll that was mapped and the DXGI adapter description.
 * Then swaps the immediate context to a new context state and back, as
 * Wine's Direct2D does around every draw, and prints the primitive topology
 * each holds: a new state starts empty (0), and the old one comes back as it
 * was set (5, a triangle strip). DXMT 0.80 ended the program at the swap.
 * Exit code 0 when a device was created.
 *
 * Build: x86_64-w64-mingw32-gcc -O2 -o d3d11probe64.exe d3d11probe.c -ld3d11 -ldxgi -luuid
 *        i686-w64-mingw32-gcc   -O2 -o d3d11probe32.exe d3d11probe.c -ld3d11 -ldxgi -luuid
 */
#define COBJMACROS
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi.h>
#include <stdio.h>

int main(void)
{
    ID3D11Device *device = NULL;
    D3D_FEATURE_LEVEL level = 0;
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0,
                                   D3D11_SDK_VERSION, &device, &level, NULL);
    char path[MAX_PATH] = "";
    GetModuleFileNameA(GetModuleHandleA("d3d11.dll"), path, sizeof(path));
    printf("d3d11.dll: %s\n", path);
    if (FAILED(hr)) {
        printf("D3D11CreateDevice failed: 0x%08lx\n", (unsigned long)hr);
        return 1;
    }
    printf("feature level: 0x%x\n", (unsigned)level);

    IDXGIDevice *dxgi = NULL;
    IDXGIAdapter *adapter = NULL;
    DXGI_ADAPTER_DESC desc;
    if (SUCCEEDED(ID3D11Device_QueryInterface(device, &IID_IDXGIDevice, (void **)&dxgi)) &&
        SUCCEEDED(IDXGIDevice_GetAdapter(dxgi, &adapter)) &&
        SUCCEEDED(IDXGIAdapter_GetDesc(adapter, &desc))) {
        printf("adapter: %ls (vendor 0x%04x)\n", desc.Description, desc.VendorId);
    }
    GetModuleFileNameA(GetModuleHandleA("dxgi.dll"), path, sizeof(path));
    printf("dxgi.dll: %s\n", path);

    ID3D11Device1 *device1 = NULL;
    ID3D11DeviceContext1 *context = NULL;
    ID3DDeviceContextState *state = NULL, *previous = NULL;
    D3D11_PRIMITIVE_TOPOLOGY fresh = 0xff, restored = 0xff;
    if (SUCCEEDED(ID3D11Device_QueryInterface(device, &IID_ID3D11Device1, (void **)&device1)) &&
        SUCCEEDED(ID3D11Device1_CreateDeviceContextState(device1, 0, &level, 1, D3D11_SDK_VERSION,
                                                         &IID_ID3D11Device1, NULL, &state))) {
        ID3D11Device1_GetImmediateContext1(device1, &context);
        ID3D11DeviceContext1_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        ID3D11DeviceContext1_SwapDeviceContextState(context, state, &previous);
        ID3D11DeviceContext1_IAGetPrimitiveTopology(context, &fresh);
        ID3D11DeviceContext1_SwapDeviceContextState(context, previous, NULL);
        ID3D11DeviceContext1_IAGetPrimitiveTopology(context, &restored);
        printf("context state: new 0x%x, restored 0x%x\n", (unsigned)fresh, (unsigned)restored);
    }
    return 0;
}
