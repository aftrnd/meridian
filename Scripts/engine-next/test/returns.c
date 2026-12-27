/*
 * Does a call come back to the right place, and to the code that is there now?
 *
 * An emulator remembers where its calls come back to, so that a return needn't
 * look its translation up. What it remembers must not outlive the truth: here
 * the code after a call is changed, replaced or moved while the call is away,
 * by the same thread and by another, functions return to other places than
 * they were called from, skip their callers, and go deeper than the emulator
 * can remember. FEX handles code that a Mono runtime wrote differently (every
 * C# method of a Unity game), and knows one by the name of its library, so
 * this loads an empty one called mono.dll first (Dec 16 2026).
 *
 * "time" as an argument: what a call and its return take.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#ifdef RUNTIME
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved) { return TRUE; }
#else

typedef int (*function)(void);
#define PAGE 65536

static unsigned char *code, *place;      /* the generated code, and where the call under test comes back to */
static int number, failures;
static HANDLE go, done;

static unsigned char *put(unsigned char *p, const void *bytes, int count) { memcpy(p, bytes, count); return p + count; }
#define PUT(p, ...) (p = put(p, (const unsigned char[]){__VA_ARGS__}, sizeof((const unsigned char[]){__VA_ARGS__})))
static unsigned char *put_int(unsigned char *p, int value) { return put(p, &value, 4); }

static unsigned char *call(unsigned char *p, void *target, int direct)
{
    long long distance = (char *)target - (char *)p - 5;
    if (direct && distance == (int)distance) { PUT(p, 0xe8); return put_int(p, (int)distance); }
    if (sizeof(void *) == 8) PUT(p, 0x48);
    PUT(p, 0xb8);                        /* mov rax, target; call rax */
    p = put(p, &target, sizeof target);
    PUT(p, 0xff, 0xd0);
    return p;
}

static unsigned char *jump(unsigned char *p, void *target) { PUT(p, 0xe9); return put_int(p, (int)((char *)target - (char *)p - 4)); }
static unsigned char *enter(unsigned char *p) { if (sizeof(void *) == 8) PUT(p, 0x48); PUT(p, 0x83, 0xec, 0x28); return p; }
static unsigned char *leave(unsigned char *p) { if (sizeof(void *) == 8) PUT(p, 0x48); PUT(p, 0x83, 0xc4, 0x28, 0xc3); return p; }

/* code that answers n, in one of four shapes: eax = n; eax = ~~n; eax = n - 3 + 3; a jump to eax = n */
static void answer(unsigned char *p, int n, int shape)
{
    unsigned char bytes[64], *b = bytes;

    switch (shape)
    {
    case 1: PUT(b, 0xb8); b = put_int(b, ~n); PUT(b, 0xf7, 0xd0); break;
    case 2: PUT(b, 0xb8); b = put_int(b, n - 3); PUT(b, 0x83, 0xc0, 0x03); break;
    case 3: PUT(b, 0xeb, 0x05, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc);       /* and on to the next */
    default: PUT(b, 0xb8); b = put_int(b, n);
    }
    b = leave(b);
    memcpy(p, bytes, b - bytes);
}

static void check(const char *what, int wrong, int of)
{
    printf("    %s  %s: %d of %d wrong\n", wrong ? "WRONG" : "ok   ", what, wrong, of);
    if (wrong) failures++;
}

/* what the generated code calls: it changes the code it comes back to */
static int change_number(void) { memcpy(place + 1, &number, 4); return -1; }
static int change_code(void) { answer(place, number, number % 4); return -1; }
static int change_elsewhere(void) { SetEvent(go); WaitForSingleObject(done, INFINITE); return -1; }
static int change_memory(void)
{
    unsigned char *page = (unsigned char *)((ULONG_PTR)place & ~(ULONG_PTR)(PAGE - 1)), caller[64];
    int size = place - page;

    memcpy(caller, page, size);
    VirtualFree(page, PAGE, MEM_DECOMMIT);
    VirtualAlloc(page, PAGE, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    memcpy(page, caller, size);
    answer(place, number, number % 4);
    return -1;
}

static DWORD WINAPI writer(void *arg)
{
    while (WaitForSingleObject(go, INFINITE) == WAIT_OBJECT_0 && number) { answer(place, number, number % 4); SetEvent(done); }
    return 0;
}

static void changing(const char *what, function callee, int rounds, int direct)
{
    unsigned char *here = code + PAGE, *stub = code;             /* the callee is beyond a direct call's reach, perhaps */
    int wrong = 0;

    jump(call(enter(stub), callee, 0), stub + 64);
    leave(stub + 64);
    place = call(enter(here), stub, direct);
    answer(place, 0, 0);
    for (number = 1; number <= rounds; number++) if (((function)here)() != number) wrong++;
    check(what, wrong, rounds);
}

/* the callee returns 16 bytes further than it was called from, or not, in turn */
static void further(int direct)
{
    unsigned char *here = code + PAGE, *callee = code + 1024, *p = callee, *back;
    int wrong = 0;

    memset(here, 0xcc, 256);
    PUT(p, 0x85, 0xc9, 0x74, 0x05);                              /* test ecx,ecx; jz +5 */
    if (sizeof(void *) == 8) { PUT(p, 0x48, 0x83, 0x04, 0x24, 0x10, 0xc3); callee[3] = 5; }
    else { PUT(p, 0x83, 0x04, 0x24, 0x10, 0xc3); callee[3] = 4; }
    PUT(p, 0xc3, 0xc3);
    p = here;
    if (sizeof(void *) == 4) PUT(p, 0x8b, 0x4c, 0x24, 0x04);     /* mov ecx, [esp+4] */
    back = call(p, callee, direct);
    p = back; PUT(p, 0xb8); p = put_int(p, 1); PUT(p, 0xc3);
    p = back + 16; PUT(p, 0xb8); p = put_int(p, 2); PUT(p, 0xc3);
    for (int i = 0; i < 200000; i++) if (((int (*)(int))here)(i * 7 % 3 == 0) != (i * 7 % 3 == 0 ? 2 : 1)) wrong++;
    check(direct ? "returns further than the call" : "returns further than the call, through a register", wrong, 200000);
}

/* the callee throws its own return address away and returns for its caller: the caller's code after the call never runs */
static void skipping(void)
{
    unsigned char *here = code + PAGE, *callee = code + 2048, *p = callee;
    int wrong = 0;

    PUT(p, 0xb8); p = put_int(p, 77);
    if (sizeof(void *) == 8) PUT(p, 0x48);
    PUT(p, 0x83, 0xc4, sizeof(void *), 0xc3);                    /* add rsp, 8; ret */
    p = call(here, callee, 1); PUT(p, 0xb8); p = put_int(p, 1); PUT(p, 0xc3);
    for (int i = 0; i < 300000; i++) if (((function)here)() != 77) wrong++;
    check("a function that returns for its caller", wrong, 300000);
}

/* f(n) = n ? f(n - 1) + 1 : 0 */
static DWORD WINAPI deep(void *arg)
{
    unsigned char *here = code + PAGE + 4096, *p = here;
    static const int depths[] = { 10, 1000, 60000, 70000, 300000, 5 };
    int wrong = 0;

    if (sizeof(void *) == 4) PUT(p, 0x8b, 0x4c, 0x24, 0x04, 0xe8, 1, 0, 0, 0, 0xc3);   /* the argument, then the function */
    here = p;
    PUT(p, 0x31, 0xc0, 0x85, 0xc9, 0x74, 0x0a, 0xff, 0xc9);      /* xor eax,eax; test ecx,ecx; jz the end; dec ecx */
    p = call(p, here, 1); PUT(p, 0xff, 0xc0, 0xc3, 0xc3);        /* inc eax; ret */
    for (int i = 0; i < 6; i++) if (((int (*)(int))(code + PAGE + 4096))(depths[i]) != depths[i]) wrong++;
    if (arg) return wrong;
    check("deep recursion", wrong, 6);
    return 0;
}

static double milliseconds(void)
{
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now); QueryPerformanceFrequency(&frequency);
    return now.QuadPart * 1000.0 / frequency.QuadPart;
}

/* sixteen functions, each with a call of the same small one */
static void times(int direct)
{
    unsigned char *leaf = code + 4096, *p = leaf, *caller[16];
    double start;

    PUT(p, 0xff, 0xc0, 0xc3);
    for (int i = 0; i < 16; i++)
    {
        p = caller[i] = code + PAGE + 8192 + i * 256;
        p = call(enter(p), leaf, direct); PUT(p, 0xff, 0xc0); leave(p);
    }
    for (int round = 0; round < 3; round++)
    {
        start = milliseconds();
        for (int i = 0; i < 20000000; i++) ((function)caller[(i ^ i >> 4) & 15])();
    }
    printf("    %5.2f ns  two calls and their returns%s\n", (milliseconds() - start) / 20, direct ? "" : ", one through a register");
}

int main(int argc, char **argv)
{
    char path[MAX_PATH];
    HANDLE thread, crowd[8];
    DWORD wrong, all = 0;

    GetModuleFileNameA(NULL, path, sizeof path - 20);
    strcpy(strrchr(path, '\\') + 1, sizeof(void *) == 8 ? "mono-64\\mono.dll" : "mono-32\\mono.dll");
    if (!LoadLibraryA(path)) { printf("    WRONG  no %s\n", path); return 1; }
    code = VirtualAlloc(NULL, 4 * PAGE, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (argc > 1) { times(1); times(0); return 0; }

    for (int direct = 1; direct >= 0; direct--)
    {
        changing(direct ? "a number after the call" : "a number after the call, through a register", change_number, 3000, direct);
        changing(direct ? "the code after the call" : "the code after the call, through a register", change_code, 3000, direct);
        changing(direct ? "the memory under the caller" : "the memory under the caller, through a register", change_memory, 500, direct);
        go = CreateEventA(NULL, FALSE, FALSE, NULL); done = CreateEventA(NULL, FALSE, FALSE, NULL);
        thread = CreateThread(NULL, 0, writer, NULL, 0, NULL);
        changing(direct ? "the code after the call, by another thread" : "the code after the call, through a register, by another thread", change_elsewhere, 1000, direct);
        number = 0; SetEvent(go); WaitForSingleObject(thread, INFINITE);
        further(direct);
    }
    skipping();
    thread = CreateThread(NULL, 64 << 20, deep, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    WaitForSingleObject(thread, INFINITE);
    for (int i = 0; i < 8; i++) crowd[i] = CreateThread(NULL, 64 << 20, deep, (void *)1, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    for (int i = 0; i < 8; i++) { WaitForSingleObject(crowd[i], INFINITE); GetExitCodeThread(crowd[i], &wrong); all += wrong; }
    check("deep recursion on eight threads", all, 48);
    return failures != 0;
}
#endif
