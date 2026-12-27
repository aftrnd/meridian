/* How fast code runs once it is translated.
 *
 * One Windows program, the same file run in different engines, so what differs
 * is the translator and the Windows layer under it. Each kernel is the kind of
 * work a game's own code does. It is run once to warm up, then ROUNDS times;
 * the best time is printed with a checksum, which must be the same everywhere.
 * Built for ARM64 as well, the same source shows what this Mac does with no
 * translation at all.
 *
 * Output, tab separated: kernel, best milliseconds, checksum.
 */
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__x86_64__) || defined(__i386__)
#define X86 1
#include <immintrin.h>
#include <cpuid.h>
#endif

#ifndef ROUNDS
#define ROUNDS 7
#endif
#define NOINLINE __attribute__((noinline))

static uint32_t random32(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return *state = x;
}

/* ---- plain integer work: shifts, multiplies, unpredictable branches */
static NOINLINE uint64_t integer(void)
{
    uint32_t state = 2463534242u, count = 0;
    uint64_t hash = 14695981039346656037ull;
    for (int i = 0; i < 20000000; i++)
    {
        uint32_t x = random32(&state);
        if (x & 0x400) hash = (hash ^ x) * 1099511628211ull;
        else if (x & 0x20) hash += x >> 3;
        else count++;
    }
    return hash ^ count;
}

/* ---- scalar floating point in SSE registers: a small n-body step */
static NOINLINE uint64_t scalar_float(void)
{
    static float p[64][3], v[64][3];
    uint32_t state = 1;
    for (int i = 0; i < 64; i++) for (int k = 0; k < 3; k++) { p[i][k] = (random32(&state) & 1023) / 64.0f; v[i][k] = 0; }
    for (int step = 0; step < 2500; step++)
    {
        for (int i = 0; i < 64; i++)
        {
            float ax = 0, ay = 0, az = 0;
            for (int j = 0; j < 64; j++)
            {
                float dx = p[j][0] - p[i][0], dy = p[j][1] - p[i][1], dz = p[j][2] - p[i][2];
                float d = dx * dx + dy * dy + dz * dz + 0.25f;
                float s = 1.0f / (d * sqrtf(d));
                ax += dx * s; ay += dy * s; az += dz * s;
            }
            v[i][0] += ax * 0.001f; v[i][1] += ay * 0.001f; v[i][2] += az * 0.001f;
        }
        for (int i = 0; i < 64; i++) for (int k = 0; k < 3; k++) p[i][k] += v[i][k] * 0.001f;
    }
    float sum = 0;
    for (int i = 0; i < 64; i++) sum += p[i][0] + p[i][1] + p[i][2];
    uint32_t bits; memcpy(&bits, &sum, 4);
    return bits;
}

/* ---- packed SSE: 4x4 matrix products, the core of skinning and transforms */
typedef float float4 __attribute__((vector_size(16)));
static NOINLINE uint64_t packed_float(void)
{
    static float4 a[256][4], b[256][4], c[256][4];
    uint32_t state = 7;
    for (int i = 0; i < 256; i++) for (int r = 0; r < 4; r++) for (int k = 0; k < 4; k++)
    { a[i][r][k] = (random32(&state) & 255) / 256.0f; b[i][r][k] = (random32(&state) & 255) / 256.0f; }
    for (int step = 0; step < 12000; step++)
    {
        for (int i = 0; i < 256; i++) for (int r = 0; r < 4; r++)
        {
            float4 row = a[i][r];
            c[i][r] = __builtin_shufflevector(row, row, 0, 0, 0, 0) * b[i][0] + __builtin_shufflevector(row, row, 1, 1, 1, 1) * b[i][1]
                    + __builtin_shufflevector(row, row, 2, 2, 2, 2) * b[i][2] + __builtin_shufflevector(row, row, 3, 3, 3, 3) * b[i][3];
        }
        a[step & 255][0] = c[(step + 1) & 255][0] * 0.25f;
    }
    float sum = 0;
    for (int i = 0; i < 256; i++) for (int k = 0; k < 4; k++) sum += c[i][1][k] + c[i][3][k];
    uint32_t bits; memcpy(&bits, &sum, 4);
    return bits;
}

/* ---- many small calls through pointers: what C++ virtual methods compile to */
typedef uint32_t (*method)(uint32_t);
static NOINLINE uint32_t m0(uint32_t x) { return x * 3 + 1; }
static NOINLINE uint32_t m1(uint32_t x) { return x ^ (x >> 5); }
static NOINLINE uint32_t m2(uint32_t x) { return x + (x << 7); }
static NOINLINE uint32_t m3(uint32_t x) { return (x << 11) | (x >> 21); }
static NOINLINE uint32_t m4(uint32_t x) { return x - 0x9e3779b9u; }
static NOINLINE uint32_t m5(uint32_t x) { return ~x * 5; }
static NOINLINE uint32_t m6(uint32_t x) { return x ^ 0x5bd1e995u; }
static NOINLINE uint32_t m7(uint32_t x) { return x * x + 7; }
static method volatile methods[] = { m0, m1, m2, m3, m4, m5, m6, m7 };
static NOINLINE uint64_t virtual_calls(void)
{
    uint32_t x = 12345;
    for (int i = 0; i < 20000000; i++) x = methods[(x >> 4) & 7](x + i);
    return x;
}

/* ---- calls and returns, deep */
static NOINLINE uint32_t fib(uint32_t n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
static NOINLINE uint64_t recursion(void) { return fib(36); }

/* ---- loads and stores all over a 32 MB heap: entities, lists, hash tables.
 *      On ARM every one of them has to keep x86's memory order. */
struct node { uint32_t next, value; float x, y, z, w; uint32_t pad[2]; };
static NOINLINE uint64_t memory(void)
{
    enum { COUNT = 1 << 20 };
    static struct node *nodes;
    uint32_t state = 99, at = 0;
    if (!nodes) nodes = malloc(COUNT * sizeof(*nodes));
    for (uint32_t i = 0; i < COUNT; i++)
        nodes[i] = (struct node){ (i * 2654435761u + 12345) & (COUNT - 1), random32(&state), 1, 2, 3, 4, { 0, 0 } };
    for (int i = 0; i < 4000000; i++)
    {
        struct node *n = &nodes[at];
        n->x += n->y; n->value += at; n->z = n->w - n->x;
        at = (n->next ^ (n->value & 0xff)) & (COUNT - 1);
    }
    return at ^ nodes[at].value;
}

/* ---- small hot objects updated in place, all in cache: store-heavy */
static NOINLINE uint64_t stores(void)
{
    static uint32_t grid[128 * 128];
    uint32_t state = 5;
    for (int i = 0; i < 128 * 128; i++) grid[i] = random32(&state);
    for (int step = 0; step < 400; step++)
        for (int y = 1; y < 127; y++) for (int x = 1; x < 127; x++)
        {
            uint32_t *c = &grid[y * 128 + x];
            uint32_t n = c[-1] + c[1] + c[-128] + c[128];
            *c = (n & 4) ? n >> 2 : *c + (n & 3);
        }
    uint64_t sum = 0;
    for (int i = 0; i < 128 * 128; i++) sum += grid[i];
    return sum;
}

/* ---- sorting: compares, swaps, hard to predict */
static int compare(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return (x > y) - (x < y); }
static NOINLINE void sort_range(uint32_t *a, int lo, int hi)
{
    while (lo < hi)
    {
        uint32_t pivot = a[(lo + hi) / 2]; int i = lo, j = hi;
        while (i <= j)
        {
            while (compare(&a[i], &pivot) < 0) i++;
            while (compare(&a[j], &pivot) > 0) j--;
            if (i <= j) { uint32_t t = a[i]; a[i++] = a[j]; a[j--] = t; }
        }
        if (j - lo < hi - i) { sort_range(a, lo, j); lo = i; } else { sort_range(a, i, hi); hi = j; }
    }
}
static NOINLINE uint64_t sorting(void)
{
    enum { COUNT = 1000000 };
    static uint32_t a[COUNT];
    uint32_t state = 31337;
    for (int i = 0; i < COUNT; i++) a[i] = random32(&state);
    sort_range(a, 0, COUNT - 1);
    return (uint64_t)a[1000] << 32 | a[COUNT / 2];
}

/* ---- the C runtime's math and memory calls, which go into the engine's DLLs */
static NOINLINE uint64_t runtime_math(void)
{
    float sum = 0;
    for (int i = 0; i < 4000000; i++) { float x = (i & 4095) * 0.001f; sum += sinf(x) * cosf(x) + powf(x + 1.0f, 0.3f); }
    return (uint64_t)(sum / 1000.0f);     /* the last bits belong to each runtime */
}
static NOINLINE uint64_t runtime_memcpy(void)
{
    static char from[1 << 20], to[1 << 20];
    uint64_t sum = 0;
    memset(from, 42, sizeof(from)); memset(to, 0, sizeof(to));
    for (int i = 0; i < 400000; i++) { size_t n = 64 + (i * 37 & 4095); memcpy(to + (i & 63), from + (i & 31), n); sum += to[n]; }
    for (int i = 0; i < 1500; i++) { memcpy(to, from, sizeof(to)); sum += to[i]; }
    return sum;
}

/* ---- the smallest calls into Windows: nearly all of the time is the crossing */
static NOINLINE uint64_t windows_calls(void)
{
    uint64_t sum = 0;
    for (int i = 0; i < 2000000; i++) { SetLastError(i); sum += GetLastError(); }
    return sum;
}

/* ---- locks: taken with no one else waiting, and passed between two threads */
static NOINLINE uint64_t locks(void)
{
    static CRITICAL_SECTION section; static int ready; static volatile LONG counter;
    if (!ready) { InitializeCriticalSection(&section); ready = 1; }
    counter = 0;
    for (int i = 0; i < 4000000; i++) { EnterCriticalSection(&section); InterlockedIncrement(&counter); LeaveCriticalSection(&section); }
    return counter;
}
static HANDLE ping, pong;
enum { PASSES = 10000 };
static DWORD WINAPI answer(void *arg) { for (int i = 0; i < PASSES; i++) { WaitForSingleObject(ping, INFINITE); SetEvent(pong); } return 0; }
static NOINLINE uint64_t events(void)
{
    ping = CreateEventW(NULL, FALSE, FALSE, NULL); pong = CreateEventW(NULL, FALSE, FALSE, NULL);
    HANDLE thread = CreateThread(NULL, 0, answer, NULL, 0, NULL);
    for (int i = 0; i < PASSES; i++) { SetEvent(ping); WaitForSingleObject(pong, INFINITE); }
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread); CloseHandle(ping); CloseHandle(pong);
    return PASSES;
}

/* ---- eight threads at once, each with its own work */
static DWORD WINAPI job(void *arg)
{
    uint32_t x = (uint32_t)(uintptr_t)arg, n = 0; float f = 1;
    for (int i = 0; i < 12000000; i++) { x = methods[(x >> 4) & 7](x + i); if (x & 64) f = f * 0.999f + 0.5f; else n += x; }
    return n + (f > 0);
}
static NOINLINE uint64_t threads(void)
{
    HANDLE h[8]; DWORD code; uint64_t sum = 0;
    for (int i = 0; i < 8; i++) h[i] = CreateThread(NULL, 0, job, (void *)(uintptr_t)(i + 1), 0, NULL);
    WaitForMultipleObjects(8, h, TRUE, INFINITE);
    for (int i = 0; i < 8; i++) { GetExitCodeThread(h[i], &code); sum += code; CloseHandle(h[i]); }
    return sum;
}

#ifdef X86
/* ---- x87, the old floating point: 32-bit games from before about 2008 */
static NOINLINE uint64_t x87(void)
{
    long double x = 0.5L, sum = 0;
    for (int i = 0; i < 4000000; i++) { x = 3.75L * x * (1.0L - x); sum += x * 0.5L + 1.0L / (x + 1.0L); }
    return (uint64_t)sum;
}

/* ---- AVX2 with FMA, if the engine offers it: newer engines' math */
__attribute__((target("avx2,fma"))) static NOINLINE uint64_t avx2(void)
{
    static float a[4096] __attribute__((aligned(32))), b[4096] __attribute__((aligned(32)));
    for (int i = 0; i < 4096; i++) { a[i] = (i & 255) / 256.0f; b[i] = (i & 127) / 128.0f; }
    __m256 k = _mm256_set1_ps(0.5f);
    for (int step = 0; step < 40000; step++)
        for (int i = 0; i < 4096; i += 8)
            _mm256_store_ps(a + i, _mm256_fmadd_ps(_mm256_load_ps(a + i), k, _mm256_load_ps(b + i)));
    float sum = 0;
    for (int i = 0; i < 4096; i++) sum += a[i];
    uint32_t bits; memcpy(&bits, &sum, 4);
    return bits;
}
static int has_avx2(void)
{
    unsigned a, b, c, d;
    if (!__get_cpuid_count(7, 0, &a, &b, &c, &d) || !(b & (1 << 5))) return 0;
    return __get_cpuid(1, &a, &b, &c, &d) && (c & (1 << 12)) && (c & (1 << 27));
}
#endif

static void measure(const char *name, uint64_t (*function)(void))
{
    uint64_t (*volatile kernel)(void) = function;      /* so the compiler can't reuse an answer */
    LARGE_INTEGER start, end, frequency;
    double best = 1e9;
    uint64_t sum = kernel(), again;
    int same = 1;

    QueryPerformanceFrequency(&frequency);
    for (int i = 0; i < ROUNDS; i++)
    {
        QueryPerformanceCounter(&start);
        again = kernel();
        QueryPerformanceCounter(&end);
        double ms = 1000.0 * (end.QuadPart - start.QuadPart) / frequency.QuadPart;
        if (ms < best) best = ms;
        same &= again == sum;
    }
    printf("%s\t%.2f\t%016llx%s\n", name, best, (unsigned long long)sum, same ? "" : "\tNOT THE SAME EVERY TIME");
    fflush(stdout);
}

int main(void)
{
#ifndef FLOAT_ONLY
    measure("integer", integer);
#endif
    measure("scalar float", scalar_float);
    measure("packed float (SSE)", packed_float);
#ifndef FLOAT_ONLY
    measure("calls through pointers", virtual_calls);
    measure("calls and returns", recursion);
    measure("memory, 32 MB", memory);
    measure("stores, in cache", stores);
    measure("sorting", sorting);
#endif
#ifdef X86
    measure("x87 float", x87);
#endif
#ifndef FLOAT_ONLY
#ifdef X86
    if (has_avx2()) measure("AVX2 and FMA", avx2);
#endif
    measure("8 threads", threads);
    measure("runtime: sin, cos, pow", runtime_math);
    measure("runtime: memcpy", runtime_memcpy);
    measure("4 million Windows calls", windows_calls);
    measure("locks, no waiting", locks);
    measure("events between threads", events);
#endif
    return 0;
}
