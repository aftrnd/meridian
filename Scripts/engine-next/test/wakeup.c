/*
 * Does a thread that waits for a lock always get it when its turn comes?
 *
 * New threads fight over one lock while others write code and run it, which
 * keeps the emulator's own locks busy. In a 32-bit program the emulator works
 * on the same thread as the program's wait, between its steps too, and once
 * took the wake-up for its own (Dec 16 2026). The lock here is a critical
 * section: Wine looks again after five seconds, so a lost wake-up shows as a
 * round that takes that long. Other waits would never end.
 */
#include <windows.h>
#include <stdio.h>

#define ROUNDS  400
#define THREADS 8
#define TURNS   20
#define WRITERS 4

static CRITICAL_SECTION lock;
static volatile LONG stop;
static int counter;

/* a function nobody has seen yet, again and again: mov eax, n; ret */
static DWORD WINAPI write_code(void *arg)
{
    unsigned char *code = VirtualAlloc(NULL, 65536, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);

    for (int n = 1; !stop; n++)
    {
        unsigned char *here = code + n % 1024 * 64;
        here[0] = 0xb8; memcpy(here + 1, &n, 4); here[5] = 0xc3;
        FlushInstructionCache(GetCurrentProcess(), here, 6);
        if (((int (*)(void))here)() != n) { printf("    WRONG  ran old code\n"); ExitProcess(1); }
    }
    return 0;
}

static DWORD WINAPI take_turns(void *arg)
{
    for (int i = 0; i < TURNS; i++)
    {
        EnterCriticalSection(&lock);
        counter++;
        LeaveCriticalSection(&lock);
    }
    return 0;
}

int main(void)
{
    HANDLE writers[WRITERS], threads[THREADS];
    int lost = 0;
    DWORD longest = 0;

    InitializeCriticalSection(&lock);
    for (int i = 0; i < WRITERS; i++) writers[i] = CreateThread(NULL, 0, write_code, NULL, 0, NULL);
    for (int r = 0; r < ROUNDS && lost < 3; r++)
    {
        DWORD start = GetTickCount(), took;
        for (int i = 0; i < THREADS; i++) threads[i] = CreateThread(NULL, 0, take_turns, NULL, 0, NULL);
        WaitForMultipleObjects(THREADS, threads, TRUE, INFINITE);
        took = GetTickCount() - start;
        if (took > longest) longest = took;
        if (took > 4000) lost++;
        for (int i = 0; i < THREADS; i++) CloseHandle(threads[i]);
    }
    stop = 1;
    WaitForMultipleObjects(WRITERS, writers, TRUE, INFINITE);
    printf("    %s  %d lost wake-ups, longest round %lu ms\n", lost ? "WRONG" : "ok   ", lost, longest);
    return lost != 0;
}
