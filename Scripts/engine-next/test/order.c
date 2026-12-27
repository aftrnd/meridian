/*
 * Does a thread see another one's writes in the order they were made?
 *
 * Every x86 processor promises it, and programs rely on it without knowing:
 * a thread fills in some data, then sets a flag, and whoever sees the flag
 * reads the data. Arm's processors promise nothing of the kind, so an engine
 * on one has to see to it, on every thread (Dec 16 2026: ours did on the
 * first one only, and one look in fifty found old data behind a new flag).
 *
 * One thread writes, three read, over memory that is far apart. Every run
 * looks tens of thousands of times; not one may be out of order.
 */
#include <windows.h>
#include <stdio.h>

#define CELLS   4096
#define ROUNDS  3000
#define READERS 3

typedef struct { volatile LONG value; char apart[252]; } cell;

static cell data[CELLS], flag[CELLS];
static volatile LONG round_now, done, wrong, seen;

/* not the cell next door: its data would arrive together with the flag */
static unsigned elsewhere(unsigned i) { return i * 2654435761u % CELLS; }

static void wait_for_round(LONG r)
{
    while (InterlockedCompareExchange(&round_now, 0, 0) != r) { }
}

static DWORD WINAPI writer(void *arg)
{
    for (LONG r = 1; r <= ROUNDS; r++)
    {
        wait_for_round(r);
        for (unsigned i = 0; i < CELLS; i++)
        {
            data[elsewhere(i)].value = r;
            flag[i].value = r;
        }
        InterlockedIncrement(&done);
    }
    return 0;
}

static DWORD WINAPI reader(void *arg)
{
    LONG my_wrong = 0, my_seen = 0;

    for (LONG r = 1; r <= ROUNDS; r++)
    {
        wait_for_round(r);
        for (unsigned i = 0; i < CELLS; i++)
        {
            LONG f = flag[i].value;
            LONG d = data[elsewhere(i)].value;
            if (f != r) continue;
            my_seen++;
            if (d != r) my_wrong++;
        }
        InterlockedIncrement(&done);
    }
    InterlockedExchangeAdd(&wrong, my_wrong);
    InterlockedExchangeAdd(&seen, my_seen);
    return 0;
}

int main(void)
{
    HANDLE threads[READERS + 1];

    threads[0] = CreateThread(NULL, 0, writer, NULL, 0, NULL);
    for (int i = 1; i <= READERS; i++) threads[i] = CreateThread(NULL, 0, reader, NULL, 0, NULL);
    for (LONG r = 1; r <= ROUNDS; r++)
    {
        InterlockedExchange(&done, 0);
        InterlockedExchange(&round_now, r);
        while (InterlockedCompareExchange(&done, 0, 0) <= READERS) { }
    }
    WaitForMultipleObjects(READERS + 1, threads, TRUE, INFINITE);
    printf("    %s  %ld of %ld writes seen out of order\n", wrong ? "WRONG" : "ok   ", wrong, seen);
    return wrong != 0;
}
