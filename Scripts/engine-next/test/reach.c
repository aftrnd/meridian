/* One program reaching into another that is running: launchers, overlays, mod
 * loaders and debuggers take memory inside a game, write code there and change
 * what may be done with it. Does the game go on, and does it run what was
 * written?
 *
 *   reach.exe               prints one line per rule, exits with the number that failed
 *
 * The other program is this one again, at first with threads that make and run
 * code of their own the whole time, then without them.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define THREADS 6
#define ROUNDS 300
#define OWN 2000
#define MANY 1000
#define PASSES 5

typedef int (*function)(void);

/* what both programs see */
struct shared {
    volatile LONG done[THREADS];     /* pieces of code each thread has made and run */
    volatile LONG own_wrong;
    void *volatile code;             /* the piece from outside, what it should return, and what it did */
    volatile LONG expected, returned;
    volatile LONG many_wrong, frames_wrong;
};

/* mov eax, value; ret */
static void make_code(unsigned char code[6], int value)
{
    code[0] = 0xb8;
    memcpy(code + 1, &value, 4);
    code[5] = 0xc3;
}

static struct shared *open_shared(const char *name)
{
    HANDLE mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(struct shared), name);
    return MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0);
}

static struct shared *shared;
static HANDLE written, ran;

static DWORD WINAPI worker(void *argument)
{
    int me = (int)(INT_PTR)argument, i;
    for (i = 0; i < OWN; i++) {
        unsigned char code[6];
        DWORD old;
        void *memory = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        make_code(code, me * OWN + i);
        memcpy(memory, code, sizeof code);
        VirtualProtect(memory, 4096, PAGE_EXECUTE_READ, &old);
        if (((function)memory)() != me * OWN + i) InterlockedIncrement(&shared->own_wrong);
        VirtualFree(memory, 0, MEM_RELEASE);
        InterlockedIncrement(&shared->done[me]);
    }
    return 0;
}

static void run_pieces(void)
{
    int i;
    for (i = 0; i < ROUNDS; i++) {
        WaitForSingleObject(written, INFINITE);
        shared->returned = ((function)shared->code)();
        SetEvent(ran);
    }
}

static int reached(void)
{
    HANDLE threads[THREADS];
    int i, j;
    for (i = 0; i < THREADS; i++) threads[i] = CreateThread(NULL, 0, worker, (void *)(INT_PTR)i, 0, NULL);
    run_pieces();
    WaitForMultipleObjects(THREADS, threads, TRUE, INFINITE);
    run_pieces();
    for (i = 0; i < 2; i++) {
        WaitForSingleObject(written, INFINITE);
        for (j = 0; j < MANY; j++)
            if (((function)((char *)shared->code + j * 16))() != shared->expected + j) shared->many_wrong++;
        SetEvent(ran);
    }
    /* a frame at a time, while the other one goes on writing */
    while (WaitForSingleObject(written, 20) == WAIT_TIMEOUT) ((function)shared->code)();
    for (j = 0; j < MANY; j++)
        if (((function)((char *)shared->code + j * 16))() != shared->expected + j) shared->frames_wrong++;
    SetEvent(ran);
    return 0;
}

static int failures;
static void check(const char *name, int right, const char *what)
{
    printf("%-44s %s%s%s\n", name, right ? "right" : "WRONG", right ? "" : ": ", right ? "" : what);
    fflush(stdout);
    if (!right) failures++;
}

/* One piece of memory keeps being written to, like a patched function; the rest
 * is new each time and given back after. */
static void write_pieces(HANDLE process, const char *goes_on, const char *runs)
{
    void *same = VirtualAllocEx(process, NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    int i, rounds = 0, wrong = 0;
    char what[80];
    SIZE_T size;
    DWORD old;

    for (i = 0; i < ROUNDS; i++) {
        unsigned char code[6];
        void *memory = same;
        make_code(code, 1000000 + i);
        if (i % 2) memory = VirtualAllocEx(process, NULL, 65536, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        WriteProcessMemory(process, memory, code, sizeof code, &size);
        if (i % 2) VirtualProtectEx(process, memory, 65536, PAGE_EXECUTE_READ, &old);
        FlushInstructionCache(process, memory, sizeof code);
        shared->code = memory;
        shared->expected = 1000000 + i;
        SetEvent(written);
        if (WaitForSingleObject(ran, 10000)) break;
        rounds++;
        if (shared->returned != shared->expected) wrong++;
        if (i % 2) VirtualFreeEx(process, memory, 0, MEM_RELEASE);
    }
    snprintf(what, sizeof what, "stands still after %d of %d pieces", rounds, ROUNDS);
    check(goes_on, rounds == ROUNDS, what);
    snprintf(what, sizeof what, "%d of %d returned something else", wrong, rounds);
    check(runs, !wrong, what);
}

/* A loader that patches a whole library while the program waits, then again and
 * again while it runs. */
static void write_many(HANDLE process)
{
    char *memory = VirtualAllocEx(process, NULL, MANY * 16, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    char what[80];
    SIZE_T size;
    int i, j, refused = 0;

    for (i = 0; i < 2; i++) {
        for (j = 0; j < MANY; j++) {
            unsigned char code[6];
            make_code(code, 2000000 + i * MANY + j);
            WriteProcessMemory(process, memory + j * 16, code, sizeof code, &size);
        }
        shared->code = memory;
        shared->expected = 2000000 + i * MANY;
        SetEvent(written);
        if (WaitForSingleObject(ran, 10000)) break;
    }
    snprintf(what, sizeof what, "%ld of %d returned something else", shared->many_wrong, 2 * MANY);
    check("and when it wrote a thousand at once", i == 2 && !shared->many_wrong, i == 2 ? what : "stands still");
    if (i < 2) return;

    for (i = 0; i < PASSES; i++)
        for (j = 0; j < MANY; j++) {
            unsigned char code[6];
            make_code(code, 3000000 + i * MANY + j);
            if (!WriteProcessMemory(process, memory + j * 16, code, sizeof code, &size)) refused++;
        }
    shared->expected = 3000000 + (PASSES - 1) * MANY;
    SetEvent(written);
    i = WaitForSingleObject(ran, 10000);
    snprintf(what, sizeof what, "%ld of %d returned something else", shared->frames_wrong, MANY);
    check("and thousands from one frame to the next", !i && !shared->frames_wrong, i ? "stands still" : what);
    snprintf(what, sizeof what, "%d of %d refused", refused, PASSES * MANY);
    check("none of its writes is refused", !refused, what);
}

int main(int argc, char **argv)
{
    char name[64], path[MAX_PATH], line[MAX_PATH + 80], what[160];
    STARTUPINFOA startup = {sizeof startup};
    PROCESS_INFORMATION process;
    int i, total = 0;
    DWORD ended;

    snprintf(name, sizeof name, "reach-%lu", argc > 1 ? strtoul(argv[1], NULL, 10) : GetCurrentProcessId());
    shared = open_shared(name);
    snprintf(line, sizeof line, "%s-written", name);
    written = CreateEventA(NULL, FALSE, FALSE, line);
    snprintf(line, sizeof line, "%s-ran", name);
    ran = CreateEventA(NULL, FALSE, FALSE, line);
    if (argc > 1) return reached();

    GetModuleFileNameA(NULL, path, sizeof path);
    snprintf(line, sizeof line, "\"%s\" %lu", path, GetCurrentProcessId());
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) return 1;

    write_pieces(process.hProcess, "goes on while another program reaches in", "runs the code another program wrote");
    write_pieces(process.hProcess, "goes on when nothing else runs in it", "and then runs what another program wrote");
    write_many(process.hProcess);

    ended = WaitForSingleObject(process.hProcess, 20000);
    for (i = 0; i < THREADS; i++) total += shared->done[i];
    snprintf(what, sizeof what, "stands still after %d of %d", total, THREADS * OWN);
    check("its own threads get to their end", !ended, what);
    snprintf(what, sizeof what, "%ld returned something else", shared->own_wrong);
    check("its own code is right", !shared->own_wrong, what);
    if (ended) TerminateProcess(process.hProcess, 1);
    return failures;
}
