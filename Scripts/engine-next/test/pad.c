/* A game controller that isn't there, so that everything behind macOS's own
 * detection can be tested without a hand on a real one: SDL2, Wine's driver
 * and the ways a Windows program asks (controller.c).
 *
 * SDL2 lets a library of another build take its place, function by function
 * (SDL_DYNAMIC_API=<this library>). Here the engine's own SDL2 keeps all of
 * them but SDL_Init, which also starts a thread that plugs in what PAD_STATE
 * (pad.h) says. So nothing of the engine is changed for the test.
 *
 * run-controller.sh builds it, for ARM64 and x86_64. */

#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "SDL.h"
#include "SDL_shape.h"
#include "SDL_syswm.h"
#include "SDL_vulkan.h"

#include "pad.h"

/* SDL's table has one function after the other, in this order. */
enum
{
#define SDL_DYNAPI_PROC(result, name, parameters, arguments, returns) slot_##name,
#include "SDL_dynapi_procs.h"
#undef SDL_DYNAPI_PROC
    slots
};
static void *sdl[slots];
#define SDL(name) ((typeof(&name))sdl[slot_##name])

static struct pad *pad;
static SDL_JoystickID instance = -1;

static void SDLCALL update(void *unused)
{
    SDL_Joystick *joystick = SDL(SDL_JoystickFromInstanceID)(instance);

    if (!joystick) return;
    for (int i = 0; i <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT; i++)
        SDL(SDL_JoystickSetVirtualButton)(joystick, i, pad->buttons >> i & 1);
    for (int i = 0; i < PAD_AXES; i++)
    {
        /* A trigger is an axis like the others down here, from end to end. */
        int value = pad->axes[i];
        if (i >= SDL_CONTROLLER_AXIS_TRIGGERLEFT) value = value >= 32767 ? 32767 : value * 2 - 32768;
        SDL(SDL_JoystickSetVirtualAxis)(joystick, i, value);
    }
    pad->opened = pad->attached;
}

static int SDLCALL vibrate(void *unused, Uint16 low, Uint16 high)
{
    pad->vibration = (unsigned int)low << 16 | high;
    pad->vibrations++;
    return 0;
}

static int SDLCALL vibrate_triggers(void *unused, Uint16 left, Uint16 right)
{
    pad->triggers = (unsigned int)left << 16 | right;
    return 0;
}

static void *plug(void *unused)
{
    for (;; usleep(1000))
    {
        unsigned int wanted = pad->plugged;

        if (wanted == pad->attached) continue;
        SDL(SDL_LockJoysticks)();
        if (instance != -1)
        {
            for (int i = SDL(SDL_NumJoysticks)() - 1; i >= 0; i--)
                if (SDL(SDL_JoystickGetDeviceInstanceID)(i) == instance) SDL(SDL_JoystickDetachVirtual)(i);
            instance = -1;
        }
        if (wanted)
        {
            SDL_VirtualJoystickDesc desc =
            {
                .version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION,
                .type = SDL_JOYSTICK_TYPE_GAMECONTROLLER,
                .naxes = PAD_AXES,
                .nbuttons = SDL_CONTROLLER_BUTTON_DPAD_RIGHT + 1,
                .vendor_id = wanted >> 16,
                .product_id = wanted,
                .name = "Test controller",
                .Update = update,
                .Rumble = vibrate,
                .RumbleTriggers = vibrate_triggers,
            };
            int index = SDL(SDL_JoystickAttachVirtualEx)(&desc);
            if (index >= 0) instance = SDL(SDL_JoystickGetDeviceInstanceID)(index);
        }
        pad->opened = 0;
        pad->attached = wanted;
        SDL(SDL_UnlockJoysticks)();
    }
    return NULL;
}

static int SDLCALL init(Uint32 flags)
{
    const char *state = getenv("PAD_STATE");
    int fd = state ? open(state, O_RDWR) : -1, result = SDL(SDL_Init)(flags);
    pthread_t thread;

    if (result || fd == -1) return result;
    pad = mmap(NULL, sizeof(*pad), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (pad == MAP_FAILED) return result;
    pad->attached = pad->opened = 0;
    pad->loaded = getpid();
    pthread_create(&thread, NULL, plug, NULL);
    return result;
}

/* What SDL calls instead of filling its table itself. */
__attribute__((visibility("default"))) Sint32 SDL_DYNAPI_entry(Uint32 version, void *table, Uint32 size)
{
    Sint32 (*fill)(Uint32, void *, Uint32);
    Dl_info caller;

    if (size != sizeof(sdl) || !dladdr(__builtin_return_address(0), &caller)) return -1;
    fill = dlsym(dlopen(caller.dli_fname, RTLD_LAZY | RTLD_NOLOAD), "SDL_DYNAPI_entry");
    if (!fill || fill == SDL_DYNAPI_entry || fill(version, sdl, size) < 0) return -1;
    memcpy(table, sdl, size);
    ((void **)table)[slot_SDL_Init] = init;
    return 0;
}
