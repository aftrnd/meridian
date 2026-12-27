/* How much address space a 32-bit program has, and who else is in it.
 *
 * A 32-bit Windows program has 2 GB of addresses unless its header says it can
 * live with 4 (IMAGE_FILE_LARGE_ADDRESS_AWARE). Many old games do not say so,
 * and run out: players patch the file ("4GB patch"). An engine can give such a
 * program the 4 GB without the file being touched, and what the engine itself
 * puts into the program's space (the emulator, the graphics layers) counts
 * against either number.
 *
 * Prints, one name=value a line:
 *   max_address      the highest address the program may use
 *   total_virtual    what Windows says the space is
 * then, at the start and again after each step asked for on the command line
 * ("d3d9": Direct3D 9 is loaded and asked for its adapters), under the step's
 * name:
 *   free, reserved, committed   the three sums, in MB
 *   largest_free                 the largest free piece, in MB
 *   big <base> <MB> <state>      every allocation of 256 MB or more
 * and last
 *   reservable       how much it can still reserve in pieces of 64 MB, in MB
 *
 * Build it twice: as it is, and with -Wl,--large-address-aware.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define MB (1024.0 * 1024.0)

static void map(const char *step, const SYSTEM_INFO *si)
{
    unsigned long long free_sum = 0, reserved = 0, committed = 0, largest = 0;
    unsigned long long alloc_size = 0;
    char *alloc_base = NULL, *at = si->lpMinimumApplicationAddress;
    char *end = si->lpMaximumApplicationAddress;
    DWORD alloc_state = 0;
    MEMORY_BASIC_INFORMATION info;

    printf("[%s]\n", step);
    while (at < end && VirtualQuery(at, &info, sizeof(info)) == sizeof(info))
    {
        if (info.State == MEM_FREE)
        {
            free_sum += info.RegionSize;
            if (info.RegionSize > largest) largest = info.RegionSize;
        }
        else if (info.State == MEM_RESERVE) reserved += info.RegionSize;
        else committed += info.RegionSize;

        /* One line for a whole allocation, however many pieces it is in. */
        if (info.State == MEM_FREE || info.AllocationBase != alloc_base)
        {
            if (alloc_size >= 256 * 1024 * 1024)
                printf("big %p %.0f %s\n", (void *)alloc_base, alloc_size / MB,
                       alloc_state == MEM_RESERVE ? "reserved" : "committed");
            alloc_base = info.State == MEM_FREE ? NULL : info.AllocationBase;
            alloc_size = 0;
            alloc_state = info.State;
        }
        if (info.State != MEM_FREE) alloc_size += info.RegionSize;

        if ((ULONG_PTR)end - (ULONG_PTR)at < info.RegionSize) break;
        at += info.RegionSize;
    }
    if (alloc_size >= 256 * 1024 * 1024)
        printf("big %p %.0f %s\n", (void *)alloc_base, alloc_size / MB,
               alloc_state == MEM_RESERVE ? "reserved" : "committed");
    printf("free=%.0f\nreserved=%.0f\ncommitted=%.0f\nlargest_free=%.0f\n",
           free_sum / MB, reserved / MB, committed / MB, largest / MB);
}

int main(int argc, char **argv)
{
    MEMORYSTATUSEX status = { sizeof(status) };
    SYSTEM_INFO si;
    unsigned long long got = 0;
    int i;

    setvbuf(stdout, NULL, _IONBF, 0);
    GetSystemInfo(&si);
    GlobalMemoryStatusEx(&status);
    printf("max_address=%p\n", si.lpMaximumApplicationAddress);
    printf("total_virtual=%.0f\n", status.ullTotalVirtual / MB);
    map("start", &si);

    for (i = 1; i < argc; i++)
    {
        if (!strcmp(argv[i], "d3d9"))
        {
            /* Direct3DCreate9 is enough to start the layer under it: it
             * opens the graphics driver and lists the adapters. */
            HMODULE d3d9 = LoadLibraryA("d3d9.dll");
            void *(WINAPI *create)(UINT) = d3d9 ? (void *)GetProcAddress(d3d9, "Direct3DCreate9") : NULL;
            void *object = create ? create(32 /* D3D_SDK_VERSION */) : NULL;
            printf("d3d9_object=%s\n", object ? "yes" : "no");
        }
        map(argv[i], &si);
    }

    while (VirtualAlloc(NULL, 64 * 1024 * 1024, MEM_RESERVE, PAGE_NOACCESS)) got += 64;
    printf("reservable=%llu\n", got);
    return 0;
}
