/* A program with more code than the emulator's first buffer held.
 *
 * An emulator keeps its translations in one buffer. When that is full it
 * throws all of them away and starts over, and a game that is being played
 * stands still for it. This program writes 20000 functions of its own, about
 * 80 MB of x86 code, which is several times as much once translated, and:
 *
 *   1. calls each of them in order, so that their translations lie in order;
 *   2. walks through all of them by direct jumps that go far across the
 *      buffer each time, on one thread and then on eight at once;
 *   3. rewrites a hundred of them and walks again: a jump into code that has
 *      changed must arrive at the new code.
 *
 * Every walk returns a number that the same arithmetic in C has to agree with.
 */
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define COUNT 20000u
#define STEPS 680u
#define SIZE  4096u                             /* room for one function */
#define NEXT(i) (((i) + COUNT / 2 + 1) % COUNT) /* half the buffer away; visits all of them, COUNT / 2 + 1 is prime to COUNT */
#define THREADS 8

typedef unsigned (__fastcall *function)(unsigned x, unsigned left);
static unsigned char *code;
static unsigned changed[COUNT];                 /* how often a function was rewritten */

static unsigned constant(unsigned i, unsigned step) { return (i * 2654435761u) ^ (step * 40503u) ^ (changed[i] * 0x10001u); }

static unsigned char *put32(unsigned char *p, unsigned v) { memcpy(p, &v, 4); return p + 4; }

/* x in ecx, functions left in edx: eax = ecx; arithmetic; if (!--edx) return eax; ecx = eax; jump to the next */
static void write_function(unsigned i)
{
    unsigned char *start = code + (size_t)i * SIZE, *p = start;

    *p++ = 0x89; *p++ = 0xc8;                                       /* mov eax, ecx */
    for (unsigned s = 0; s < STEPS; s++) {
        if (s % 2) { *p++ = 0x05; p = put32(p, constant(i, s)); }   /* add eax, constant */
        else { *p++ = 0x69; *p++ = 0xc0; p = put32(p, constant(i, s) | 1); } /* imul eax, eax, constant */
        if (s % 8 == 7) { *p++ = 0xc1; *p++ = 0xc0; *p++ = 7; }     /* rol eax, 7 */
    }
    *p++ = 0xff; *p++ = 0xca;                                       /* dec edx */
    *p++ = 0x75; *p++ = 0x01; *p++ = 0xc3;                          /* jnz over the next; ret */
    *p++ = 0x89; *p++ = 0xc1;                                       /* mov ecx, eax */
    *p++ = 0xe9; p = put32(p, (unsigned)(code + (size_t)NEXT(i) * SIZE - (p + 4))); /* jmp */
}

static unsigned expected(unsigned i, unsigned x, unsigned left)
{
    for (;; i = NEXT(i)) {
        for (unsigned s = 0; s < STEPS; s++) {
            if (s % 2) x += constant(i, s); else x *= constant(i, s) | 1;
            if (s % 8 == 7) x = x << 7 | x >> 25;
        }
        if (!--left) return x;
    }
}

static double now_ms(void)
{
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    return 1000.0 * counter.QuadPart / frequency.QuadPart;
}

struct walk { unsigned first, result; };

static DWORD WINAPI walk(void *arg)
{
    struct walk *w = arg;
    for (int round = 0; round < 3; round++) w->result = ((function)(code + (size_t)w->first * SIZE))(round, COUNT);
    return 0;
}

static int walks(const char *what, unsigned threads)
{
    struct walk w[THREADS];
    HANDLE handles[THREADS];
    double start = now_ms();
    int wrong = 0;

    for (unsigned t = 0; t < threads; t++) {
        w[t].first = t * 2311;
        handles[t] = CreateThread(NULL, 0, walk, &w[t], 0, NULL);
    }
    WaitForMultipleObjects(threads, handles, TRUE, INFINITE);
    start = now_ms() - start;
    for (unsigned t = 0; t < threads; t++) {
        CloseHandle(handles[t]);
        wrong += w[t].result != expected(w[t].first, 2, COUNT);
    }
    printf("%-44s %8.1f ms  %s\n", what, start, wrong ? "WRONG" : "right");
    return wrong;
}

int main(void)
{
    int wrong = 0, bad = 0;
    double start;

    code = VirtualAlloc(NULL, (size_t)COUNT * SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!code) return printf("no memory\n"), 1;
    for (unsigned i = 0; i < COUNT; i++) write_function(i);
    FlushInstructionCache(GetCurrentProcess(), code, (size_t)COUNT * SIZE);

    start = now_ms();
    for (unsigned i = 0; i < COUNT; i++) bad += ((function)(code + (size_t)i * SIZE))(i, 1) != expected(i, i, 1);
    printf("%-44s %8.1f ms  %s\n", "20000 functions, each for the first time", now_ms() - start, bad ? "WRONG" : "right");
    wrong += bad != 0;
    wrong += walks("by far jumps, one thread", 1);
    wrong += walks("the same again", 1);
    wrong += walks("by far jumps, eight threads", THREADS);

    for (unsigned i = 0; i < COUNT; i += COUNT / 100) {
        changed[i]++;
        write_function(i);
        FlushInstructionCache(GetCurrentProcess(), code + (size_t)i * SIZE, SIZE);
    }
    wrong += walks("a hundred functions rewritten, one thread", 1);
    wrong += walks("the same, eight threads", THREADS);
    return wrong != 0;
}
