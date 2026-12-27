/* Events, semaphores and mutexes under pressure: is every signal received, by
 * exactly one waiter where it should be one, whatever else happens?
 *
 *   sync.exe [seconds for each part]
 *
 * Prints one line per part and exits with the number of parts that failed.
 * A part that loses a signal would wait for ever, so a watchdog ends the
 * program with code 100 when nothing moves for 20 seconds.
 */
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile LONG progress, done, finished;
static const char *volatile part = "start";
static int seconds = 2, failures;

static DWORD WINAPI watchdog(void *arg)
{
    LONG last = -1;
    for (int still = 0; !finished; still++) {
        Sleep(500);
        if (progress != last) still = 0;
        last = progress;
        if (still >= 40) {
            printf("%-52s NOTHING MOVES, a signal was lost\n", part);
            fflush(stdout);
            TerminateProcess(GetCurrentProcess(), 100);
        }
    }
    return 0;
}

static void result(int ok, const char *detail)
{
    printf("%-52s %s  %s\n", part, ok ? "right" : "WRONG", detail);
    if (!ok) failures++;
}

static unsigned rnd(unsigned *seed) { *seed ^= *seed << 13; *seed ^= *seed >> 17; *seed ^= *seed << 5; return *seed >> 4; }

static void CALLBACK count_apc(ULONG_PTR arg) { InterlockedIncrement((LONG *)arg); }

/* --- 1. Setting and at once resetting an event releases everyone who waits --- */

#define PULSE_THREADS 24
static HANDLE pulse_event, pulse_other, pulse_ready, pulse_back;

static DWORD WINAPI pulse_thread(void *arg)
{
    int kind = (int)(INT_PTR)arg % 4;
    HANDLE both[2] = {pulse_other, pulse_event};
    while (!done) {
        ReleaseSemaphore(pulse_ready, 1, NULL);
        if (kind == 0) WaitForSingleObject(pulse_event, INFINITE);
        else if (kind == 1) WaitForSingleObjectEx(pulse_event, INFINITE, TRUE);
        else WaitForMultipleObjectsEx(2, both, FALSE, INFINITE, kind == 3);
        InterlockedIncrement(&progress);
        if (done) break;
        ReleaseSemaphore(pulse_back, 1, NULL);
    }
    return 0;
}

static void test_pulse(int use_pulse)
{
    HANDLE threads[PULSE_THREADS];
    LONG rounds = 0, missed = 0;
    char text[64];
    part = use_pulse ? "PulseEvent releases all who wait" : "set and reset at once releases all who wait";
    done = 0;
    pulse_event = CreateEventW(0, TRUE, FALSE, 0);
    pulse_other = CreateEventW(0, TRUE, FALSE, 0);
    pulse_ready = CreateSemaphoreW(0, 0, 1000, 0);
    pulse_back = CreateSemaphoreW(0, 0, 1000, 0);
    for (int i = 0; i < PULSE_THREADS; i++) threads[i] = CreateThread(0, 0, pulse_thread, (void *)(INT_PTR)i, 0, 0);
    for (DWORD end = GetTickCount() + seconds * 1000; GetTickCount() < end; rounds++) {
        for (int i = 0; i < PULSE_THREADS; i++) WaitForSingleObject(pulse_ready, INFINITE);
        Sleep(1);  /* they said so just before they wait */
        if (use_pulse) PulseEvent(pulse_event);
        else { SetEvent(pulse_event); ResetEvent(pulse_event); }
        for (int i = 0; i < PULSE_THREADS; i++) {
            if (WaitForSingleObject(pulse_back, 200) == WAIT_OBJECT_0) continue;
            missed++;
            SetEvent(pulse_event);
            WaitForSingleObject(pulse_back, INFINITE);
            ResetEvent(pulse_event);
        }
    }
    done = 1;
    SetEvent(pulse_event);
    WaitForMultipleObjects(PULSE_THREADS, threads, TRUE, INFINITE);
    /* one may be held up for longer than that millisecond on a busy machine */
    sprintf(text, "%ld rounds of %d threads, %ld not released", rounds, PULSE_THREADS, missed);
    result(missed <= rounds / 500, text);
}

/* --- 2. Signals counted: nothing lost, nothing received twice --- */

#define OBJECTS 8            /* half semaphores, half events that reset themselves */
#define MAX_CONSUMERS 60     /* more than an object has room to list */
static HANDLE object[OBJECTS], stop_event, guard;
static volatile LONG sent[OBJECTS], received[OBJECTS], waiting[OBJECTS], apcs_sent, apcs_run, inside, shared, unowned, refused;
static int use_timeouts;

static DWORD WINAPI consumer(void *arg)
{
    unsigned seed = (unsigned)(INT_PTR)arg * 7919 + 17;
    HANDLE list[4];
    while (!done) {
        int a = rnd(&seed) % OBJECTS, b = rnd(&seed) % OBJECTS, kind = rnd(&seed) % 6, got = -1;
        DWORD timeout = use_timeouts ? rnd(&seed) % 3 : INFINITE, ret;
        if (b == a) b = (a + 1) % OBJECTS;
        InterlockedIncrement(&waiting[a]);
        switch (kind) {
        case 0:  /* one object */
            ret = WaitForSingleObject(object[a], timeout);
            if (ret == WAIT_OBJECT_0) got = a;
            break;
        case 1:  /* one object, and an APC may come */
            ret = WaitForSingleObjectEx(object[a], timeout, TRUE);
            if (ret == WAIT_OBJECT_0) got = a;
            break;
        case 2: case 3:  /* the first of several */
            list[0] = stop_event; list[1] = object[a]; list[2] = object[b];
            InterlockedIncrement(&waiting[b]);
            ret = WaitForMultipleObjectsEx(3, list, FALSE, timeout, kind == 3);
            InterlockedDecrement(&waiting[b]);
            if (ret == WAIT_OBJECT_0 + 1) got = a;
            if (ret == WAIT_OBJECT_0 + 2) got = b;
            break;
        case 4:  /* all of several; the mutex must really be ours then */
            list[0] = guard; list[1] = object[a];
            ret = WaitForMultipleObjects(2, list, TRUE, timeout);
            if (ret == WAIT_OBJECT_0) {
                got = a;
                if (InterlockedIncrement(&inside) != 1) InterlockedIncrement(&shared);
                InterlockedDecrement(&inside);
                if (!ReleaseMutex(guard)) InterlockedIncrement(&unowned);
            }
            break;
        default:  /* look, don't wait */
            ret = WaitForSingleObject(object[a], 0);
            if (ret == WAIT_OBJECT_0) got = a;
            break;
        }
        InterlockedDecrement(&waiting[a]);
        if (ret == WAIT_FAILED) InterlockedIncrement(&refused);
        if (got >= 0) { InterlockedIncrement(&received[got]); InterlockedIncrement(&progress); }
    }
    return 0;
}

static DWORD WINAPI producer(void *arg)
{
    unsigned seed = (unsigned)(INT_PTR)arg * 104729 + 3;
    DWORD end = GetTickCount() + seconds * 1000;
    while (GetTickCount() < end) {
        int i = rnd(&seed) % OBJECTS;
        if (i < OBJECTS / 2) {
            LONG n = 1 + rnd(&seed) % 3;
            if (sent[i] - received[i] > 1000) continue;
            InterlockedExchangeAdd(&sent[i], n);
            ReleaseSemaphore(object[i], n, NULL);
        } else if ((INT_PTR)arg == i % 4 && sent[i] == received[i]) {  /* one sender for each event, and only once it was received */
            InterlockedIncrement(&sent[i]);
            SetEvent(object[i]);
        }
        if (!(rnd(&seed) % 8)) YieldProcessor(); else if (!(rnd(&seed) % 64)) SwitchToThread();
    }
    return 0;
}

static void test_counted(int consumers, int timeouts, int suspend)
{
    static char title[80];
    HANDLE threads[MAX_CONSUMERS], producers[4];
    LONG total = 0, lost = 0, missing = 0, twice = 0;
    unsigned seed = 99;
    char text[192];
    sprintf(title, "%d threads%s%s, every signal counted", consumers, timeouts ? ", with timeouts" : "", suspend ? ", some frozen" : "");
    part = title;
    done = 0; use_timeouts = timeouts; shared = unowned = refused = apcs_sent = apcs_run = 0;
    for (int i = 0; i < OBJECTS; i++) {
        object[i] = i < OBJECTS / 2 ? CreateSemaphoreW(0, 0, 100000, 0) : CreateEventW(0, FALSE, FALSE, 0);
        sent[i] = received[i] = waiting[i] = 0;
    }
    stop_event = CreateEventW(0, TRUE, FALSE, 0);
    guard = CreateMutexW(0, FALSE, 0);
    for (int i = 0; i < consumers; i++) threads[i] = CreateThread(0, 0, consumer, (void *)(INT_PTR)i, 0, 0);
    for (int i = 0; i < 4; i++) producers[i] = CreateThread(0, 0, producer, (void *)(INT_PTR)i, 0, 0);
    while (WaitForMultipleObjects(4, producers, TRUE, 1) == WAIT_TIMEOUT) {
        HANDLE thread = threads[rnd(&seed) % consumers];
        if (suspend) { SuspendThread(thread); Sleep(rnd(&seed) % 2); ResumeThread(thread); }
        if (QueueUserAPC(count_apc, thread, (ULONG_PTR)&apcs_run)) apcs_sent++;
    }
    /* Now it gets quiet. A signal that stays while somebody waits for it is a lost one. */
    for (int still = 0; still < 100;) {
        int busy = 0;
        Sleep(10);
        for (int i = 0; i < OBJECTS; i++) if (sent[i] > received[i] && waiting[i]) busy = 1;
        if (!busy) break;
        still++;
        if (still == 100) for (int i = 0; i < OBJECTS; i++) if (sent[i] > received[i] && waiting[i]) lost++;
    }
    done = 1;
    SetEvent(stop_event);
    while (WaitForMultipleObjects(consumers, threads, TRUE, 1) == WAIT_TIMEOUT)
        for (int i = 0; i < OBJECTS; i++) {
            if (sent[i] != received[i]) continue;
            InterlockedIncrement(&sent[i]);
            if (i < OBJECTS / 2) ReleaseSemaphore(object[i], 1, NULL); else SetEvent(object[i]);
        }
    /* what is left in the objects must be what wasn't received */
    for (int i = 0; i < OBJECTS; i++) {
        while (WaitForSingleObject(object[i], 0) == WAIT_OBJECT_0) received[i]++;
        if (sent[i] > received[i]) missing += sent[i] - received[i];
        if (received[i] > sent[i]) twice += received[i] - sent[i];
        total += received[i];
    }
    for (int i = 0; i < consumers; i++) CloseHandle(threads[i]);
    for (int i = 0; i < OBJECTS; i++) CloseHandle(object[i]);
    CloseHandle(stop_event); CloseHandle(guard);
    sprintf(text, "%ld signals, %ld of %ld APCs", total, apcs_run, apcs_sent);
    if (lost || missing || twice || shared || unowned || refused)
        sprintf(text + strlen(text), "; %ld not delivered, %ld missing, %ld too many, mutex shared %ld, not owned %ld, waits refused %ld",
                lost, missing, twice, shared, unowned, refused);
    result(!lost && !missing && !twice && !shared && !unowned && !refused && apcs_run <= apcs_sent, text);
}

/* --- 3. An APC ends every kind of alertable wait --- */

static HANDLE never[3];

static DWORD WINAPI apc_thread(void *arg)
{
    int kind = (int)(INT_PTR)arg % 3;
    while (!done) {
        if (kind == 0) WaitForSingleObjectEx(never[0], INFINITE, TRUE);
        else if (kind == 1) WaitForMultipleObjectsEx(3, never, FALSE, INFINITE, TRUE);
        else WaitForMultipleObjectsEx(3, never, TRUE, INFINITE, TRUE);
        InterlockedIncrement(&progress);
    }
    return 0;
}

static void test_apc(void)
{
    HANDLE threads[9];
    LONG run[9] = {0}, rounds = 0;
    char text[64];
    part = "an APC ends an alertable wait";
    done = 0;
    for (int i = 0; i < 3; i++) never[i] = CreateEventW(0, i & 1, FALSE, 0);
    for (int i = 0; i < 9; i++) threads[i] = CreateThread(0, 0, apc_thread, (void *)(INT_PTR)i, 0, 0);
    for (DWORD end = GetTickCount() + seconds * 1000; GetTickCount() < end; rounds++) {
        for (int i = 0; i < 9; i++) QueueUserAPC(count_apc, threads[i], (ULONG_PTR)&run[i]);
        for (int i = 0; i < 9; i++) while (*(volatile LONG *)&run[i] <= rounds) SwitchToThread();
    }
    done = 1;
    for (int i = 0; i < 9; i++) QueueUserAPC(count_apc, threads[i], (ULONG_PTR)&run[i]);
    WaitForMultipleObjects(9, threads, TRUE, INFINITE);
    sprintf(text, "%ld rounds of 9 threads", rounds);
    result(1, text);
}

/* --- 4. Threads killed while they wait or hold something --- */

/* Wine doesn't give back the stack of a killed thread. A 32-bit program has room for about 2000 of
 * them, so there this part and the next one kill 800 and 600, however long they may take. */

static HANDLE kill_mutex, kill_event, kill_both[2];
static volatile LONG running[4];

static DWORD WINAPI victim(void *arg)
{
    for (;;) {
        if ((INT_PTR)arg & 1) WaitForSingleObject(kill_mutex, INFINITE);
        else WaitForMultipleObjects(2, kill_both, FALSE, INFINITE);
        YieldProcessor();
        ReleaseMutex(kill_mutex);
        running[(INT_PTR)arg]++;
    }
}

static void test_kill(void)
{
    LONG rounds = 0, abandoned = 0;
    char text[64];
    part = "threads killed while they wait or own a mutex";
    kill_mutex = kill_both[1] = CreateMutexW(0, FALSE, 0);
    kill_event = kill_both[0] = CreateEventW(0, TRUE, FALSE, 0);
    for (DWORD end = GetTickCount() + seconds * 1000; GetTickCount() < end && (sizeof(void *) == 8 || rounds < 200); rounds++) {
        HANDLE threads[4];
        for (int i = 0; i < 4; i++) running[i] = 0;
        for (int i = 0; i < 4; i++) threads[i] = CreateThread(0, 0, victim, (void *)(INT_PTR)i, 0, 0);
        /* one that is killed while it starts may hold the loader's lock, on Windows too */
        for (int i = 0; i < 4; i++) while (running[i] < 3) SwitchToThread();
        Sleep(rounds % 3);
        for (int i = 0; i < 4; i++) TerminateThread(threads[i], 0);
        WaitForMultipleObjects(4, threads, TRUE, INFINITE);
        switch (WaitForSingleObject(kill_mutex, INFINITE)) {
        case WAIT_ABANDONED: abandoned++;
        case WAIT_OBJECT_0: if (ReleaseMutex(kill_mutex)) break;
        default: failures++;
        }
        for (int i = 0; i < 4; i++) CloseHandle(threads[i]);
        InterlockedIncrement(&progress);
    }
    CloseHandle(kill_mutex); CloseHandle(kill_event);
    sprintf(text, "%ld rounds, the mutex was left behind %ld times", rounds, abandoned);
    result(1, text);
}

/* --- 5. A waiter that is frozen or killed as the signal comes leaves it to the others --- */

static HANDLE left_event, left_never;
static volatile LONG left_received, left_ready;

static DWORD WINAPI left_thread(void *several)
{
    HANDLE both[2] = {left_never, left_event};
    InterlockedIncrement(&left_ready);
    for (;;) {
        if (several) WaitForMultipleObjects(2, both, FALSE, INFINITE);
        else WaitForSingleObject(left_event, INFINITE);
        if (done) return 0;
        InterlockedIncrement(&left_received);
        InterlockedIncrement(&progress);
    }
}

/* 4 threads that get frozen or killed and 2 that don't; "several" says which of the 6 wait for several objects */
static LONG left_rounds(int kill, int several, LONG *rounds)
{
    HANDLE threads[6];
    LONG stuck = 0;
    unsigned seed = 7;
    int max_rounds = sizeof(void *) == 4 && kill ? 50 : 1 << 30;
    done = left_ready = 0;
    left_event = CreateEventW(0, FALSE, FALSE, 0);
    left_never = CreateEventW(0, TRUE, FALSE, 0);
    for (int i = 0; i < 6; i++) threads[i] = CreateThread(0, 0, left_thread, (void *)(INT_PTR)(several >> i & 1), 0, 0);
    for (DWORD end = GetTickCount() + seconds * 500; GetTickCount() < end && max_rounds--; ++*rounds) {
        LONG before;
        int when = rnd(&seed) % 5;
        while (left_ready < 6) SwitchToThread();
        if (rnd(&seed) % 2) Sleep(1);
        before = left_received;
        for (int i = 0; i < 5; i++) {
            if (i == when) SetEvent(left_event);
            if (i == 4) break;
            if (kill) TerminateThread(threads[i], 0); else SuspendThread(threads[i]);
        }
        for (DWORD give_up = GetTickCount() + 100; left_received == before && GetTickCount() < give_up;) SwitchToThread();
        /* nobody has it, although two are waiting */
        if (left_received == before && WaitForSingleObject(left_event, 0) == WAIT_OBJECT_0) stuck++;
        for (int i = 0; i < 4; i++) {
            if (!kill) { ResumeThread(threads[i]); continue; }
            WaitForSingleObject(threads[i], INFINITE);
            CloseHandle(threads[i]);
            InterlockedDecrement(&left_ready);
            threads[i] = CreateThread(0, 0, left_thread, (void *)(INT_PTR)(several >> i & 1), 0, 0);
        }
        InterlockedIncrement(&progress);
    }
    done = 1;
    while (WaitForMultipleObjects(6, threads, TRUE, 1) == WAIT_TIMEOUT) SetEvent(left_event);
    for (int i = 0; i < 6; i++) CloseHandle(threads[i]);
    CloseHandle(left_event); CloseHandle(left_never);
    return stuck;
}

static void test_left(int kill)
{
    LONG rounds = 0, stuck = 0;
    char text[64];
    part = kill ? "threads killed as a signal comes" : "threads frozen as a signal comes";
    stuck += left_rounds(kill, 0x3f, &rounds);
    stuck += left_rounds(kill, 0x00, &rounds);
    stuck += left_rounds(kill, 0x2a, &rounds);
    sprintf(text, "%ld rounds, %ld signals that nobody got", rounds, stuck);
    result(!stuck, text);
}

/* --- 6. Objects that come and go, some closed the moment they were signaled --- */

struct handshake { HANDLE go, back; };

static DWORD WINAPI handshake_thread(void *arg)
{
    struct handshake h;
    HANDLE *port = arg;
    while (!done) {
        WaitForSingleObject(port[0], INFINITE);
        if (done) break;
        h = *(struct handshake *)&port[2];
        SetEvent(port[1]);
        WaitForSingleObject(h.go, INFINITE);
        SetEvent(h.back);
        CloseHandle(h.back);   /* the other side has its own handle, or is already waiting */
    }
    return 0;
}

static void test_short_lived(void)
{
    HANDLE ports[8][4], threads[8];
    LONG rounds = 0, wrong = 0;
    char text[64];
    part = "events closed right after they were set";
    done = 0;
    for (int i = 0; i < 8; i++) {
        ports[i][0] = CreateEventW(0, FALSE, FALSE, 0);
        ports[i][1] = CreateEventW(0, FALSE, FALSE, 0);
        threads[i] = CreateThread(0, 0, handshake_thread, ports[i], 0, 0);
    }
    for (DWORD end = GetTickCount() + seconds * 1000; GetTickCount() < end; rounds++) {
        HANDLE *port = ports[rounds % 8], go, back, mine;
        go = CreateEventW(0, FALSE, FALSE, 0);
        back = CreateEventW(0, FALSE, FALSE, 0);
        DuplicateHandle(GetCurrentProcess(), back, GetCurrentProcess(), &mine, 0, FALSE, DUPLICATE_SAME_ACCESS);
        port[2] = go; port[3] = back;
        SignalObjectAndWait(port[0], port[1], INFINITE, FALSE);
        if (SignalObjectAndWait(go, mine, INFINITE, rounds & 1) != WAIT_OBJECT_0) wrong++;
        CloseHandle(mine);
        CloseHandle(go);
        InterlockedIncrement(&progress);
    }
    done = 1;
    for (int i = 0; i < 8; i++) SetEvent(ports[i][0]);
    WaitForMultipleObjects(8, threads, TRUE, INFINITE);
    sprintf(text, "%ld handshakes", rounds);
    result(!wrong, text);
}

/* --- 7. Two processes --- */

static int other_process(void)
{
    HANDLE go = OpenEventA(EVENT_ALL_ACCESS, FALSE, "meridian-sync-go"), back = OpenEventA(EVENT_ALL_ACCESS, FALSE, "meridian-sync-back");
    HANDLE mutex = OpenMutexA(MUTEX_ALL_ACCESS, FALSE, "meridian-sync-mutex"), list[2] = {mutex, go};
    for (;;) {
        if (WaitForMultipleObjects(2, list, TRUE, 10000) != WAIT_OBJECT_0) return 1;
        ReleaseMutex(mutex);
        SetEvent(back);
    }
}

static void test_processes(const char *self)
{
    HANDLE go = CreateEventA(0, FALSE, FALSE, "meridian-sync-go"), back = CreateEventA(0, FALSE, FALSE, "meridian-sync-back");
    HANDLE mutex = CreateMutexA(0, FALSE, "meridian-sync-mutex");
    STARTUPINFOA start = {sizeof start};
    PROCESS_INFORMATION info;
    LARGE_INTEGER a, b, f;
    char command[MAX_PATH + 16], text[96];
    LONG rounds = 0, wrong = 0;
    DWORD ret;
    part = "two processes hand a signal back and forth";
    sprintf(command, "\"%s\" other", self);
    if (!CreateProcessA(0, command, 0, 0, FALSE, 0, 0, 0, &start, &info)) { result(0, "no second process"); return; }
    SetEvent(go); WaitForSingleObject(back, INFINITE);
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
    for (DWORD end = GetTickCount() + seconds * 1000; GetTickCount() < end; rounds++) {
        SetEvent(go);
        if (WaitForSingleObject(back, 5000) != WAIT_OBJECT_0) { wrong++; break; }
        InterlockedIncrement(&progress);
    }
    QueryPerformanceCounter(&b);
    /* killed while it waits for both; killed while it owns the mutex can't be told apart from here */
    TerminateProcess(info.hProcess, 0);
    WaitForSingleObject(info.hProcess, INFINITE);
    ret = WaitForSingleObject(mutex, 5000);
    if (ret != WAIT_OBJECT_0 && ret != WAIT_ABANDONED) wrong++;
    ReleaseMutex(mutex);
    sprintf(text, "%ld rounds, %.1f us each", rounds, (b.QuadPart - a.QuadPart) * 1e6 / f.QuadPart / (rounds ? rounds : 1));
    result(!wrong, text);
}

/* --- 9. Tens of thousands of handles, as a large game has them --- */

static void test_many(void)
{
    enum { COUNT = 40000 };
    static HANDLE events[COUNT];
    int i, opened = 0, set = 0, unset = 0;
    char detail[80];

    part = "40000 events open at once";
    for (i = 0; i < COUNT; i++, progress++) opened += (events[i] = CreateEventW(NULL, FALSE, FALSE, NULL)) != NULL;
    for (i = 0; i < COUNT; i++, progress++) SetEvent(events[i]);
    for (i = 0; i < COUNT; i++, progress++) set += WaitForSingleObject(events[i], 0) == WAIT_OBJECT_0;
    for (i = 0; i < COUNT; i++, progress++) unset += WaitForSingleObject(events[i], 0) == WAIT_TIMEOUT;
    for (i = 0; i < COUNT; i++, progress++) CloseHandle(events[i]);
    snprintf(detail, sizeof(detail), "%d opened, %d of them set once", opened, min(set, unset));
    result(opened == COUNT && set == COUNT && unset == COUNT, detail);
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "other")) return other_process();
    if (argc > 1) seconds = atoi(argv[1]);
    setvbuf(stdout, NULL, _IONBF, 0);
    CreateThread(0, 0, watchdog, 0, 0, 0);
    test_pulse(0);
    test_pulse(1);
    test_counted(6, 0, 0);
    test_counted(30, 0, 0);
    test_counted(60, 0, 0);
    test_counted(30, 1, 0);
    test_counted(30, 0, 1);
    test_counted(30, 1, 1);
    test_apc();
    test_kill();
    test_left(0);
    test_left(1);
    test_short_lived();
    test_processes(argv[0]);
    test_many();
    finished = 1;
    ExitProcess(failures);
}
