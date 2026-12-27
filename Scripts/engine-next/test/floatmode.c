/* Float maths right after a call into Windows gives the same bits as anywhere else.
 *
 * FEX runs x86 float instructions in a processor mode of their own (FPCR.NEP
 * and FPCR.AH) that Windows' code must not see, and turns it on when a block
 * of translated code first needs it (patches/fex/0006). If it missed a place,
 * nothing would crash: a scalar result would lose the rest of its register, a
 * minimum would pick the wrong zero or NaN, an estimate would be coarser.
 *
 * So every instruction runs twice on the same awkward numbers: once in the
 * first block after a call into Windows, and once after other float maths. All
 * 128 bits of the result have to agree, for every rounding mode and with
 * denormals on and off.
 *
 *   floatmode.exe [sums]    with any argument: a sum of each instruction's
 *                           results, to compare with another engine's
 */
#include <windows.h>
#include <immintrin.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef union { __m128 f; __m128d d; __m128i i; uint32_t u[4]; uint64_t q[2]; } reg;

static const uint32_t singles[] = { 0x00000000, 0x80000000, 0x3f800000, 0xbf800000, 0x40490fdb, 0x00000001, 0x80000001, 0x007fffff,
                                    0x00800000, 0x7f7fffff, 0xff7fffff, 0x7f800000, 0xff800000, 0x7fc00000, 0xffc00000, 0x7f800001,
                                    0xffc12345, 0x4f000000, 0x3eaaaaab, 0x33800000 };
#define COUNT (sizeof(singles) / sizeof(singles[0]))

/* Each test is its own function, so the instruction sits in the block that the
 * call returns to. "leave" goes into Windows; "stay" does float maths instead.
 * A 32-bit program's Windows is translated too, and only a system call leaves. */
#ifdef _WIN64
static void leave(void) { GetLastError(); }
#else
static void leave(void) { SwitchToThread(); }
#endif
static volatile float sink = 1.0f;
__attribute__((noinline)) static void stay(void) { __asm__ volatile("addss %0, %%xmm7\n\tmulss %0, %%xmm7" : : "m"(sink) : "xmm7"); }

#define OP(name, text) \
    static __attribute__((noinline)) void name(reg *a, const reg *b, void (*before)(void)) \
    { before(); __asm__ volatile("movaps %0, %%xmm0\n\tmovaps %1, %%xmm1\n\t" text "\n\tmovaps %%xmm0, %0" : "+m"(*a) : "m"(*b) : "xmm0", "xmm1", "xmm2", "rax", "cc"); }

OP(op_addss, "addss %%xmm1, %%xmm0")       OP(op_subss, "subss %%xmm1, %%xmm0")
OP(op_mulss, "mulss %%xmm1, %%xmm0")       OP(op_divss, "divss %%xmm1, %%xmm0")
OP(op_minss, "minss %%xmm1, %%xmm0")       OP(op_maxss, "maxss %%xmm1, %%xmm0")
OP(op_sqrtss, "sqrtss %%xmm1, %%xmm0")     OP(op_cmpss, "cmpltss %%xmm1, %%xmm0")
OP(op_rcpss, "rcpss %%xmm1, %%xmm0")       OP(op_rsqrtss, "rsqrtss %%xmm1, %%xmm0")
OP(op_rcpps, "rcpps %%xmm1, %%xmm0")       OP(op_rsqrtps, "rsqrtps %%xmm1, %%xmm0")
OP(op_addsd, "addsd %%xmm1, %%xmm0")       OP(op_mulsd, "mulsd %%xmm1, %%xmm0")
OP(op_divsd, "divsd %%xmm1, %%xmm0")       OP(op_minsd, "minsd %%xmm1, %%xmm0")
OP(op_sqrtsd, "sqrtsd %%xmm1, %%xmm0")     OP(op_cvtss2sd, "cvtss2sd %%xmm1, %%xmm0")
OP(op_cvtsd2ss, "cvtsd2ss %%xmm1, %%xmm0") OP(op_cvtsi2ss, "movd %%xmm1, %%eax\n\tcvtsi2ss %%eax, %%xmm0")
OP(op_cvtsi2sd, "movd %%xmm1, %%eax\n\tcvtsi2sd %%eax, %%xmm0")
OP(op_cvttss2si, "cvttss2si %%xmm1, %%eax\n\tmovd %%eax, %%xmm0")
OP(op_cvtss2si, "cvtss2si %%xmm1, %%eax\n\tmovd %%eax, %%xmm0")
OP(op_ucomiss, "xorl %%eax, %%eax\n\tucomiss %%xmm1, %%xmm0\n\tsetb %%al\n\tsetp %%ah\n\tmovd %%eax, %%xmm0")
OP(op_roundss, "roundss $1, %%xmm1, %%xmm0") OP(op_roundcur, "roundss $4, %%xmm1, %%xmm0")
OP(op_addps, "addps %%xmm1, %%xmm0")       OP(op_mulps, "mulps %%xmm1, %%xmm0")
OP(op_divps, "divps %%xmm1, %%xmm0")       OP(op_minps, "minps %%xmm1, %%xmm0")
OP(op_maxps, "maxps %%xmm1, %%xmm0")       OP(op_sqrtps, "sqrtps %%xmm1, %%xmm0")
OP(op_haddps, "haddps %%xmm1, %%xmm0")     OP(op_addsubps, "addsubps %%xmm1, %%xmm0")
OP(op_dpps, "dpps $0xf1, %%xmm1, %%xmm0")  OP(op_cvtdq2ps, "cvtdq2ps %%xmm1, %%xmm0")
OP(op_cvttps2dq, "cvttps2dq %%xmm1, %%xmm0") OP(op_cvtps2pd, "cvtps2pd %%xmm1, %%xmm0")
OP(op_cvtpd2ps, "cvtpd2ps %%xmm1, %%xmm0") OP(op_fma, "movaps %%xmm0, %%xmm2\n\tvfmadd231ss %%xmm1, %%xmm2, %%xmm0")
OP(op_vaddss, "vaddss %%xmm1, %%xmm1, %%xmm0") OP(op_x87, "flds %0\n\tfadds %1\n\tfstps %0\n\tmovaps %0, %%xmm0")

#define T(name) { #name, op_##name }
static const struct { const char *name; void (*run)(reg *, const reg *, void (*)(void)); } tests[] = {
    T(addss), T(subss), T(mulss), T(divss), T(minss), T(maxss), T(sqrtss), T(cmpss), T(addsd), T(mulsd), T(divsd), T(minsd),
    T(sqrtsd), T(cvtss2sd), T(cvtsd2ss), T(cvtsi2ss), T(cvtsi2sd), T(cvttss2si), T(cvtss2si), T(ucomiss), T(roundss),
    T(roundcur), T(addps), T(mulps), T(divps), T(minps), T(maxps), T(sqrtps), T(haddps), T(addsubps), T(dpps), T(cvtdq2ps),
    T(cvttps2dq), T(cvtps2pd), T(cvtpd2ps), T(fma), T(vaddss), T(x87), T(rcpss), T(rsqrtss), T(rcpps), T(rsqrtps) };

/* Rounding to nearest, down, up, to zero; then denormals flushed on the way out, taken as zero on the way in, both. */
static const unsigned modes[] = { 0x1f80, 0x3f80, 0x5f80, 0x7f80, 0x9f80, 0x1fc0, 0x9fc0 };

int main(int argc, char **argv)
{
    int total = 0, bad = 0;
    for (size_t t = 0; t < sizeof(tests) / sizeof(tests[0]); t++) {
        uint64_t sum = 14695981039346656037ull; int wrong = 0;
        for (size_t m = 0; m < sizeof(modes) / sizeof(modes[0]); m++)
            for (size_t i = 0; i < COUNT; i++)
                for (size_t j = 0; j < COUNT; j++) {
                    reg a, b, first, second, third;
                    for (int k = 0; k < 4; k++) { a.u[k] = singles[(i + k) % COUNT]; b.u[k] = singles[(j + 3 * k) % COUNT]; }
                    first = second = third = a;
                    _mm_setcsr(modes[m]);
                    tests[t].run(&first, &b, leave);
                    tests[t].run(&second, &b, stay);
                    tests[t].run(&third, &b, leave);
                    unsigned after = _mm_getcsr() & ~0x3fu;
                    _mm_setcsr(0x1f80);
                    total++;
                    if (memcmp(&first, &second, 16) || memcmp(&first, &third, 16) || after != modes[m]) {
                        if (!wrong++) printf("%s, mxcsr %04x, %08x and %08x: %08x %08x %08x %08x after Windows, %08x %08x %08x %08x after maths, mxcsr %04x\n",
                                             tests[t].name, modes[m], a.u[0], b.u[0], first.u[3], first.u[2], first.u[1], first.u[0],
                                             second.u[3], second.u[2], second.u[1], second.u[0], after);
                    }
                    for (int k = 0; k < 16; k++) sum = (sum ^ ((unsigned char *)&first)[k]) * 1099511628211ull;
                }
        if (argc > 1) printf("%-10s %016llx%s\n", tests[t].name, (unsigned long long)sum, wrong ? "  WRONG" : "");
        bad += wrong;
    }
    printf("%d float instructions run, %d came out different right after a call into Windows\n", total, bad);
    return bad != 0;
}
