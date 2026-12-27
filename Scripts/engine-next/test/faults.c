/* What a program sees when something goes wrong in it: the right exception, at
 * the right address, with the registers as they were, and once only. Runtimes
 * and copy protections repair faults and go on. And a program that can't go on
 * ends: it doesn't hang.
 *
 *   faults.exe             prints one line per case, exits with the number that failed
 *
 * The program starts itself again for the cases that end a process.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#ifdef __x86_64__
#define IP(context) (context)->Rip
#define SP(context) (context)->Rsp
#define AX(context) (context)->Rax
#else
#define IP(context) (context)->Eip
#define SP(context) (context)->Esp
#define AX(context) (context)->Eax
#endif

static int failures;
static unsigned char *code, *page;

static void result(const char *name, int ok)
{
    if (!ok) failures++;
    printf("    %-60s %s\n", name, ok ? "right" : "WRONG");
}

/* What the handler does with the next exception, and what it saw. */
static enum { PASS_ON, RETURN_TO_CALLER, ALLOW_THE_PAGE, POINT_AX_AT_PAGE } repair;
static struct { int count; DWORD code; ULONG_PTR address, about, sp; } seen;

static LONG WINAPI on_exception(EXCEPTION_POINTERS *info)
{
    EXCEPTION_RECORD *record = info->ExceptionRecord;
    CONTEXT *context = info->ContextRecord;
    DWORD old;

    if (repair == PASS_ON) return EXCEPTION_CONTINUE_SEARCH;
    if (++seen.count > 100) {
        printf("    the same exception over and over: %lx at %p\n", record->ExceptionCode, record->ExceptionAddress);
        TerminateProcess(GetCurrentProcess(), 100);
    }
    seen.code = record->ExceptionCode;
    seen.address = (ULONG_PTR)record->ExceptionAddress;
    seen.about = record->ExceptionInformation[1];
    seen.sp = SP(context);
    if (repair == RETURN_TO_CALLER) {
        IP(context) = *(ULONG_PTR *)SP(context);
        SP(context) += sizeof(void *);
    }
    if (repair == ALLOW_THE_PAGE) VirtualProtect(page, 4096, PAGE_READWRITE, &old);
    if (repair == POINT_AX_AT_PAGE) AX(context) = (ULONG_PTR)page;
    return EXCEPTION_CONTINUE_EXECUTION;
}

/* A call through a pointer that was never set. */
static void call(const char *name, ULONG_PTR address, int times)
{
    void (*volatile function)(void) = (void (*)(void))address;
    int i, ok = 1;

    repair = RETURN_TO_CALLER;
    for (i = 0; i < times; i++) {
        memset(&seen, 0, sizeof seen);
        function();
        ok &= seen.count == 1 && seen.code == EXCEPTION_ACCESS_VIOLATION && seen.address == address && seen.about == address;
    }
    repair = PASS_ON;
    result(name, ok);
}

/* Code that counts in eax and touches a page that isn't allowed: the handler
 * allows it, and the code goes on from there. */
static void count(const char *name, const unsigned char *bytes, int length, int fault, int expected)
{
    DWORD old;
    int counted;

    memcpy(code, bytes, length);
    FlushInstructionCache(GetCurrentProcess(), code, length);
    memset(&seen, 0, sizeof seen);
    VirtualProtect(page, 4096, PAGE_NOACCESS, &old);
    repair = ALLOW_THE_PAGE;
#ifdef __x86_64__
    __asm__ volatile("callq *%1" : "=a"(counted) : "r"(code), "c"(page), "0"(0) : "rdx", "xmm0", "memory", "cc");
#else
    __asm__ volatile("call *%1" : "=a"(counted) : "r"(code), "c"(page), "0"(0) : "edx", "xmm0", "memory", "cc");
#endif
    repair = PASS_ON;
    result(name, seen.count == 1 && seen.address == (ULONG_PTR)code + fault && counted == expected);
}
#define COUNT(name, fault, expected, ...) do { \
    static const unsigned char bytes[] = { __VA_ARGS__ }; \
    count(name, bytes, sizeof bytes, fault, expected); } while (0)

/* The same with the page's address in the instruction. */
static void count_global(const char *name, unsigned char opcode, const char *before, const char *after, int fault)
{
    unsigned char bytes[32], *to = bytes;

    memcpy(to, before, strlen(before)); to += strlen(before);
    *to++ = opcode;
    memcpy(to, &page, sizeof page); to += sizeof page;
    memcpy(to, after, strlen(after)); to += strlen(after);
    count(name, bytes, to - bytes, fault, 1);
}

/* pop into memory: where the value goes, and the stack pointer a fault leaves. */
static void pops(void)
{
    ULONG_PTR before, after, popped, to[3] = { 1, 2, 3 };

#ifdef __x86_64__
    __asm__ volatile("movq %%rsp, %0; pushq $0x77; pushq $0x55; popq (%%rsp); popq %1; movq %%rsp, %2"
                     : "=m"(before), "=r"(popped), "=r"(after) :: "memory");
#else
    __asm__ volatile("movl %%esp, %0; pushl $0x77; pushl $0x55; popl (%%esp); popl %1; movl %%esp, %2"
                     : "=m"(before), "=r"(popped), "=r"(after) :: "memory");
#endif
    result("pop to where the stack pointer will be", popped == 0x55 && after == before);
#ifdef __x86_64__
    __asm__ volatile("pushq $0x66; popq 8(%0)" :: "r"(to) : "memory");
#else
    __asm__ volatile("pushl $0x66; popl 4(%0)" :: "r"(to) : "memory");
#endif
    result("pop into memory", to[0] == 1 && to[1] == 0x66 && to[2] == 3);

    memset(&seen, 0, sizeof seen);
    repair = POINT_AX_AT_PAGE;
#ifdef __x86_64__
    __asm__ volatile("movq %%rsp, %0; pushq $0x1234; xorl %%eax, %%eax; popq (%%rax); movq %%rsp, %1"
                     : "=m"(before), "=r"(after) :: "rax", "memory");
#else
    __asm__ volatile("movl %%esp, %0; pushl $0x1234; xorl %%eax, %%eax; popl (%%eax); movl %%esp, %1"
                     : "=m"(before), "=r"(after) :: "eax", "memory");
#endif
    repair = PASS_ON;
    result("a pop that faults leaves the stack pointer alone", seen.count == 1 && seen.sp == before - sizeof(void *));
    result("and pops once when it is repaired", *(ULONG_PTR *)page == 0x1234 && after == before);
}

#ifdef __x86_64__
/* In a 64-bit program gs finds the thread's own data. Windows leaves the base
 * alone when a program loads the selector that is there already. */
static void gs(void)
{
    ULONG_PTR teb = __readgsqword(0x30), moved_from, moved_to;

    __asm__ volatile("movq %%rsp, %0; .byte 0x66, 0x0f, 0xa8; .byte 0x66, 0x0f, 0xa9; movq %%rsp, %1" : "=r"(moved_from), "=r"(moved_to));
    result("push and pop gs, 16 bits", moved_from == moved_to && __readgsqword(0x30) == teb);
    __asm__ volatile("pushq %%gs; popq %%gs" ::: "memory");
    result("push and pop gs, 64 bits", __readgsqword(0x30) == teb);
    __asm__ volatile("movw %%gs, %%ax; movw %%ax, %%gs" ::: "rax");
    result("move gs away and back", __readgsqword(0x30) == teb);
}
#endif

/* The program itself again, with a word that says what to do. */
static HANDLE start(const char *what, PROCESS_INFORMATION *info)
{
    STARTUPINFOA startup = { sizeof startup };
    char name[MAX_PATH], line[MAX_PATH + 32];

    GetModuleFileNameA(NULL, name, sizeof name);
    sprintf(line, "\"%s\" %s", name, what);
    if (!CreateProcessA(name, line, NULL, NULL, FALSE, 0, NULL, NULL, &startup, info)) return NULL;
    return info->hProcess;
}

static void crash(const char *name, const char *what)
{
    PROCESS_INFORMATION info;
    DWORD ended = 0;
    HANDLE process = start(what, &info);

    if (process && WaitForSingleObject(process, 10000) == WAIT_TIMEOUT) {
        TerminateProcess(process, 1);
        printf("    it hung:\n");
    }
    GetExitCodeProcess(process, &ended);
    result(name, ended == EXCEPTION_ACCESS_VIOLATION);
}

/* Ends a thread of another process, then keeps its own threads coming and
 * going: whatever was let go must not have been this process's. */
static DWORD WINAPI nothing(void *argument) { return 0; }

static void end_a_thread_elsewhere(void)
{
    PROCESS_INFORMATION info;
    DWORD ended = 0;
    int i, ok;

    if (!start("wait", &info)) { result("ending a thread of another process", 0); return; }
    Sleep(200);
    ok = TerminateThread(info.hThread, 7);
    ok &= WaitForSingleObject(info.hThread, 10000) == WAIT_OBJECT_0 && GetExitCodeThread(info.hThread, &ended) && ended == 7;
    for (i = 0; i < 20; i++) {
        HANDLE thread = CreateThread(NULL, 0, nothing, NULL, 0, NULL);
        ok &= WaitForSingleObject(thread, 10000) == WAIT_OBJECT_0;
        CloseHandle(thread);
    }
    TerminateProcess(info.hProcess, 0);
    result("ending a thread of another process", ok);
}

static int as_child(const char *what)
{
    void (*volatile function)(void) = NULL;

    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (!strcmp(what, "wait")) Sleep(20000);
    if (!strcmp(what, "call-nonsense")) function = (void (*)(void))(ULONG_PTR)0x1234567812345678ull;
    function();
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1) return as_child(argv[1]);

    setvbuf(stdout, NULL, _IONBF, 0);
    AddVectoredExceptionHandler(1, on_exception);
    code = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    page = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);

    call("call address 0, five times", 0, 5);
    call("call address 16", 16, 2);
    COUNT("add; load", 3, 1, 0x83,0xc0,1, 0x8b,0x11, 0xc3);
    COUNT("add; add; load; add", 6, 3, 0x83,0xc0,1, 0x83,0xc0,1, 0x8b,0x11, 0x83,0xc0,1, 0xc3);
    COUNT("add; store; add", 3, 2, 0x83,0xc0,1, 0x89,0x11, 0x83,0xc0,1, 0xc3);
    COUNT("add; push; load; pop", 4, 1, 0x83,0xc0,1, 0x50, 0x8b,0x11, 0x58, 0xc3);
    COUNT("add; add to memory; add", 3, 2, 0x83,0xc0,1, 0x01,0x01, 0x83,0xc0,1, 0xc3);
    COUNT("add; load sixteen bytes; add", 3, 2, 0x83,0xc0,1, 0x0f,0x10,0x01, 0x83,0xc0,1, 0xc3);
    count_global("add; load from an address in the instruction", 0xa1, "\x31\xd2\x83\xc2\x01", "\x89\xd0\xc3", 5);
    count_global("add; store to an address in the instruction", 0xa3, "\x83\xc0\x01", "\xc3", 3);
    pops();
#ifdef __x86_64__
    gs();
#endif
    end_a_thread_elsewhere();
    crash("a program that calls address 0 ends", "call-nothing");
    crash("a program that calls a nonsense address ends", "call-nonsense");
    return failures;
}
