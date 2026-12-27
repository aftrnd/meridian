/* A garbage collector's way of stopping a program: it suspends every thread,
 * reads its registers, works on while they stand, and lets them go again. The
 * emulator and the system have locks of their own. Is a thread ever stopped
 * with one in its hands that the collector needs?
 *
 *   suspend.exe             prints one line per rule, exits with the number that failed
 *
 * The threads make, run and throw away code the whole time, as C#'s runtime
 * does, and so does the one that stops them. Then the same while another
 * program (this one again) keeps writing to this one's memory.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define THREADS 6
#define ROUNDS 2000
#define PATIENCE 5000       /* ms without a round before it counts as standing still */

typedef int (*function)(void);

static HANDLE threads[THREADS];
static volatile LONG pieces[THREADS], wrong, rounds, moved, stuck, done;

static int make_and_run(int value)
{
    unsigned char code[6] = {0xb8, 0, 0, 0, 0, 0xc3};   /* mov eax, value; ret */
    void *memory = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    DWORD old;
    int right;
    memcpy(code + 1, &value, 4);
    memcpy(memory, code, sizeof code);
    VirtualProtect(memory, 4096, PAGE_EXECUTE_READ, &old);
    right = ((function)memory)() == value;
    VirtualFree(memory, 0, MEM_RELEASE);
    return right;
}

static DWORD WINAPI worker(void *argument)
{
    int me = (int)(INT_PTR)argument;
    while (!done)
    {
        if (!make_and_run(me * 1000000 + pieces[me])) InterlockedIncrement(&wrong);
        InterlockedIncrement(&pieces[me]);
    }
    return 0;
}

static DWORD WINAPI collector(void *argument)
{
    int i;
    for (rounds = 0; rounds < ROUNDS && !stuck; InterlockedIncrement(&rounds))
    {
        LONG before[THREADS];
        CONTEXT context;
        for (i = 0; i < THREADS; i++) SuspendThread(threads[i]);
        for (i = 0; i < THREADS; i++)
        {
            context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
            GetThreadContext(threads[i], &context);     /* stopped once this is back */
            before[i] = pieces[i];
        }
        if (!make_and_run(-rounds)) InterlockedIncrement(&wrong);
        for (i = 0; i < THREADS; i++) if (pieces[i] != before[i]) InterlockedIncrement(&moved);
        for (i = 0; i < THREADS; i++) ResumeThread(threads[i]);
    }
    return 0;
}

static int failures;
static void check(const char *name, int right, const char *what)
{
    printf("%-44s %s%s%s\n", name, right ? "right" : "WRONG", right ? "" : ": ", right ? "" : what);
    fflush(stdout);
    if (!right) failures++;
}

static void collect(const char *goes_on)
{
    HANDLE thread;
    LONG last = -1;
    char what[80];
    int i;

    stuck = rounds = 0;
    thread = CreateThread(NULL, 0, collector, NULL, 0, NULL);
    while (WaitForSingleObject(thread, PATIENCE))
    {
        if (last == rounds)
        {
            /* letting them go sets it free */
            snprintf(what, sizeof what, "stands still after %ld of %d rounds", rounds, ROUNDS);
            stuck = 1;
            for (i = 0; i < THREADS; i++) ResumeThread(threads[i]);
        }
        last = rounds;
    }
    CloseHandle(thread);
    check(goes_on, !stuck, what);
}

/* the other program: writes until it's told to stop */
static int writer(HANDLE process, char *memory)
{
    char zero[16] = {0};
    SIZE_T size;
    int i;
    for (i = 0; WriteProcessMemory(process, memory + 16 * (i % 256), zero, sizeof zero, &size); i++)
        FlushInstructionCache(process, memory + 16 * (i % 256), sizeof zero);
    return 0;
}

int main(int argc, char **argv)
{
    char path[MAX_PATH], line[MAX_PATH + 80], what[80];
    STARTUPINFOA startup = {sizeof startup};
    PROCESS_INFORMATION process;
    void *memory;
    int i;

    if (argc > 2)
        return writer(OpenProcess(PROCESS_ALL_ACCESS, FALSE, strtoul(argv[1], NULL, 10)), (char *)(ULONG_PTR)_strtoui64(argv[2], NULL, 16));

    make_and_run(1);
    for (i = 0; i < THREADS; i++) threads[i] = CreateThread(NULL, 0, worker, (void *)(INT_PTR)i, 0, NULL);
    collect("no stopped thread holds up the one at work");

    memory = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    GetModuleFileNameA(NULL, path, sizeof path);
    snprintf(line, sizeof line, "\"%s\" %lu %I64x", path, GetCurrentProcessId(), (unsigned __int64)(ULONG_PTR)memory);
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) return 1;
    collect("nor while another program writes to this one");
    TerminateProcess(process.hProcess, 0);

    done = 1;
    check("every thread gets to its end", !WaitForMultipleObjects(THREADS, threads, TRUE, PATIENCE), "one stands still");
    snprintf(what, sizeof what, "%ld ran on", moved);
    check("a stopped thread stands still", !moved, what);
    snprintf(what, sizeof what, "%ld returned something else", wrong);
    check("the code is right", !wrong, what);
    return failures;
}
