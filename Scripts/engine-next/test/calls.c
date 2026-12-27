/* What one call costs between a 64-bit x86 program and Windows, whose DLLs are
 * ARM64EC code in this engine: the way there and back is FEX's to pay. Build
 * with -DDLL for the DLL of its own that does nothing, so that the first lines
 * are the crossing alone. Best of three rounds. */
#include <windows.h>
#ifdef DLL
__declspec(dllexport) int nothing(int a) { return a + 1; }
__declspec(dllexport) int call_back(int (*f)(int), int n) { int s = 0; for (int i = 0; i < n; i++) s += f(i); return s; }
#else
#include <math.h>
#include <stdio.h>
#include <string.h>
__declspec(dllimport) int nothing(int);
__declspec(dllimport) int call_back(int (*)(int), int);
__attribute__((noinline)) static int callback(int a) { return a ^ 3; }

static double now(void)
{
    LARGE_INTEGER time, frequency;
    QueryPerformanceCounter(&time); QueryPerformanceFrequency(&frequency);
    return time.QuadPart * 1e9 / frequency.QuadPart;
}

#define N 2000000
#define TIME(name, calls, body) do { double best = 1e18; \
    for (int round = 0; round < 3; round++) { double start = now(); body; double took = now() - start; if (took < best) best = took; } \
    printf("%s\t%.1f\n", name, best / ((double)N * (calls))); fflush(stdout); } while (0)
#define LOOP(name, calls, body) TIME(name, calls, for (int i = 0; i < N; i++) { body; })

int main(void)
{
    static char from[4096], to[4096];
    volatile int x = 0; volatile float y = 1; volatile size_t small = 64, large = 4096; void *volatile p;
    CRITICAL_SECTION section; SRWLOCK lock = SRWLOCK_INIT; LARGE_INTEGER time;
    DWORD slot = TlsAlloc(); HANDLE heap = GetProcessHeap();
    InitializeCriticalSection(&section);

    LOOP("an empty function", 1, x = nothing(x));
    TIME("Windows calls the program", 1, x = call_back(callback, N));
    LOOP("SetLastError", 1, SetLastError(i));
    LOOP("GetLastError", 1, x = GetLastError());
    LOOP("TlsGetValue", 1, p = TlsGetValue(slot));
    LOOP("critical section, free", 2, EnterCriticalSection(&section); LeaveCriticalSection(&section));
    LOOP("SRW lock, free", 2, AcquireSRWLockExclusive(&lock); ReleaseSRWLockExclusive(&lock));
    LOOP("HeapAlloc and HeapFree", 2, p = HeapAlloc(heap, 0, 64); HeapFree(heap, 0, p));
    LOOP("memcpy, 64 bytes", 1, memcpy(to, from, small));
    LOOP("memcpy, 4 KB", 1, memcpy(to, from, large));
    LOOP("sinf", 1, y = sinf(y));
    LOOP("QueryPerformanceCounter", 1, QueryPerformanceCounter(&time));
    return 0;
}
#endif
