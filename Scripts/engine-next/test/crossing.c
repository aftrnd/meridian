/* What a call into the system's own code leaves behind.
 *
 * A Windows program that draws with Vulkan calls macOS code thousands of times
 * a frame. For a 32-bit program FEX used to carry all of its registers across
 * and back each time. Now it carries what a called function has to keep, and
 * the float state stays where it is (patches/fex/0020). What must still hold:
 *   - Ebx, Esi, Edi, Ebp, Esp and the two float control words come back,
 *   - a callback that runs inside the call finds the float settings of the
 *     caller, an empty x87 stack and a clear direction flag, and can do all it
 *     likes: maths, system calls, such calls itself, more callbacks inside,
 *   - another thread that suspends this one in the middle of a call sees those
 *     registers, can send it elsewhere and can set a breakpoint on it.
 *
 *   crossing.exe [times]    also prints what a call costs
 *
 * The calls are Vulkan's: one that does nothing, and one that calls back. The
 * callbacks inside a callback come from a system call, the way a window's
 * procedure is called, because Vulkan's loader holds a lock while it calls back.
 * Wine calls back only into a program that has user32.dll, as every game does.
 */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t type; const void *next; const char *app; uint32_t app_version; const char *engine; uint32_t engine_version, api; } app_info;
typedef struct { uint32_t type; const void *next; uint32_t flags; const app_info *app; uint32_t layers; const char *const *layer; uint32_t extensions; const char *const *extension; } instance_info;
typedef struct { uint32_t type; const void *next; uint32_t flags; const char *id_name; int32_t id; const char *message;
                 uint32_t queue_labels; const void *queue_label; uint32_t buffer_labels; const void *buffer_label; uint32_t objects; const void *object; } message_data;
typedef uint32_t (WINAPI *message_function)(uint32_t, uint32_t, const message_data *, void *);
typedef struct { uint32_t type; const void *next; uint32_t flags, severities, types; message_function function; void *user; } messenger_info;
typedef void *(WINAPI *get_function)(void *, const char *);
typedef void (WINAPI *queues_function)(void *, uint32_t *, void *);
typedef void (WINAPI *submit_function)(void *, uint32_t, uint32_t, const message_data *);

static void *instance, *device;
static queues_function queues;
static submit_function submit;
static int failed;

static void report(const char *what, int wrong, int times) { printf("    %-6s %s: %d of %d wrong\n", wrong ? "WRONG" : "ok", what, wrong, times); failed |= wrong != 0; }

static unsigned float_settings(void) { unsigned short cw; unsigned csr; __asm__ volatile("fnstcw %0\n\tstmxcsr %1" : "=m"(cw), "=m"(csr)); return (unsigned)cw << 16 | (csr & 0xffc0); }
static void set_float(unsigned short cw, unsigned csr) { __asm__ volatile("fldcw %0\n\tldmxcsr %1" : : "m"(cw), "m"(csr)); }
static int clean(void) { unsigned env[7]; uintptr_t flags; __asm__ volatile("fnstenv %0\n\tfldenv %0\n\tpushf\n\tpop %1" : "=m"(env), "=r"(flags)); return (env[2] & 0xffff) == 0xffff && !(flags & 0x400); }

static int depth, wanted_depth, callback_wrong, callbacks; static unsigned caller_float; static volatile double sums;
static const unsigned short words[] = { 0x27f, 0x07f, 0x37f, 0xe7f };
static const unsigned csrs[] = { 0x1f80, 0x9fc0, 0x3f80, 0x7f80 };

/* What each callback does: looks at what it was given, uses all of it, goes one
 * deeper, and gives the float settings back as it found them. */
static BOOL CALLBACK deeper(HMONITOR monitor, HDC dc, RECT *rect, LPARAM arg)
{
    unsigned found = float_settings(); uint32_t count = 1; double x = depth + 1.5;
    callbacks++;
    if (found != caller_float || !clean()) callback_wrong++;
    __asm__ volatile("fldl %0\n\tfsqrt\n\tfstpl %0" : "+m"(x));
    sums += x * 3.0;
    queues(device, &count, NULL);
    Sleep(0);
    if (float_settings() != found || !clean()) callback_wrong++;
    if (++depth < wanted_depth) {
        unsigned mine;
        set_float(words[depth & 3], csrs[(depth + 1) & 3]); mine = caller_float = float_settings();
        EnumDisplayMonitors(NULL, NULL, deeper, 0);
        if (float_settings() != mine || !clean()) callback_wrong++;
    }
    depth--;
    set_float((unsigned short)(found >> 16), found & 0xffff);
    return FALSE; /* one screen is enough */
}
static uint32_t WINAPI called_back(uint32_t severity, uint32_t types, const message_data *data, void *user)
{
    if (user != (void *)0x1234 || severity != 1 || types != 1 || strcmp(data->message, "hello")) callback_wrong++;
    deeper(NULL, NULL, NULL, 0);
    return 0;
}

#ifndef _WIN64
/* Calls a stdcall function with these registers, and says how they came back. */
uint32_t __cdecl call_with(void *function, const uint32_t *arguments, int count, const uint32_t in[3], uint32_t out[5]);
__asm__(".globl _call_with\n_call_with:\n"
        "pushl %ebp\n movl %esp, %ebp\n pushl %ebx\n pushl %esi\n pushl %edi\n"
        "movl 16(%ebp), %ecx\n movl 12(%ebp), %edx\n"
        "1: testl %ecx, %ecx\n jz 2f\n decl %ecx\n pushl (%edx,%ecx,4)\n jmp 1b\n"
        "2: movl 20(%ebp), %edx\n movl (%edx), %ebx\n movl 4(%edx), %esi\n movl 8(%edx), %edi\n"
        "call *8(%ebp)\n"
        "movl 24(%ebp), %edx\n movl %ebx, (%edx)\n movl %esi, 4(%edx)\n movl %edi, 8(%edx)\n"
        "leal -12(%ebp), %ecx\n subl %esp, %ecx\n movl %ecx, 12(%edx)\n"
        "leal -12(%ebp), %esp\n popl %edi\n popl %esi\n popl %ebx\n popl %ebp\n ret\n");

/* Makes calls for ever with three known registers, as code a garbage collector looks at does. */
void __cdecl loop_with(void *function, const uint32_t *arguments, const uint32_t in[3], volatile long *stop);
__asm__(".globl _loop_with\n_loop_with:\n"
        "pushl %ebp\n movl %esp, %ebp\n pushl %ebx\n pushl %esi\n pushl %edi\n"
        "movl 16(%ebp), %edx\n movl (%edx), %ebx\n movl 4(%edx), %esi\n movl 8(%edx), %edi\n"
        ".globl _loop_top\n_loop_top: movl 12(%ebp), %edx\n pushl 8(%edx)\n pushl 4(%edx)\n pushl (%edx)\n call *8(%ebp)\n"
        "movl 20(%ebp), %edx\n cmpl $0, (%edx)\n je _loop_top\n"
        "popl %edi\n popl %esi\n popl %ebx\n popl %ebp\n ret\n");
void __cdecl sent_here(void);
static volatile long arrived, stop_loop, hits;
static uint32_t loop_arguments[3], loop_registers[3] = { 0x11223344, 0x55667788, 0x99aabbcc }, loop_count;
static void __cdecl landed(void) { InterlockedIncrement(&arrived); for (;;) Sleep(1000); }
static DWORD WINAPI looper(void *arg) { loop_with(queues, loop_arguments, loop_registers, &stop_loop); return 0; }
__attribute__((noinline)) static void marked(void) { __asm__ volatile("nop"); }
static DWORD WINAPI marker(void *arg) { uint32_t n = 1; while (!stop_loop) { queues(device, &n, NULL); marked(); } return 0; }
static LONG WINAPI on_break(EXCEPTION_POINTERS *e)
{
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || e->ContextRecord->Eip != (uintptr_t)marked) return EXCEPTION_CONTINUE_SEARCH;
    InterlockedIncrement(&hits);
    e->ContextRecord->Dr7 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}
#endif

int main(int argc, char **argv)
{
    int times = argc > 1 ? atoi(argv[1]) : 2000, i, wrong = 0;
    const char *extension = "VK_EXT_debug_utils";
    app_info app = { 0, NULL, "crossing", 1, NULL, 0, 1u << 22 | 3u << 12 };
    instance_info info = { 1, NULL, 0, &app, 0, NULL, 1, &extension };
    message_data data = { 1000128003, NULL, 0, "crossing", 1, "hello" };
    messenger_info messenger = { 1000128004, NULL, 0, 0x1111, 7, called_back, (void *)0x1234 };
    uint64_t handle; uint32_t count = 1;
    HMODULE vulkan = LoadLibraryA("winevulkan.dll");
    get_function get = vulkan ? (get_function)(void *)GetProcAddress(vulkan, "vkGetInstanceProcAddr") : NULL;
    if (!get || ((int (WINAPI *)(const instance_info *, void *, void **))get(NULL, "vkCreateInstance"))(&info, NULL, &instance)) { printf("no Vulkan\n"); return 2; }
    ((int (WINAPI *)(void *, uint32_t *, void **))get(instance, "vkEnumeratePhysicalDevices"))(instance, &count, &device);
    queues = (queues_function)get(instance, "vkGetPhysicalDeviceQueueFamilyProperties");
    submit = (submit_function)get(instance, "vkSubmitDebugUtilsMessageEXT");

    for (i = 0; i < times; i++) {
        unsigned before;
        set_float(words[i & 3], csrs[i >> 2 & 3]); before = float_settings();
        queues(device, &count, NULL);
        wrong += float_settings() != before || !clean();
    }
    set_float(0x27f, 0x1f80);
    report("the float settings after a call", wrong, times);

    int (WINAPI *create)(void *, const messenger_info *, void *, uint64_t *) = (void *)get(instance, "vkCreateDebugUtilsMessengerEXT");
    if (create(instance, &messenger, NULL, &handle)) { printf("no messenger\n"); return 2; }
    wrong = 0; wanted_depth = 1;
    for (i = 0; i < times; i++) {
        set_float(words[i & 3], csrs[i >> 2 & 3]); caller_float = float_settings();
        submit(instance, 1, 1, &data);
        wrong += float_settings() != caller_float || !clean();
    }
    set_float(0x27f, 0x1f80);
    report("the float settings after a call with a callback", wrong, times);
    report("what a callback finds", callback_wrong + (callbacks != times), callbacks);

    callbacks = callback_wrong = wrong = 0; wanted_depth = 5;
    for (i = 0; i < times / 10; i++) {
        unsigned before = caller_float = float_settings();
        submit(instance, 1, 1, &data);
        wrong += depth != 0 || float_settings() != before || !clean();
    }
    report("callbacks in callbacks, five deep", wrong + callback_wrong + (callbacks != times / 10 * 5), callbacks);

#ifndef _WIN64
    callback_wrong = wrong = 0; wanted_depth = 2;
    for (i = 0; i < times; i++) {
        const uint32_t in[3] = { 0x1234 * i + 1, ~i, i << 16 | 0xbeef }; uint32_t out[5];
        const uint32_t plain[3] = { (uintptr_t)device, (uintptr_t)&count, 0 }, back[4] = { (uintptr_t)instance, 1, 1, (uintptr_t)&data };
        caller_float = float_settings();
        if (i & 1) call_with(queues, plain, 3, in, out); else call_with(submit, back, 4, in, out);
        wrong += memcmp(in, out, sizeof(in)) != 0 || out[3] != 0;
    }
    report("the registers a function keeps", wrong + callback_wrong, times);

    loop_arguments[0] = (uintptr_t)device; loop_arguments[1] = (uintptr_t)&loop_count;
    HANDLE thread = CreateThread(NULL, 0, looper, NULL, 0, NULL);
    int inside = 0; wrong = 0;
    Sleep(20);
    for (i = 0; i < times; i++) {
        CONTEXT context = { CONTEXT_FULL };
        SuspendThread(thread); GetThreadContext(thread, &context); ResumeThread(thread);
        wrong += context.Esp < 0x1000 || context.Ebp <= context.Esp - 64;
        if (context.Eip - (uintptr_t)GetModuleHandleA(NULL) < 0x10000) { /* in the loop itself these three are certain */
            inside++;
            wrong += context.Ebx != loop_registers[0] || context.Esi != loop_registers[1] || context.Edi != loop_registers[2];
        }
        if (!(i & 15)) Sleep(0);
    }
    stop_loop = 1; WaitForSingleObject(thread, 5000); CloseHandle(thread);
    report("a thread suspended while it calls", wrong, times);
    if (!inside) report("seeing it in its own code", 1, times);

    wrong = 0; stop_loop = 0;
    for (i = 0; i < 50; i++) {
        CONTEXT context = { CONTEXT_CONTROL }; long before = arrived; int k;
        thread = CreateThread(NULL, 0, looper, NULL, 0, NULL);
        Sleep(1);
        SuspendThread(thread); GetThreadContext(thread, &context);
        context.Eip = (uintptr_t)landed; context.Esp = (context.Esp - 256) & ~15; context.Esp -= 4;
        SetThreadContext(thread, &context); ResumeThread(thread);
        for (k = 0; k < 1000 && arrived == before; k++) Sleep(1);
        wrong += arrived == before;
        TerminateThread(thread, 0); CloseHandle(thread);
    }
    report("a thread sent elsewhere while it calls", wrong, 50);

    wrong = 0; AddVectoredExceptionHandler(1, on_break);
    thread = CreateThread(NULL, 0, marker, NULL, 0, NULL);
    Sleep(5);
    for (i = 0; i < 50; i++) {
        CONTEXT context = { CONTEXT_DEBUG_REGISTERS }; long before = hits; int k;
        SuspendThread(thread); GetThreadContext(thread, &context);
        context.Dr0 = (uintptr_t)marked; context.Dr7 = 1; context.Dr6 = 0;
        SetThreadContext(thread, &context); ResumeThread(thread);
        for (k = 0; k < 1000 && hits == before; k++) Sleep(1);
        wrong += hits == before;
    }
    stop_loop = 1; WaitForSingleObject(thread, 5000); CloseHandle(thread);
    report("a breakpoint set on a thread while it calls", wrong, 50);
#endif

    LARGE_INTEGER f, a, b; double best = 1e9;
    QueryPerformanceFrequency(&f);
    for (i = 0; i < 20; i++) {
        int k; double ns;
        QueryPerformanceCounter(&a); for (k = 0; k < 100000; k++) queues(device, &count, NULL); QueryPerformanceCounter(&b);
        ns = (double)(b.QuadPart - a.QuadPart) * 1e9 / f.QuadPart / 100000; if (ns < best) best = ns;
    }
    printf("    a call takes %.1f ns\n", best);
    return failed;
}
