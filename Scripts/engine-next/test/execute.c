/* Every way a program can make code at run time and run it: does it run, and
 * is what runs the code that is there now?
 *
 *   execute.exe             prints one line per way, exits with the number that failed
 *
 * Built twice as a 32-bit program: one that says it can live with data
 * execution prevention, and one that doesn't say so, like games from before
 * about 2006. Windows lets that one run code from any memory it can read.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef int (*function)(void);
static int failures;

/* mov eax, value; ret */
static void write_code(void *to, int value)
{
    unsigned char code[6] = {0xb8};
    memcpy(code + 1, &value, 4);
    code[5] = 0xc3;
    memcpy(to, code, sizeof code);
}

static void *volatile running;
static int guards;

/* a function that isn't allowed to run returns -1 to its caller */
static LONG WINAPI refused(EXCEPTION_POINTERS *info)
{
    CONTEXT *context = info->ContextRecord;
    if (info->ExceptionRecord->ExceptionCode == EXCEPTION_GUARD_PAGE && info->ExceptionRecord->ExceptionAddress == running
        && info->ExceptionRecord->ExceptionInformation[1] == (ULONG_PTR)running) {
        guards++;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION
        || info->ExceptionRecord->ExceptionAddress != running) return EXCEPTION_CONTINUE_SEARCH;
#ifdef __x86_64__
    context->Rax = -1;
    context->Rip = *(DWORD64 *)context->Rsp;
    context->Rsp += 8;
#else
    context->Eax = -1;
    context->Eip = *(DWORD *)context->Esp;
    context->Esp += 4;
#endif
    return EXCEPTION_CONTINUE_EXECUTION;
}

static __attribute__((noinline)) int run(void *code)
{
    running = code;
    return ((function)code)();
}

/* runs it, changes it through "write", runs it again */
static void check(const char *name, void *execute, void *write, int should_run)
{
    int first, second, ok;
    write_code(write, 1111);
    first = run(execute);
    write_code(write, 2222);
    /* an x86 processor sees the change by itself, but not through another address */
    if (write != execute) FlushInstructionCache(GetCurrentProcess(), execute, 6);
    second = run(execute);
    ok = should_run ? first == 1111 && second == 2222 : first == -1 && second == -1;
    if (!ok) failures++;
    printf("    %-52s %s", name, ok ? "right" : "WRONG");
    if (!ok) printf("   first %d, changed %d, should be %s", first, second, should_run ? "1111 and 2222" : "refused");
    printf("\n");
}

/* Memory with a guard raises an exception on the first access only. Copy
 * protections run code from it, as a debugger would swallow the exception. */
static void check_guard(const char *name, void *code, DWORD protection, int should_run)
{
    DWORD old;
    int first, second, ok, expected = should_run ? 1111 : -1;
    VirtualProtect(code, 4096, PAGE_READWRITE, &old);
    write_code(code, 1111);
    VirtualProtect(code, 4096, protection | PAGE_GUARD, &old);
    guards = 0;
    first = run(code);
    second = run(code);
    ok = first == expected && second == expected && guards == 1;
    if (!ok) failures++;
    printf("    %-52s %s", name, ok ? "right" : "WRONG");
    if (!ok) printf("   first %d, then %d, should be %d; %d guard exceptions, should be 1", first, second, expected, guards);
    printf("\n");
}

static char data_section[4096] = {1};

static DWORD WINAPI on_a_thread(void *code) { return run(code); }

int main(void)
{
    char *memory, *other, stack[64];
    HANDLE section, thread;
    DWORD old, flags = 0, result;
    BOOL permanent = TRUE, free_for_all;

    setvbuf(stdout, NULL, _IONBF, 0);
    AddVectoredExceptionHandler(1, refused);
    free_for_all = sizeof(void *) == 4 && GetProcessDEPPolicy(GetCurrentProcess(), &flags, &permanent) && !(flags & PROCESS_DEP_ENABLE);
    printf("    data execution prevention: %s\n", free_for_all ? "off" : "on");

    memory = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    check("allocated to run and write", memory, memory, 1);

    memory = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    check("allocated to write only", memory, memory, free_for_all);
    VirtualProtect(memory, 4096, PAGE_EXECUTE_READWRITE, &old);
    check("then allowed to run", memory, memory, 1);
    VirtualProtect(memory, 4096, PAGE_READWRITE, &old);
    check("then forbidden again", memory, memory, free_for_all);
    check_guard("with a guard, to run and write", memory, PAGE_EXECUTE_READWRITE, 1);
    check_guard("with a guard, to run", memory, PAGE_EXECUTE_READ, 1);
    check_guard("with a guard, to write only", memory, PAGE_READWRITE, free_for_all);

    section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_EXECUTE_READWRITE, 0, 65536, NULL);
    memory = MapViewOfFile(section, FILE_MAP_READ | FILE_MAP_WRITE | FILE_MAP_EXECUTE, 0, 0, 65536);
    check("mapped to run and write", memory, memory, 1);
    UnmapViewOfFile(memory);
    other = MapViewOfFile(section, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 65536);
    memory = MapViewOfFile(section, FILE_MAP_READ | FILE_MAP_EXECUTE, 0, 0, 65536);
    check("mapped twice, one to run and one to write", memory, other, 1);
    check("the one to write", other, other, free_for_all);
    thread = CreateThread(NULL, 0, on_a_thread, memory, 0, NULL);
    WaitForSingleObject(thread, INFINITE);
    GetExitCodeThread(thread, &result);
    printf("    %-52s %s\n", "the one to run, on another thread", result == 2222 ? "right" : "WRONG");
    if (result != 2222) failures++;
    UnmapViewOfFile(memory);
    memory = VirtualAlloc(memory, 65536, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (memory) check("memory to write only, where that one was", memory, memory, free_for_all);
    if (memory) VirtualFree(memory, 0, MEM_RELEASE);
    if (memory && run(memory) == -1) {
        memory = MapViewOfFileEx(section, FILE_MAP_READ | FILE_MAP_WRITE | FILE_MAP_EXECUTE, 0, 0, 65536, memory);
        if (memory) check("mapped to run, where running failed before", memory, memory, 1);
    }

    memory = HeapAlloc(GetProcessHeap(), 0, 64);
    check("on the heap", memory, memory, free_for_all);
    memory = HeapAlloc(HeapCreate(HEAP_CREATE_ENABLE_EXECUTE, 0, 0), 0, 64);
    check("on a heap made for code", memory, memory, 1);
    check("on the stack", stack, stack, free_for_all);
    check("in the program's data", data_section, data_section, free_for_all);
    VirtualProtect(data_section, sizeof data_section, PAGE_EXECUTE_READWRITE, &old);
    check("in the program's data, allowed to run", data_section, data_section, 1);
    VirtualProtect((void *)write_code, 16, PAGE_EXECUTE_READWRITE, &old);
    check("over the program's own code", (void *)on_a_thread, (void *)on_a_thread, VirtualProtect((void *)on_a_thread, 16, PAGE_EXECUTE_READWRITE, &old));
    return failures;
}
