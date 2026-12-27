/* A sound device that works and is silent, and no microphone: for running a
 * copy of a game on this Mac without a sound and without ever opening the
 * microphone. Inserted into the engine's processes (DYLD_INSERT_LIBRARIES, see
 * silent_sound in engines.sh); the engine itself is not changed.
 *
 * A bottle without any sound device is silent too, but some games cannot live
 * without one (ANIMAL WELL reads through a null pointer), and then a test says
 * nothing about the rest of the game.
 *
 * Output: whatever a program plays is asked for as always, on the real device
 * and at its pace, and then set to zero before macOS gets it. A process that
 * ends by itself says in one line how much that was, which shows both that the
 * program had its sound and that none of it was heard. A killed one says nothing.
 * Input: no device is offered for recording, and a unit that wants to record is
 * refused.
 */
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define INTERPOSE(with, what) \
    __attribute__((used, section("__DATA,__interpose"))) static const struct { const void *with_, *what_; } \
    interpose_##what = { (const void *)with, (const void *)what }

static _Atomic unsigned long long frames_silenced;
static _Atomic float loudest;

struct wrapped { AURenderCallback proc; void *context; };

static OSStatus silent_render(void *context, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *time,
                              UInt32 bus, UInt32 frames, AudioBufferList *data)
{
    const struct wrapped *w = context;
    OSStatus status = w->proc(w->context, flags, time, bus, frames, data);

    for (UInt32 i = 0; data && i < data->mNumberBuffers; i++)
    {
        const float *sample = data->mBuffers[i].mData;
        /* read as floats, which is what the driver plays in most games; for other formats the number means nothing */
        for (UInt32 k = 0; sample && k < data->mBuffers[i].mDataByteSize / sizeof(*sample); k += 64)
            if (fabsf(sample[k]) > loudest) loudest = fabsf(sample[k]);
        if (sample) memset(data->mBuffers[i].mData, 0, data->mBuffers[i].mDataByteSize);
    }
    frames_silenced += frames;
    return status;
}

static OSStatus set_property(AudioUnit unit, AudioUnitPropertyID id, AudioUnitScope scope, AudioUnitElement element,
                             const void *data, UInt32 size)
{
    if (id == kAudioOutputUnitProperty_EnableIO && scope == kAudioUnitScope_Input && data && *(const UInt32 *)data)
        return kAudioUnitErr_InvalidProperty;
    if (id == kAudioUnitProperty_SetRenderCallback && data)
    {
        const AURenderCallbackStruct *given = data;
        struct wrapped *w = malloc(sizeof(*w)); /* one a stream, kept until the process ends */
        AURenderCallbackStruct silent = { silent_render, w };

        if (!w) return kAudio_MemFullError;
        w->proc = given->inputProc;
        w->context = given->inputProcRefCon;
        return AudioUnitSetProperty(unit, id, scope, element, &silent, sizeof(silent));
    }
    return AudioUnitSetProperty(unit, id, scope, element, data, size);
}
INTERPOSE(set_property, AudioUnitSetProperty);

/* a device has channels to record from only if this property says so */
static int asks_for_input(const AudioObjectPropertyAddress *address)
{
    return (address->mSelector == kAudioDevicePropertyStreamConfiguration &&
            address->mScope == kAudioObjectPropertyScopeInput) ||
           address->mSelector == kAudioHardwarePropertyDefaultInputDevice;
}

static OSStatus property_size(AudioObjectID object, const AudioObjectPropertyAddress *address, UInt32 qualifier_size,
                              const void *qualifier, UInt32 *size)
{
    if (asks_for_input(address)) return kAudioHardwareUnknownPropertyError;
    return AudioObjectGetPropertyDataSize(object, address, qualifier_size, qualifier, size);
}
INTERPOSE(property_size, AudioObjectGetPropertyDataSize);

static OSStatus property(AudioObjectID object, const AudioObjectPropertyAddress *address, UInt32 qualifier_size,
                         const void *qualifier, UInt32 *size, void *data)
{
    if (asks_for_input(address)) return kAudioHardwareUnknownPropertyError;
    return AudioObjectGetPropertyData(object, address, qualifier_size, qualifier, size, data);
}
INTERPOSE(property, AudioObjectGetPropertyData);

/* MIDI music goes through a graph of its own */
static OSStatus graph_start(AUGraph graph) { return noErr; }
INTERPOSE(graph_start, AUGraphStart);

__attribute__((destructor)) static void say(void)
{
    if (frames_silenced)
        fprintf(stderr, "[silence] %d: %llu frames asked for and not heard, the loudest %.4f\n",
                getpid(), frames_silenced, loudest);
}
