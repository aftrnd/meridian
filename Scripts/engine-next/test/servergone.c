/*
 * Programs that spend their time in different ways, for run-servergone.sh:
 *
 *   wait      waits for an event nobody sets
 *   sleep     sleeps for a day
 *   busy      computes, and asks Windows for nothing
 *   window    a hidden window and its message loop
 *   parent    starts another one that waits, and ends
 */
#include <stdio.h>
#include <string.h>
#include <windows.h>

int main( int argc, char **argv )
{
    const char *how = argc > 1 ? argv[1] : "wait";

    if (!strcmp( how, "busy" ))
    {
        volatile unsigned int n = 0;
        for (;;) n++;
    }
    if (!strcmp( how, "sleep" )) Sleep( 24 * 60 * 60 * 1000 );
    if (!strcmp( how, "window" ))
    {
        MSG msg;
        CreateWindowA( "static", "servergone", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, 0, 0, 0, 0 );
        while (GetMessageA( &msg, 0, 0, 0 ) > 0) DispatchMessageA( &msg );
    }
    if (!strcmp( how, "parent" ))
    {
        STARTUPINFOA startup = { sizeof(startup) };
        PROCESS_INFORMATION info;
        char self[MAX_PATH], command[MAX_PATH + 16];

        GetModuleFileNameA( NULL, self, sizeof(self) );
        snprintf( command, sizeof(command), "\"%s\" wait", self );
        return !CreateProcessA( self, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &info );
    }
    WaitForSingleObject( CreateEventA( NULL, TRUE, FALSE, NULL ), INFINITE );
    return 0;
}
