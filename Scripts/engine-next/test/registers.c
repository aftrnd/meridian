/* Does emulated code keep its registers?
 *
 * Every x87 instruction an emulator has to do in software is run between
 * filling the integer registers and reading them back. None of them may
 * change. (64-bit only: it uses the registers 32-bit code doesn't have.)
 */
#include <stdint.h>
#include <stdio.h>

static const char *const names[] = { "rbx", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15", "rdx" };
#define COUNT 13
static uint64_t got[COUNT];

#define RUN(instruction) __asm__ volatile ( \
    "push %%rbx; push %%rbp; push %%rsi; push %%rdi; push %%r12; push %%r13; push %%r14; push %%r15; sub $72, %%rsp\n" \
    "fld1; fldpi\n" \
    "mov $1, %%rbx; mov $2, %%rbp; mov $3, %%rsi; mov $4, %%rdi; mov $5, %%r8; mov $6, %%r9; mov $7, %%r10\n" \
    "mov $8, %%r11; mov $9, %%r12; mov $10, %%r13; mov $11, %%r14; mov $12, %%r15; mov $13, %%rdx\n" \
    instruction "\n" \
    "mov %%rbx, 0(%%rcx); mov %%rbp, 8(%%rcx); mov %%rsi, 16(%%rcx); mov %%rdi, 24(%%rcx); mov %%r8, 32(%%rcx)\n" \
    "mov %%r9, 40(%%rcx); mov %%r10, 48(%%rcx); mov %%r11, 56(%%rcx); mov %%r12, 64(%%rcx); mov %%r13, 72(%%rcx)\n" \
    "mov %%r14, 80(%%rcx); mov %%r15, 88(%%rcx); mov %%rdx, 96(%%rcx)\n" \
    "fninit; add $72, %%rsp; pop %%r15; pop %%r14; pop %%r13; pop %%r12; pop %%rdi; pop %%rsi; pop %%rbp; pop %%rbx\n" \
    : : "c"(got) : "rax", "rdx", "r8", "r9", "r10", "r11", "memory", "cc")

static int check(const char *instruction)
{
    int changed = 0;
    for (int i = 0; i < COUNT; i++)
        if (got[i] != i + 1)
        {
            printf("%s changed %s: %llx, should be %x\n", instruction, names[i], (unsigned long long)got[i], i + 1);
            changed = 1;
        }
    return changed;
}

#define TEST(instruction) do { RUN(instruction); tested++; failed += check(instruction); } while (0)

int main(void)
{
    int tested = 0, failed = 0;

    setvbuf(stdout, NULL, _IONBF, 0);       /* what was found before a crash is still seen */
    TEST("fadd %%st(1), %%st");    TEST("fsub %%st(1), %%st");     TEST("fsubr %%st(1), %%st");
    TEST("fmul %%st(1), %%st");    TEST("fdiv %%st(1), %%st");     TEST("fdivr %%st(1), %%st");
    TEST("fucomi %%st(1), %%st");  TEST("fcomi %%st(1), %%st");    TEST("fucom %%st(1)");
    TEST("fxam");                  TEST("ftst");                   TEST("fcmovnb %%st(1), %%st");
    TEST("fistpll 8(%%rsp)");      TEST("fistpl 8(%%rsp)");        TEST("fistps 8(%%rsp)");
    TEST("fisttpll 8(%%rsp)");     TEST("fildll 8(%%rsp)");        TEST("fnstcw 8(%%rsp); fldcw 8(%%rsp)");
    TEST("fstps 8(%%rsp); flds 8(%%rsp)");  TEST("fstpl 8(%%rsp); fldl 8(%%rsp)");  TEST("fstpt 8(%%rsp); fldt 8(%%rsp)");
    TEST("fbstp 8(%%rsp); fbld 8(%%rsp)");  TEST("fsqrt");         TEST("frndint");
    TEST("fscale");                TEST("fxtract");                TEST("fprem");
    TEST("fprem1");                TEST("fsin");                   TEST("fcos");
    TEST("fsincos");               TEST("fptan");                  TEST("fpatan");
    TEST("f2xm1");                 TEST("fyl2x");                  TEST("fyl2xp1");
    printf("%d x87 instructions, %d of them change a register they must keep\n", tested, failed);
    return failed != 0;
}
