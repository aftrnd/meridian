/*
 * Is the old floating-point unit (x87) right to the last bit, and how fast?
 *
 * 32-bit games do all their arithmetic on it, and the C# engine in many Unity
 * games takes its square roots there, in 64-bit programs too. Its numbers have
 * 80 bits and its precision and rounding can be switched, so an emulator has
 * to work them out in software, or know exactly when the Mac's own arithmetic
 * gives the same answer.
 *
 *   x87.exe          every operation in every precision and rounding over
 *                    ordinary, extreme and special numbers. Prints one
 *                    fingerprint of all results (and of the flags, which x87
 *                    must leave alone) for each operation and setting, and
 *                    compares each operation's with the one below
 *   x87.exe time     nanoseconds an operation, ordinary numbers
 *
 * Two engines agree when they print the same lines. The fingerprints below are
 * those of FEX's software arithmetic and of Rosetta, which have nothing to do
 * with each other and agree (Dec 16 2026), but for the square root in 24 bits
 * rounding up: Rosetta says the root of 6724 is a little over 82.
 */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <xmmintrin.h>

#pragma pack(push, 1)
typedef struct { uint64_t sig; uint16_t se; } f80;
#pragma pack(pop)

static uint64_t state = 0x9e3779b97f4a7c15ull;
static uint64_t next(void)
{
    state ^= state << 13; state ^= state >> 7; state ^= state << 17;
    return state * 0x2545f4914f6cdd1dull;
}

static double from_bits(uint64_t b) { double d; memcpy(&d, &b, 8); return d; }

static const uint64_t special[] = {
    0, 0x8000000000000000ull, 1, 0x8000000000000001ull, 0x000fffffffffffffull, 0x0010000000000000ull,   /* zeros, denormals */
    0x0010000000000001ull, 0x7fefffffffffffffull, 0xffefffffffffffffull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
    0x7ff8000000000000ull, 0xfff8000000001234ull, 0x3ff0000000000000ull, 0xbff0000000000000ull, 0x3ff0000000000001ull,
    0x3fefffffffffffffull, 0x3fe0000000000000ull, 0xbfe0000000000000ull, 0x3ff8000000000000ull, 0x4004000000000000ull, /* 0.5, 1.5, 2.5 */
    0x40dfffc000000000ull, 0x40dfffe000000000ull, 0xc0e0000000000000ull, 0xc0e0001000000000ull,         /* round 2^15 */
    0x41dfffffffc00000ull, 0x41dfffffffe00000ull, 0x41e0000000000000ull, 0xc1e0000000000000ull, 0xc1e0000000100000ull, /* round 2^31 */
    0x43dfffffffffffffull, 0x43e0000000000000ull, 0xc3e0000000000000ull,                                 /* round 2^63 */
    0x3ff0000010000000ull, 0x3ff0000030000000ull, 0x3ff0000010000001ull, 0x3ff000000fffffffull,         /* half way between floats */
    0x47efffffe0000000ull, 0x47efffffefffffffull, 0x47effffff0000000ull, 0x3810000000000000ull, 0x380fffffffffffffull, /* the ends of float */
    0x2ff0000000000000ull, 0x2fe0000000000000ull, 0x4fe0000000000000ull, 0x4fefffffffffffffull, 0x4ff0000000000000ull, /* 2^-256, 2^255 */
    0x3bf0000000000000ull, 0x3be0000000000000ull, 0x43efffffffffffffull, 0x43f0000000000000ull,         /* 2^-64, 2^63 */
};

/* most like a game's numbers, some of anything */
static double number(void)
{
    uint64_t r = next(), kind = r & 15; r = next();
    if (kind < 6) return from_bits((r & 0x800fffffffffffffull) | (1023 - 20 + next() % 40) << 52);
    if (kind < 9) return (float)from_bits((r & 0x800fffffffffffffull) | (1023 - 20 + next() % 40) << 52);
    if (kind < 11) return (double)(int)(r % 20001) - 10000;
    if (kind < 12) return ((double)(int)(r % 20001) - 10000) / 2;
    if (kind < 14) return from_bits(special[r % (sizeof special / sizeof *special)]);
    return from_bits(r);
}

static f80 extended(void)
{
    double d = number(); f80 x; uint64_t r = next();
    __asm__ volatile("fldl %1; fstpt %0" : "=m"(x) : "m"(d) : "st");
    if (r % 8 == 0) x.sig ^= next() & 0x7ff;                  /* bits a double doesn't have */
    if (r % 64 == 1)                                          /* any number there is */
    {
        x.sig = next(); x.se = next();
        if (x.se & 0x7fff) x.sig |= 1ull << 63; else x.sig &= ~(1ull << 63);
    }
    return x;
}

static uint64_t print_of(uint64_t h, const void *p, int n)
{
    const unsigned char *b = p;
    while (n--) h = (h ^ *b++) * 0x100000001b3ull;
    return h;
}

#ifdef _WIN64
#define FLAGS_IN  "pushq %[fl]; popfq; "
#define FLAGS_OUT "; pushfq; popq %[fl]"
typedef uint64_t reg;
#else
#define FLAGS_IN  "pushl %[fl]; popfl; "
#define FLAGS_OUT "; pushfl; popl %[fl]"
typedef uint32_t reg;
#endif
#define RUN(body) __asm__ volatile(FLAGS_IN body FLAGS_OUT : [fl] "+r"(fl), [r] "=m"(r), [w] "=m"(w) : [a] "m"(a), [b] "m"(b), [d] "m"(d), [f] "m"(f), [i] "m"(i), [s] "m"(s), [q] "m"(q) : "ax", "cc", "memory", "st", "st(1)")

static const struct { const char *name; uint64_t expected; } ops[] = {
    { "add", 0xf843134d712a332full },
    { "sub", 0x14abfd07c5634aceull },
    { "mul", 0x0002732fc32f6a7eull },
    { "div", 0x50879692607ffc7aull },
    { "sqrt", 0xf0c489a27d06452aull },
    { "compare", 0xcffc54e61a6d3215ull },
    { "round", 0x4b4889a3643b1692ull },
    { "load double", 0x75d2cbdd81689a7dull },
    { "load float", 0xc69f8f287403fb01ull },
    { "load int", 0xf929c9072358dba2ull },
    { "load short", 0xedfa5d1d91a080baull },
    { "load long", 0xc33d4927d4de09ecull },
    { "store double", 0x77f03e3272906131ull },
    { "store float", 0x33a6a80e7dfb70feull },
    { "store int", 0x97932b0cf40c2d45ull },
    { "store short", 0x9015aa9eeff6709aull },
    { "store long", 0x1c036f39d03ee04bull },
    { "truncate", 0x676b05561ac15aadull },
    { "a line of them", 0x1ad2695a500686e1ull },
};
#define OPS (sizeof ops / sizeof *ops)

static uint64_t once(unsigned op, uint64_t h)
{
    f80 a = extended(), b = extended(), r; double d = number(); float f = (float)number(); int i = (int)next(); short s = (short)next();
    int64_t q = (int64_t)next(), w = 0; reg fl = 0x202 | (next() & 0x8d5);

    memset(&r, 0, sizeof r);
    if (next() & 1) i %= 1000;
    switch (op)
    {
    case 0: RUN("fldt %[a]; fldt %[b]; faddp; fstpt %[r]"); break;
    case 1: RUN("fldt %[a]; fldt %[b]; fsubrp; fstpt %[r]"); break;
    case 2: RUN("fldt %[a]; fldt %[b]; fmulp; fstpt %[r]"); break;
    case 3: RUN("fldt %[a]; fldt %[b]; fdivrp; fstpt %[r]"); break;
    case 4: RUN("fldt %[a]; fsqrt; fstpt %[r]"); break;
    case 5: RUN("fldt %[a]; fldt %[b]; fucompp; fnstsw %%ax; movl %%eax, %[w]"); w &= 0x4500; break;
    case 6: RUN("fldt %[a]; frndint; fstpt %[r]"); break;
    case 7: RUN("fldl %[d]; fstpt %[r]"); break;
    case 8: RUN("flds %[f]; fstpt %[r]"); break;
    case 9: RUN("fildl %[i]; fstpt %[r]"); break;
    case 10: RUN("filds %[s]; fstpt %[r]"); break;
    case 11: RUN("fildll %[q]; fstpt %[r]"); break;
    case 12: RUN("fldt %[a]; fstpl %[w]"); break;
    case 13: RUN("fldt %[a]; fstps %[w]"); break;
    case 14: RUN("fldt %[a]; fistpl %[w]"); break;
    case 15: RUN("fldt %[a]; fistps %[w]"); break;
    case 16: RUN("fldt %[a]; fistpll %[w]"); break;
    case 17: RUN("fldt %[a]; fisttpl %[w]"); break;
    case 18: RUN("fldl %[d]; flds %[f]; fmulp; fldt %[a]; faddp; fabs; fsqrt; fildl %[i]; fsubrp; fstpl %[w]"); break;
    }
    /* after an invalid operation a NaN is a NaN: whose bits it carries isn't asked here */
    if ((r.se & 0x7fff) == 0x7fff && r.sig << 1) r.sig = 1, r.se = 0x7fff;
    if (op == 12 || op == 18) if ((w & 0x7fffffffffffffffll) > 0x7ff0000000000000ll) w = 1;
    if (op == 13) if ((w & 0x7fffffff) > 0x7f800000) w = 1;
    fl &= 0x8d5;
    h = print_of(h, &r, sizeof r); h = print_of(h, &w, sizeof w); return print_of(h, &fl, 4);
}

static double now(void)
{
    LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f);
    return (double)t.QuadPart * 1e9 / (double)f.QuadPart;
}

#define TIMED(label, body) do { double t = now(); for (int n = 0; n < 2000000; n++) \
    __asm__ volatile(body : [o] "=m"(o), [k] "=m"(k) : [x] "m"(x), [y] "m"(y), [g] "m"(g), [j] "m"(j) : "ax", "cc", "st", "st(1)"); \
    printf("    %-34s %6.1f ns\n", label, (now() - t) / 2000000); } while (0)

static int timing(void)
{
    static const unsigned short words[] = { 0x027f, 0x007f, 0x037f };
    static const char *const names[] = { "53 bits (Windows)", "24 bits (Direct3D 9 games)", "64 bits" };
    volatile double x = 1234.5678, y = 0.0321, o; volatile float g = 2.75f; volatile int j = 77, k;

    for (int m = 0; m < 3; m++)
    {
        __asm__ volatile("fldcw %0" : : "m"(words[m]));
        printf("  %s\n", names[m]);
        TIMED("load and store a double", "fldl %[x]; fstpl %[o]");
        TIMED("square root, as Mono does it", "fldl %[x]; fsqrt; fstpl %[o]");
        TIMED("add", "fldl %[x]; faddl %[y]; fstpl %[o]");
        TIMED("multiply", "fldl %[x]; fmull %[y]; fstpl %[o]");
        TIMED("divide", "fldl %[x]; fdivl %[y]; fstpl %[o]");
        TIMED("float in, sum of two products", "flds %[g]; fmull %[x]; fldl %[y]; fmull %[x]; faddp; fstps %[k]");
        TIMED("compare", "fldl %[x]; fldl %[y]; fucompp; fnstsw %%ax");
        TIMED("integer in and out", "fildl %[j]; fistpl %[k]");
    }
    __asm__ volatile("fninit");
    return 0;
}

int main(int argc, char **argv)
{
    static const char *const precision[] = { "24", 0, "53", "64" }, *const rounding[] = { "near", "down", "up", "zero" };
    int wrong = 0;
    unsigned short start;

    __asm__ volatile("fnstcw %0" : "=m"(start));
    if (argc > 1 && !strcmp(argv[1], "time")) return timing();
    printf("    the program starts with control word %04x\n", start);
    for (unsigned op = 0; op < OPS; op++)
    {
        uint64_t all = 0xcbf29ce484222325ull;
        state = 0x9e3779b97f4a7c15ull + op;
        for (int sse = 0; sse < 2; sse++)                     /* SSE's own rounding must not matter to x87 */
            for (int pc = 0; pc < 4; pc++)
                for (int rc = 0; rc < 4; rc++)
                {
                    uint64_t h = 0xcbf29ce484222325ull; unsigned short word = 0x7f | pc << 8 | rc << 10;
                    if (pc == 1) continue;
                    if (sse && rc) continue;
                    for (int n = 0; n < (rc ? 4000 : 40000); n++)
                    {
                        _mm_setcsr(sse ? 0x1f80 | 0x2000 : 0x1f80);
                        __asm__ volatile("fninit; fldcw %0" : : "m"(word));
                        h = once(op, h);
                        _mm_setcsr(0x1f80);
                        __asm__ volatile("fninit; fldcw %0" : : "m"(start));
                    }
                    if (argc > 1) printf("%-15s %s bits, %-4s%s  %016llx\n", ops[op].name, precision[pc], rounding[rc], sse ? ", SSE down" : "", (unsigned long long)h);
                    all = print_of(all, &h, 8);
                }
        printf("    %s  %-15s %016llx\n", !ops[op].expected ? "new  " : ops[op].expected == all ? "ok   " : "WRONG", ops[op].name, (unsigned long long)all);
        if (ops[op].expected && ops[op].expected != all) wrong = 1;
    }
    return wrong;
}
