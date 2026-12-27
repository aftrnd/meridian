/* What pad.c (the stand-in for a controller, on the Mac side) and controller.c
 * (the Windows program that asks for it) say to each other, in a file both of
 * them map. */

#define PAD_AXES 6

struct pad
{
    /* The program's side: what is plugged in, and what is held on it. The
     * buttons and axes are counted as SDL counts them (SDL_GameControllerButton
     * and SDL_GameControllerAxis: a stick is -32768 to 32767, right and down
     * positive, a trigger 0 to 32767). */
    volatile unsigned int plugged;      /* vendor << 16 | product, or 0 */
    volatile unsigned int buttons;
    volatile int axes[PAD_AXES];

    /* The controller's side. */
    volatile unsigned int loaded;       /* the library is in Wine's driver */
    volatile unsigned int attached;     /* what SDL has now, as plugged */
    volatile unsigned int opened;       /* and Wine reads it */
    volatile unsigned int vibrations;   /* how often a vibration came */
    volatile unsigned int vibration;    /* the last one, low << 16 | high */
    volatile unsigned int triggers;     /* and in the triggers, left << 16 | right */
};
