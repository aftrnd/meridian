/* ontime: does everything that waits for a short time end on time, and never early?
 *
 * Games keep their frame rate by sleeping for a few milliseconds. Prints one line for each kind
 * of wait, with how much too long it took, and "right" or "wrong". Wrong is: ended early, said
 * the wrong thing, or (half of them) more than LATE microseconds too long.
 *
 * Then: is the time stamp counter as fast as the processor is said to be, in every place that says
 * it? Games wait a moment by counting it, for about as long as it takes on a PC of 3 to 5 GHz.
 *
 * Copyright 2026 Meridian
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <winternl.h>
#include <powerbase.h>
#include <cpuid.h>
#include <x86intrin.h>
#include <stdio.h>
#include <stdlib.h>

#define TIMES 100
#define LATE  300

static LARGE_INTEGER freq;
static CRITICAL_SECTION cs;
static CONDITION_VARIABLE cv;
static HANDLE event, pair[2], timer;
static LONG value, go, wrong;

static double now(void) { LARGE_INTEGER t; QueryPerformanceCounter( &t ); return t.QuadPart * 1e6 / freq.QuadPart; }
static int compare( const void *a, const void *b ) { double d = *(double *)a - *(double *)b; return d < 0 ? -1 : d > 0; }

static BOOL wait_sleep( DWORD ms ) { Sleep( ms ); return TRUE; }
static BOOL wait_event( DWORD ms ) { return WaitForSingleObject( event, ms ) == WAIT_TIMEOUT; }
static BOOL wait_two( DWORD ms ) { return WaitForMultipleObjects( 2, pair, FALSE, ms ) == WAIT_TIMEOUT; }
static BOOL wait_address( DWORD ms ) { LONG zero = 0; return !WaitOnAddress( &value, &zero, sizeof(zero), ms ) && GetLastError() == ERROR_TIMEOUT; }
static BOOL wait_condition( DWORD ms )
{
    BOOL ret;
    EnterCriticalSection( &cs );
    ret = !SleepConditionVariableCS( &cv, &cs, ms ) && GetLastError() == ERROR_TIMEOUT;
    LeaveCriticalSection( &cs );
    return ret;
}
static BOOL wait_timer( DWORD ms )
{
    LARGE_INTEGER due;
    due.QuadPart = -10000ll * ms;
    return SetWaitableTimer( timer, &due, 0, NULL, NULL, FALSE ) && !WaitForSingleObject( timer, 1000 );
}

static void test( const char *name, BOOL (*wait)( DWORD ), DWORD ms )
{
    double late[TIMES], start;
    int i, bad = 0;

    for (i = 0; i < TIMES; i++)
    {
        start = now();
        if (!wait( ms )) bad++;
        late[i] = now() - start - ms * 1000.0;
    }
    qsort( late, TIMES, sizeof(late[0]), compare );
    /* the system's clock and the counter may differ by a step of the clock */
    if (late[0] < -1 || late[TIMES / 2] > LATE) bad++;
    if (bad) wrong++;
    printf( "%-24s %3lu ms: first %6.0f, half %6.0f, 90%% %6.0f, worst %6.0f us too long: %s\n", name, ms,
            late[0], late[TIMES / 2], late[TIMES * 9 / 10], late[TIMES - 1], bad ? "wrong" : "right" );
    fflush( stdout );
}

/* A wait that is woken before its time leaves its timeout behind. The next one must not end by it. */
static DWORD WINAPI waker( void *arg )
{
    int i;
    for (i = 0; i < TIMES; i++)
    {
        while (InterlockedCompareExchange( &go, 2, 1 ) != 1) SwitchToThread();
        Sleep( 1 );
        InterlockedExchange( &value, 1 );
        WakeByAddressAll( &value );
        while (InterlockedCompareExchange( &go, 4, 3 ) != 3) SwitchToThread();
        Sleep( 12 );   /* the first wait's 5 ms run out meanwhile */
        InterlockedExchange( &value, 2 );
        WakeByAddressAll( &value );
    }
    return 0;
}

static void test_left_over(void)
{
    HANDLE thread = CreateThread( NULL, 0, waker, NULL, 0, NULL );
    int i, bad = 0;
    LONG old;

    for (i = 0; i < TIMES; i++)
    {
        InterlockedExchange( &value, 0 );
        InterlockedExchange( &go, 1 );
        for (old = 0; !value;) if (!WaitOnAddress( &value, &old, sizeof(old), 5 )) break;
        while (!InterlockedCompareExchange( &value, 0, 0 )) SwitchToThread();
        InterlockedExchange( &go, 3 );
        for (old = 1; value == 1;) if (!WaitOnAddress( &value, &old, sizeof(old), i & 1 ? 60 : INFINITE )) { bad++; break; }
        while (InterlockedCompareExchange( &value, 0, 0 ) != 2) SwitchToThread();
    }
    WaitForSingleObject( thread, INFINITE );
    if (bad) wrong++;
    printf( "%-24s %d of %d ended by an older wait's time: %s\n", "a time left over", bad, TIMES, bad ? "wrong" : "right" );
}

static void test_speed(void)
{
    struct { ULONG number, max, current, limit, max_idle, idle; } power[256] = {{0}};
    unsigned int a = 0, b = 0, c = 0, d = 0;
    DWORD registry = 0, size = sizeof(registry);
    double start = now(), counter, leaf;
    unsigned long long from = __rdtsc();
    BOOL right;

    while (now() - start < 200000) ;
    counter = (__rdtsc() - from) / (now() - start);
    __get_cpuid_count( 0x15, 0, &a, &b, &c, &d );
    leaf = a ? (double)c * b / a / 1e6 : 0;
    RegGetValueW( HKEY_LOCAL_MACHINE, L"Hardware\\Description\\System\\CentralProcessor\\0", L"~MHz",
                  RRF_RT_REG_DWORD, NULL, &registry, &size );
    CallNtPowerInformation( ProcessorInformation, NULL, 0, power, sizeof(power) );
    right = counter > 2900 && counter < 6000 && abs( (int)counter - (int)registry ) < 50 &&
            abs( (int)counter - (int)power[0].max ) < 50 && (!a || abs( (int)counter - (int)leaf ) < 50);
    if (!right) wrong++;
    printf( "counter %.0f MHz, processor %.0f, registry %lu, power information %lu: %s\n",
            counter, leaf, registry, power[0].max, right ? "right" : "wrong" );
}

int main(void)
{
    static const DWORD lengths[] = { 1, 5, 12, 40 };
    int i;

    QueryPerformanceFrequency( &freq );
    InitializeCriticalSection( &cs );
    event = CreateEventW( NULL, FALSE, FALSE, NULL );
    pair[0] = CreateEventW( NULL, FALSE, FALSE, NULL );
    pair[1] = CreateEventW( NULL, TRUE, FALSE, NULL );
    timer = CreateWaitableTimerW( NULL, FALSE, NULL );
    for (i = 0; i < 4; i++)
    {
        test( "Sleep", wait_sleep, lengths[i] );
        test( "waitable timer", wait_timer, lengths[i] );
        test( "event", wait_event, lengths[i] );
        test( "two events", wait_two, lengths[i] );
        test( "WaitOnAddress", wait_address, lengths[i] );
        test( "condition variable", wait_condition, lengths[i] );
    }
    test_left_over();
    test_speed();
    printf( wrong ? "ontime: %ld wrong\n" : "ontime: all right\n", wrong );
    return wrong != 0;
}
