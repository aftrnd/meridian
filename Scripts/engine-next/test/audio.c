/* Does sound reach the device without gaps?
 *
 * A Windows audio client (WASAPI, shared mode, woken by an event each period),
 * playing silence, so nothing is heard. It fills the buffer by two rules:
 *   full   as much as fits at every wake (Unity, Unreal, FMOD)
 *   sdl    one period, and only when no more than one is left (SDL2's rule)
 *
 *   audio.exe [seconds per rule]
 *
 * One line per rule, tab separated: rule, wakes, average and longest time
 * between wakes in ms, wakes that found the buffer empty, and the sound that
 * was missing in ms: the time that passed less what the device says it played.
 * A missing millisecond is a gap somebody hears. */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <stdio.h>
#include <stdlib.h>

static void check(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) return;
    fprintf(stderr, "%s failed: 0x%08lx\n", what, (unsigned long)hr);
    exit(2);
}

static double now(void)
{
    LARGE_INTEGER freq, t;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1000.0 / freq.QuadPart;
}

static void play(IMMDevice *device, int sdl, double seconds, int describe)
{
    IAudioClient *client;
    IAudioRenderClient *render;
    IAudioClock *clock;
    WAVEFORMATEX *fmt;
    REFERENCE_TIME def, min;
    UINT32 size, period, padding, frames;
    UINT64 freq, pos, first_pos = 0;
    HANDLE event = CreateEventW(NULL, FALSE, FALSE, NULL);
    double start, last, t, longest = 0, first = 0, first_wake = 0;
    int wakes = 0, empty = 0;
    BYTE *data;

    check(IMMDevice_Activate(device, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&client), "Activate");
    check(IAudioClient_GetMixFormat(client, &fmt), "GetMixFormat");
    check(IAudioClient_GetDevicePeriod(client, &def, &min), "GetDevicePeriod");
    check(IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, fmt, NULL), "Initialize");
    check(IAudioClient_GetBufferSize(client, &size), "GetBufferSize");
    check(IAudioClient_SetEventHandle(client, event), "SetEventHandle");
    check(IAudioClient_GetService(client, &IID_IAudioRenderClient, (void **)&render), "IAudioRenderClient");
    check(IAudioClient_GetService(client, &IID_IAudioClock, (void **)&clock), "IAudioClock");
    check(IAudioClock_GetFrequency(clock, &freq), "GetFrequency");
    period = (UINT32)(def * fmt->nSamplesPerSec / 10000000);
    if (describe)
        fprintf(stderr, "games are told: %u channels at %lu Hz, period %.2f ms, buffer %u frames\n",
                fmt->nChannels, (unsigned long)fmt->nSamplesPerSec, def / 10000.0, size);

    check(IAudioRenderClient_GetBuffer(render, size, &data), "GetBuffer");
    check(IAudioRenderClient_ReleaseBuffer(render, size, AUDCLNT_BUFFERFLAGS_SILENT), "ReleaseBuffer");
    check(IAudioClient_Start(client), "Start");
    start = last = now();
    for (;;)
    {
        if (WaitForSingleObject(event, 2000)) { fprintf(stderr, "no wake for 2 seconds\n"); exit(2); }
        t = now();
        check(IAudioClient_GetCurrentPadding(client, &padding), "GetCurrentPadding");
        if (t - start > 1000)   /* the first second settles and is not counted */
        {
            check(IAudioClock_GetPosition(clock, &pos, NULL), "GetPosition");
            if (!first) { first = t; first_pos = pos; first_wake = t; }
            else
            {
                wakes++;
                if (t - last > longest) longest = t - last;
                if (t - last > 25) fprintf(stderr, "a wake came %.0f ms after the last, %.1f s in\n", t - last, (t - start) / 1000);
                if (!padding) empty++;
            }
            if (t - first > seconds * 1000) break;
        }
        last = t;
        frames = size - padding;
        if (sdl) frames = padding <= period ? min(period, size - padding) : 0;
        if (!frames) continue;
        check(IAudioRenderClient_GetBuffer(render, frames, &data), "GetBuffer");
        check(IAudioRenderClient_ReleaseBuffer(render, frames, AUDCLNT_BUFFERFLAGS_SILENT), "ReleaseBuffer");
    }
    printf("%s\t%d\t%.2f\t%.1f\t%d\t%.1f\n", sdl ? "sdl" : "full", wakes, (t - first_wake) / wakes, longest, empty,
           (t - first) - (pos - first_pos) * 1000.0 / freq);
    fflush(stdout);
    IAudioClient_Stop(client);
    IAudioClock_Release(clock);
    IAudioRenderClient_Release(render);
    IAudioClient_Release(client);
}

int main(int argc, char **argv)
{
    double seconds = argc > 1 ? atof(argv[1]) : 10;
    IMMDeviceEnumerator *devices;
    IMMDevice *device;
    DWORD task = 0;

    check(CoInitializeEx(NULL, COINIT_MULTITHREADED), "CoInitializeEx");
    check(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&devices), "MMDeviceEnumerator");
    check(IMMDeviceEnumerator_GetDefaultAudioEndpoint(devices, eRender, eConsole, &device), "GetDefaultAudioEndpoint");
    AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);   /* as game audio engines ask */
    play(device, 0, seconds, 1);
    play(device, 1, seconds, 0);
    return 0;
}
