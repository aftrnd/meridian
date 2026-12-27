/* What sound devices is a program offered? sounddev.exe [milliseconds]
 *
 * RESULT PASS when there is something to play on and nothing to record from,
 * which is how a silent test copy of a game has to find it (silence.c). With
 * milliseconds it also plays a tone a thousand times quieter than full, so
 * that even a mistake could hardly be heard. */
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ksmedia.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static UINT devices(IMMDeviceEnumerator *all, EDataFlow flow)
{
    IMMDeviceCollection *list = NULL;
    UINT count = 0;
    if (FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(all, flow, DEVICE_STATE_ACTIVE, &list))) return 0;
    IMMDeviceCollection_GetCount(list, &count);
    IMMDeviceCollection_Release(list);
    return count;
}

static const char *play(IMMDeviceEnumerator *all, int ms)
{
    IMMDevice *device; IAudioClient *client; IAudioRenderClient *render; WAVEFORMATEX *format;
    UINT32 size, padding; BYTE *data; double phase = 0; DWORD end;

    if (FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(all, eRender, eConsole, &device))) return "no default device";
    if (FAILED(IMMDevice_Activate(device, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&client))) return "no client";
    if (FAILED(IAudioClient_GetMixFormat(client, &format))) return "no format";
    if (FAILED(IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, format, NULL))) return "not initialized";
    if (FAILED(IAudioClient_GetBufferSize(client, &size))) return "no buffer";
    if (FAILED(IAudioClient_GetService(client, &IID_IAudioRenderClient, (void **)&render))) return "nothing to write to";
    IAudioClient_Start(client);
    for (end = GetTickCount() + ms; (int)(end - GetTickCount()) > 0; Sleep(5))
    {
        IAudioClient_GetCurrentPadding(client, &padding);
        if (padding == size || FAILED(IAudioRenderClient_GetBuffer(render, size - padding, &data))) continue;
        for (UINT32 i = 0; i < size - padding; i++, phase += 6.2831853 * 440 / format->nSamplesPerSec)
            for (int c = 0; c < format->nChannels; c++) ((float *)data)[i * format->nChannels + c] = 0.001f * sin(phase);
        IAudioRenderClient_ReleaseBuffer(render, size - padding, 0);
    }
    IAudioClient_Stop(client);
    return "played";
}

int main(int argc, char **argv)
{
    IMMDeviceEnumerator *all;
    UINT out, in;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&all)))
    { printf("no device list\nRESULT FAIL\n"); return 1; }
    out = devices(all, eRender);
    in = devices(all, eCapture);
    printf("%u to play on, %u to record from%s%s\n", out, in, argc > 1 ? ", " : "", argc > 1 ? play(all, atoi(argv[1])) : "");
    printf("RESULT %s\n", out && !in ? "PASS" : "FAIL");
    return !(out && !in);
}
