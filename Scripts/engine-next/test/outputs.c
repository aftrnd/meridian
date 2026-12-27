/*
 * What Direct3D tells a game about the display, and how long the answer takes.
 *
 * Some games ask DXGI for their outputs on every frame, so the answer has to
 * cost next to nothing. It took 0.4 ms while the display's colour profile was
 * read from disk each time (Dec 16 2026). Fails above 0.1 ms.
 */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <dxgi1_6.h>
#include <stdio.h>

int main(void)
{
    LARGE_INTEGER start, end, frequency;
    DXGI_OUTPUT_DESC1 d = {0};
    IDXGIFactory1 *factory;
    IDXGIAdapter1 *adapter;
    IDXGIOutput6 *output6;
    IDXGIOutput *output;
    double us;

    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory)) || FAILED(IDXGIFactory1_EnumAdapters1(factory, 0, &adapter))
        || FAILED(IDXGIAdapter1_EnumOutputs(adapter, 0, &output))
        || FAILED(IDXGIOutput_QueryInterface(output, &IID_IDXGIOutput6, (void **)&output6)) || FAILED(IDXGIOutput6_GetDesc1(output6, &d)))
        { printf("    WRONG  no output\n"); return 1; }
    printf("    %ls, %u bits a colour, colour space %d, red %.4f %.4f, green %.4f %.4f, blue %.4f %.4f, white %.4f %.4f, light %.3f to %.0f, %.0f over the whole screen\n",
           d.DeviceName, d.BitsPerColor, d.ColorSpace, d.RedPrimary[0], d.RedPrimary[1], d.GreenPrimary[0], d.GreenPrimary[1],
           d.BluePrimary[0], d.BluePrimary[1], d.WhitePoint[0], d.WhitePoint[1], d.MinLuminance, d.MaxLuminance, d.MaxFullFrameLuminance);
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&start);
    for (int i = 0; i < 500; i++)
    {
        if (FAILED(IDXGIAdapter1_EnumOutputs(adapter, 0, &output))) { printf("    WRONG  the output is gone\n"); return 1; }
        IDXGIOutput_Release(output);
    }
    QueryPerformanceCounter(&end);
    us = (end.QuadPart - start.QuadPart) * 1e6 / frequency.QuadPart / 500;
    printf("    %s  asked again: %.1f us\n", us < 100 ? "ok   " : "SLOW ", us);
    return us >= 100;
}
