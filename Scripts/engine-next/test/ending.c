/* How a program and its Direct3D 11 devices end. No window.
 *
 *   ending list [devices]   each device is let go of with a command list that was
 *                           executed and never flushed: 50 if not given
 *   ending leave <library>  the program ends while its library (this file with
 *                           LIBRARY defined) still holds a device whose work is
 *                           under way, and lets go of it on the way out
 *   ending abort            a call into macOS calls abort(), as Metal does when a
 *                           program asks for what it must not: the call fails, and
 *                           the program can still stop its threads, and end
 *
 * "list" and "abort" exit with 0 when all of it was right. "leave" exits with 0
 * too: whoever starts it sees whether it ever does. 2 means that a call failed. */
#define COBJMACROS
#include <initguid.h>
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK( call ) do { HRESULT hr_ = (call); if (FAILED(hr_)) { printf( "FAILED: %.120s: %08lx\n", #call, hr_ ); fflush( stdout ); ExitProcess( 2 ); } } while (0)

static ID3D11Device *make_device( ID3D11DeviceContext **context )
{
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    ID3D11Device *device;
    CHECK( D3D11CreateDevice( NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, context ) );
    return device;
}

static ID3D11Texture2D *make_texture( ID3D11Device *device, ID3D11RenderTargetView **view )
{
    D3D11_TEXTURE2D_DESC desc = { 640, 360, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    ID3D11Texture2D *texture;
    CHECK( ID3D11Device_CreateTexture2D( device, &desc, NULL, &texture ) );
    CHECK( ID3D11Device_CreateRenderTargetView( device, (ID3D11Resource *)texture, NULL, view ) );
    return texture;
}

#ifdef LIBRARY

static ID3D11Device *kept;
static ID3D11DeviceContext *kept_context;

/* Some 200 ms of work for the GPU, in many small parts, and back before it is done. */
__declspec(dllexport) void start_work(void)
{
    static const char shader[] =
        "float4 vs( uint id : SV_VertexID ) : SV_Position { return float4( id == 2 ? 3 : -1, id == 1 ? 3 : -1, 0, 1 ); }\n"
        "float4 ps( float4 at : SV_Position ) : SV_Target\n"
        "{ float x = at.x; for (uint i = 0; i < 4096; i++) x = sin( x + at.y + i ); return x; }\n";
    D3D11_VIEWPORT viewport = { 0, 0, 640, 360, 0, 1 };
    ID3D11RenderTargetView *view;
    ID3D11VertexShader *vertex;
    ID3D11PixelShader *pixel;
    ID3DBlob *vs, *ps;
    int i;

    kept = make_device( &kept_context );
    ID3D11Texture2D_Release( make_texture( kept, &view ) );
    CHECK( D3DCompile( shader, sizeof(shader) - 1, NULL, NULL, NULL, "vs", "vs_5_0", 0, 0, &vs, NULL ) );
    CHECK( D3DCompile( shader, sizeof(shader) - 1, NULL, NULL, NULL, "ps", "ps_5_0", 0, 0, &ps, NULL ) );
    CHECK( ID3D11Device_CreateVertexShader( kept, ID3D10Blob_GetBufferPointer( vs ), ID3D10Blob_GetBufferSize( vs ), NULL, &vertex ) );
    CHECK( ID3D11Device_CreatePixelShader( kept, ID3D10Blob_GetBufferPointer( ps ), ID3D10Blob_GetBufferSize( ps ), NULL, &pixel ) );
    ID3D11DeviceContext_IASetPrimitiveTopology( kept_context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
    ID3D11DeviceContext_VSSetShader( kept_context, vertex, NULL, 0 );
    ID3D11DeviceContext_PSSetShader( kept_context, pixel, NULL, 0 );
    ID3D11DeviceContext_RSSetViewports( kept_context, 1, &viewport );
    ID3D11DeviceContext_OMSetRenderTargets( kept_context, 1, &view, NULL );
    for (i = 0; i < 100; i++)
    {
        ID3D11DeviceContext_Draw( kept_context, 3, 0 );
        ID3D11DeviceContext_Flush( kept_context );
    }
    ID3D11DeviceContext_ClearState( kept_context );
    ID3D11RenderTargetView_Release( view );
    ID3D11VertexShader_Release( vertex );
    ID3D11PixelShader_Release( pixel );
}

/* As the destructor of a global object does. Every other thread has ended by now. */
BOOL WINAPI DllMain( HINSTANCE instance, DWORD reason, void *reserved )
{
    if (reason == DLL_PROCESS_DETACH && kept)
    {
        ID3D11DeviceContext_Release( kept_context );
        ID3D11Device_Release( kept );
    }
    return TRUE;
}

#else

static void let_go_of_a_list(void)
{
    static const float colour[4] = { 0, 1, 0, 1 };
    ID3D11DeviceContext *context, *deferred;
    ID3D11RenderTargetView *view;
    ID3D11CommandList *list;
    ID3D11Texture2D *texture;
    ID3D11Device *device = make_device( &context );

    texture = make_texture( device, &view );
    CHECK( ID3D11Device_CreateDeferredContext( device, 0, &deferred ) );
    ID3D11DeviceContext_ClearRenderTargetView( deferred, view, colour );
    CHECK( ID3D11DeviceContext_FinishCommandList( deferred, FALSE, &list ) );
    ID3D11DeviceContext_ExecuteCommandList( context, list, FALSE );
    ID3D11CommandList_Release( list );
    ID3D11DeviceContext_Release( deferred );
    ID3D11RenderTargetView_Release( view );
    ID3D11Texture2D_Release( texture );
    ID3D11DeviceContext_Release( context );
    if (ID3D11Device_Release( device )) printf( "(a device is still held)\n" );
}

static DWORD WINAPI sleeps( void *unused )
{
    for (;;) Sleep( 1 );
}

static DWORD WINAPI stops( void *thread )
{
    CONTEXT context = { .ContextFlags = CONTEXT_CONTROL };
    return SuspendThread( thread ) != ~0u && GetThreadContext( thread, &context ); /* waits until it has stopped */
}

static int outlive_an_abort(void)
{
    typedef unsigned __int64 object;
    HMODULE metal = LoadLibraryA( "winemetal.dll" );
    object (*all_devices)(void) = (void *)GetProcAddress( metal, "WMTCopyAllDevices" );
    object (*at)(object, unsigned __int64) = (void *)GetProcAddress( metal, "NSArray_object" );
    object (*new_queue)(object, unsigned __int64) = (void *)GetProcAddress( metal, "MTLDevice_newCommandQueue" );
    object (*command_buffer)(object) = (void *)GetProcAddress( metal, "MTLCommandQueue_commandBuffer" );
    void (*present)(object, object) = (void *)GetProcAddress( metal, "MTLCommandBuffer_presentDrawable" );
    HANDLE thread, other;

    if (!all_devices || !at || !new_queue || !command_buffer || !present) { printf( "no winemetal.dll to ask\n" ); return 2; }
    other = CreateThread( NULL, 0, sleeps, NULL, 0, NULL );
    present( command_buffer( new_queue( at( all_devices(), 0 ), 1 )), 0 );
    thread = CreateThread( NULL, 0, stops, other, 0, NULL );
    if (WaitForSingleObject( thread, 3000 ))
    {
        printf( "no thread can be stopped after an abort\n" );
        fflush( stdout );
        TerminateProcess( GetCurrentProcess(), 1 );
    }
    printf( "a call that aborted came back, and threads can be stopped\n" );
    return 0;
}

int main( int argc, char **argv )
{
    void (*start_work)(void);
    int i, devices = argc > 2 ? atoi( argv[2] ) : 50;

    if (argc > 1 && !strcmp( argv[1], "leave" ))
    {
        HMODULE library = LoadLibraryA( argv[2] );
        if (!library || !(start_work = (void (*)(void))GetProcAddress( library, "start_work" ))) { printf( "no library\n" ); return 2; }
        start_work();
        return 0;
    }
    if (argc > 1 && !strcmp( argv[1], "abort" )) return outlive_an_abort();
    for (i = 0; i < devices; i++) let_go_of_a_list();
    if (!HeapValidate( GetProcessHeap(), 0, NULL )) { printf( "the heap is damaged\n" ); return 1; }
    printf( "%d devices ended with a list that was never flushed\n", devices );
    return 0;
}

#endif
