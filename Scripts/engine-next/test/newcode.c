/* What code costs the first time it runs.
 *
 * An emulator translates x86 code when it first runs and writes the
 * translation into memory it then executes. Here 20000 small functions, none
 * run before, are each called once (every call makes the emulator translate
 * one), then all again (nothing left to translate) and twenty times more:
 * half of them on one thread, the other half on eight threads at once. The
 * first-run times are the emulator's translating. The later ones are finding
 * the translation and running it; with eight threads they include starting
 * the threads, which each begin with empty tables.
 */
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>

#define F(n) static __attribute__((noinline)) unsigned f##n(unsigned x) \
    { x = x * ((n) * 2654435761u | 1) + (n) * 40503u; x ^= x >> ((n) % 13 + 1); return x + (n); }
#define T(n) f##n,
#define X10(M, p)    M(p##0) M(p##1) M(p##2) M(p##3) M(p##4) M(p##5) M(p##6) M(p##7) M(p##8) M(p##9)
#define X100(M, p)   X10(M, p##0) X10(M, p##1) X10(M, p##2) X10(M, p##3) X10(M, p##4) \
                     X10(M, p##5) X10(M, p##6) X10(M, p##7) X10(M, p##8) X10(M, p##9)
#define X1000(M, p)  X100(M, p##0) X100(M, p##1) X100(M, p##2) X100(M, p##3) X100(M, p##4) \
                     X100(M, p##5) X100(M, p##6) X100(M, p##7) X100(M, p##8) X100(M, p##9)
#define X10000(M, p) X1000(M, p##0) X1000(M, p##1) X1000(M, p##2) X1000(M, p##3) X1000(M, p##4) \
                     X1000(M, p##5) X1000(M, p##6) X1000(M, p##7) X1000(M, p##8) X1000(M, p##9)

X10000(F, 1) X10000(F, 2)                      /* f10000 ... f29999 */

typedef unsigned (*function)(unsigned);
static function volatile table[] = { X10000(T, 1) X10000(T, 2) };
#define COUNT (sizeof(table) / sizeof(table[0]))
#define THREADS 8

struct slice { unsigned first, count, result; };

static double now_ms(void)
{
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    return 1000.0 * counter.QuadPart / frequency.QuadPart;
}

static DWORD WINAPI run(void *arg)
{
    struct slice *slice = arg;
    unsigned x = 1;
    for (unsigned i = slice->first; i < slice->first + slice->count; i++) x = table[i](x);
    slice->result = x;
    return 0;
}

/* runs `count` functions from `first`, split over `threads`; returns the time */
static double timed(unsigned threads, unsigned first, unsigned count, unsigned *result)
{
    struct slice slices[THREADS];
    HANDLE handles[THREADS];
    double start = now_ms(), time;

    for (unsigned i = 0; i < threads; i++)
    {
        slices[i] = (struct slice){ first + i * (count / threads), count / threads, 0 };
        if (threads == 1) run(&slices[i]);
        else handles[i] = CreateThread(NULL, 0, run, &slices[i], 0, NULL);
    }
    if (threads > 1) WaitForMultipleObjects(threads, handles, TRUE, INFINITE);
    time = now_ms() - start;

    *result = 0;
    for (unsigned i = 0; i < threads; i++)
    {
        *result += slices[i].result;
        if (threads > 1) CloseHandle(handles[i]);
    }
    return time;
}

int main(void)
{
    const unsigned half = COUNT / 2;
    int failed = 0;

    for (unsigned part = 0; part < 2; part++)
    {
        unsigned threads = part ? THREADS : 1, first_result, second_result, result;
        double first = timed(threads, part * half, half, &first_result);
        double second = timed(threads, part * half, half, &second_result), later = second;
        for (unsigned i = 0; i < 20; i++) later = timed(threads, part * half, half, &result);

        printf("%u thread%s %u functions: first run %7.1f ms (%5.2f us each), second run %5.2f ms, later %5.2f ms%s\n",
               threads, threads > 1 ? "s," : ", ", half, first, 1000.0 * first / half, second, later,
               first_result == second_result ? "" : "  RESULTS DIFFER");
        failed |= first_result != second_result;
    }
    return failed;
}
