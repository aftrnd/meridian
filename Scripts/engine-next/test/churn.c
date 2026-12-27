/* Threads that start and end all the time, the way game engines and their
 * runtimes do at start and at exit. Every start and every end runs the
 * program's own x86 code under Wine's loader lock (a TLS callback), so FEX
 * compiles and locks while threads come and go. A hang here is a lock inside
 * the emulator that nobody will ever release.
 *
 * Each thread starts the one that follows it and ends, so that every end falls
 * together with a start: memory the one gives back is what the other gets.
 *
 *   churn <threads in a row> <rows at once> [1 = also make and drop executable memory]
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static int with_code;
static volatile LONG notified;

static void NTAPI on_thread(void *module, DWORD reason, void *reserved)
{
    InterlockedIncrement(&notified);
}
#ifdef _WIN64
__attribute__((section(".CRT$XLB"), used)) static PIMAGE_TLS_CALLBACK callback = on_thread;
extern int _tls_used;
int *keep_tls = &_tls_used;
#endif

static int wrong(void)
{
    /* mov eax, <number>; ret: new code in new memory, then gone again */
    unsigned char code[] = { 0xb8, 0, 0, 0, 0, 0xc3 };
    unsigned int i, sum = 0;

    for (i = 0; i < 4; i++)
    {
        unsigned char *mem = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!mem) return 1;
        *(unsigned int *)(code + 1) = i + 1;
        memcpy(mem, code, sizeof(code));
        FlushInstructionCache(GetCurrentProcess(), mem, sizeof(code));
        sum += ((unsigned int (*)(void))mem)();
        VirtualFree(mem, 0, MEM_RELEASE);
    }
    return sum != 10;
}

static volatile LONG bad, rows_left;
static HANDLE done;

static DWORD WINAPI worker(void *arg)
{
    ULONG_PTR left = (ULONG_PTR)arg;
    HANDLE next = NULL;

    if (with_code && wrong()) InterlockedIncrement(&bad);
    if (left > 1)
    {
        if ((next = CreateThread(NULL, 0, worker, (void *)(left - 1), 0, NULL))) CloseHandle(next);
        else InterlockedIncrement(&bad);
    }
    if (!next && !InterlockedDecrement(&rows_left)) SetEvent(done);
    return 0;
}

int main(int argc, char **argv)
{
    int length = argc > 1 ? atoi(argv[1]) : 64, rows = argc > 2 ? atoi(argv[2]) : 8, i;

    with_code = argc > 3 && atoi(argv[3]);
    rows_left = rows;
    done = CreateEventW(NULL, TRUE, FALSE, NULL);
    for (i = 0; i < rows; i++)
    {
        HANDLE first = CreateThread(NULL, 0, worker, (void *)(ULONG_PTR)length, 0, NULL);
        if (first) CloseHandle(first);
        else return 2;
    }
    WaitForSingleObject(done, INFINITE);
    printf("%d threads came and went, %ld wrong, %ld notifications\n", length * rows, (long)bad, (long)notified);
    return bad != 0;
}
