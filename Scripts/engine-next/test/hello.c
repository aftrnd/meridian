/* The smallest proof that x86 Windows code runs in the ARM64 engine.
 *
 * Built twice (x86_64 and 32-bit x86). It reports what Windows says the
 * machine is, asks the CPU for its name the way only x86 code can (CPUID,
 * which an emulator must answer), and does a little arithmetic so that
 * translated code has really run. */

#define _WIN32_WINNT 0x0A00   /* IsWow64Process2 is Windows 10's */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <cpuid.h>

int main(void)
{
    USHORT process = 0, native = 0;
    unsigned int regs[4], i;
    char brand[49] = { 0 };
    volatile unsigned long long sum = 0;
    SYSTEM_INFO info;

    IsWow64Process2(GetCurrentProcess(), &process, &native);
    GetNativeSystemInfo(&info);
    for (i = 0; i < 3; i++) {
        __cpuid(0x80000002 + i, regs[0], regs[1], regs[2], regs[3]);
        memcpy(brand + 16 * i, regs, 16);
    }
    for (i = 1; i <= 1000000; i++) sum += (unsigned long long)i * i;

    printf("hello from %s code\n", sizeof(void *) == 8 ? "x86_64" : "32-bit x86");
    printf("native machine 0x%04x (0xaa64 is ARM64), process machine 0x%04x\n", native, process);
    printf("processors %lu, page size %lu\n", info.dwNumberOfProcessors, info.dwPageSize);
    printf("cpuid brand: %s\n", brand);
    __cpuid(1, regs[0], regs[1], regs[2], regs[3]);
    printf("cpuid features:%s%s%s%s%s", regs[2] & (1u << 1) ? " pclmul" : "", regs[2] & (1u << 20) ? " sse4.2" : "",
           regs[2] & (1u << 23) ? " popcnt" : "", regs[2] & (1u << 25) ? " aes" : "", regs[2] & (1u << 28) ? " avx" : "");
    __cpuid_count(7, 0, regs[0], regs[1], regs[2], regs[3]);
    printf("%s%s%s%s\n", regs[1] & (1u << 3) ? " bmi1" : "", regs[1] & (1u << 5) ? " avx2" : "",
           regs[1] & (1u << 8) ? " bmi2" : "", regs[1] & (1u << 29) ? " sha" : "");
    printf("sum of squares to 1000000: %llu (333333833333500000 is right)\n", sum);
    return sum == 333333833333500000ULL ? 0 : 1;
}
