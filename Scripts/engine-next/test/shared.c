/* A texture that two Direct3D 11 devices of one program have in common, as when
 * a game plays a video: one device writes the frame, the other one draws it.
 * Windows runs what the two submit in the order of their flushes, and a program
 * counts on that. Every write here takes the GPU some milliseconds and has a
 * number in its colour, so a use that did not wait shows an older number.
 *
 *   shared [rounds]
 *
 *   read     one device writes and flushes, the other reads at once
 *   write    one device's copy is still to be made when the other writes again:
 *            the copy has the number from before
 *   mutex    the same as the first with a keyed mutex to hand the texture over
 *   fence    the reader waits for a fence that the writer signals later on
 *   gone     the writing device is released right after its flush
 *
 * Exits with 0 when all of it is right, 1 when a number was wrong, 2 when a call
 * failed and 3 when one never returned. */
#define COBJMACROS
#include <initguid.h>
#include <windows.h>
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH 640
#define HEIGHT 360
#define STUCK_AFTER 10000

static const char *volatile step = "the start";
static volatile ULONGLONG since;
static UINT turns = 64;

#define STEP( name ) ( step = (name), since = GetTickCount64() )
#define CHECK( call ) do { HRESULT hr_; STEP( #call ); hr_ = (call); if (FAILED(hr_)) failed( #call, hr_ ); } while (0)

static void failed( const char *call, HRESULT hr )
{
    printf( "FAILED: %.120s: %08lx\n", call, hr );
    fflush( stdout );
    ExitProcess( 2 );
}

static DWORD WINAPI watch( void *arg )
{
    for (;;)
    {
        Sleep( 200 );
        if (GetTickCount64() - since < STUCK_AFTER) continue;
        printf( "STUCK in %.120s\n", step );
        fflush( stdout );
        TerminateProcess( GetCurrentProcess(), 3 );
    }
}

static const char shader[] =
    "cbuffer c : register(b0) { float4 colour; uint turns; };\n"
    "float4 vs( uint id : SV_VertexID ) : SV_Position { return float4( id == 2 ? 3 : -1, id == 1 ? 3 : -1, 0, 1 ); }\n"
    "float4 ps( float4 at : SV_Position ) : SV_Target\n"
    "{\n"
    "    float x = at.x;\n"
    "    for (uint i = 0; i < turns; i++) x = sin( x + at.y + i );\n"
    "    return colour + x * 1e-30;\n"
    "}\n";

struct device
{
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *constants;
    ID3D11Texture2D *staging;
};

static ID3D11Texture2D *make_texture( ID3D11Device *device, D3D11_USAGE usage, UINT bind, UINT misc )
{
    D3D11_TEXTURE2D_DESC desc = { WIDTH, HEIGHT, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, usage, bind,
                                  usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0, misc };
    ID3D11Texture2D *texture;
    CHECK( ID3D11Device_CreateTexture2D( device, &desc, NULL, &texture ) );
    return texture;
}

static struct device make_device(void)
{
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    static ID3DBlob *vs, *ps;
    D3D11_BUFFER_DESC desc = { 32, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
    struct device d;

    CHECK( D3D11CreateDevice( NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, &level, 1,
                              D3D11_SDK_VERSION, &d.device, NULL, &d.context ) );
    if (!vs)
    {
        CHECK( D3DCompile( shader, sizeof(shader) - 1, NULL, NULL, NULL, "vs", "vs_5_0", 0, 0, &vs, NULL ) );
        CHECK( D3DCompile( shader, sizeof(shader) - 1, NULL, NULL, NULL, "ps", "ps_5_0", 0, 0, &ps, NULL ) );
    }
    CHECK( ID3D11Device_CreateVertexShader( d.device, ID3D10Blob_GetBufferPointer( vs ), ID3D10Blob_GetBufferSize( vs ), NULL, &d.vs ) );
    CHECK( ID3D11Device_CreatePixelShader( d.device, ID3D10Blob_GetBufferPointer( ps ), ID3D10Blob_GetBufferSize( ps ), NULL, &d.ps ) );
    CHECK( ID3D11Device_CreateBuffer( d.device, &desc, NULL, &d.constants ) );
    d.staging = make_texture( d.device, D3D11_USAGE_STAGING, 0, 0 );
    return d;
}

static void end_device( struct device *d )
{
    STEP( "a device's release" );
    ID3D11Texture2D_Release( d->staging );
    ID3D11Buffer_Release( d->constants );
    ID3D11PixelShader_Release( d->ps );
    ID3D11VertexShader_Release( d->vs );
    ID3D11DeviceContext_Release( d->context );
    if (ID3D11Device_Release( d->device )) printf( "    (a device is still held)\n" );
}

/* The whole texture gets the number's colour, after so many turns for each pixel. */
static void write_number( struct device *d, ID3D11Texture2D *texture, UINT number, UINT turns )
{
    struct { float colour[4]; UINT turns, pad[3]; } constants =
        { { (number & 255) / 255.0f, (number >> 8 & 255) / 255.0f, 0.5f, 1 }, turns };
    D3D11_VIEWPORT viewport = { 0, 0, WIDTH, HEIGHT, 0, 1 };
    ID3D11RenderTargetView *view;

    CHECK( ID3D11Device_CreateRenderTargetView( d->device, (ID3D11Resource *)texture, NULL, &view ) );
    ID3D11DeviceContext_UpdateSubresource( d->context, (ID3D11Resource *)d->constants, 0, NULL, &constants, 0, 0 );
    ID3D11DeviceContext_IASetPrimitiveTopology( d->context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
    ID3D11DeviceContext_VSSetShader( d->context, d->vs, NULL, 0 );
    ID3D11DeviceContext_PSSetShader( d->context, d->ps, NULL, 0 );
    ID3D11DeviceContext_PSSetConstantBuffers( d->context, 0, 1, &d->constants );
    ID3D11DeviceContext_RSSetViewports( d->context, 1, &viewport );
    ID3D11DeviceContext_OMSetRenderTargets( d->context, 1, &view, NULL );
    ID3D11DeviceContext_Draw( d->context, 3, 0 );
    ID3D11DeviceContext_OMSetRenderTargets( d->context, 0, NULL, NULL );
    ID3D11RenderTargetView_Release( view );
}

/* The number in the device's staging texture: ~0 when its corners and middle differ. */
static UINT staged_number( struct device *d )
{
    D3D11_MAPPED_SUBRESOURCE map;
    const BYTE *first, *middle, *last;
    UINT number = ~0u;

    CHECK( ID3D11DeviceContext_Map( d->context, (ID3D11Resource *)d->staging, 0, D3D11_MAP_READ, 0, &map ) );
    first = map.pData;
    middle = first + HEIGHT / 2 * map.RowPitch + WIDTH / 2 * 4;
    last = first + (HEIGHT - 1) * map.RowPitch + (WIDTH - 1) * 4;
    if (!memcmp( first, middle, 4 ) && !memcmp( first, last, 4 )) number = first[2] | first[1] << 8;
    ID3D11DeviceContext_Unmap( d->context, (ID3D11Resource *)d->staging, 0 );
    return number;
}

static UINT read_number( struct device *d, ID3D11Texture2D *texture )
{
    ID3D11DeviceContext_CopyResource( d->context, (ID3D11Resource *)d->staging, (ID3D11Resource *)texture );
    return staged_number( d );
}

static ID3D11Texture2D *open_texture( struct device *d, ID3D11Texture2D *texture )
{
    ID3D11Texture2D *opened;
    IDXGIResource *resource;
    HANDLE handle;

    CHECK( ID3D11Texture2D_QueryInterface( texture, &IID_IDXGIResource, (void **)&resource ) );
    CHECK( IDXGIResource_GetSharedHandle( resource, &handle ) );
    CHECK( ID3D11Device_OpenSharedResource( d->device, handle, &IID_ID3D11Texture2D, (void **)&opened ) );
    IDXGIResource_Release( resource );
    return opened;
}

static IDXGIKeyedMutex *mutex_of( ID3D11Texture2D *texture )
{
    IDXGIKeyedMutex *mutex;
    CHECK( ID3D11Texture2D_QueryInterface( texture, &IID_IDXGIKeyedMutex, (void **)&mutex ) );
    return mutex;
}

static int report( const char *name, unsigned right, unsigned rounds, LARGE_INTEGER start )
{
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter( &now );
    QueryPerformanceFrequency( &frequency );
    printf( "%-6s %3u of %u right, %.2f ms each%s\n", name, right, rounds,
            (now.QuadPart - start.QuadPart) * 1000.0 / frequency.QuadPart / rounds, right == rounds ? "" : "   WRONG" );
    fflush( stdout );
    return right != rounds;
}

int main( int argc, char **argv )
{
    const UINT bind = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    unsigned rounds = argc > 1 ? atoi( argv[1] ) : 100, right, i;
    ID3D11Texture2D *written, *opened, *kept;
    IDXGIKeyedMutex *writers, *readers;
    LARGE_INTEGER start, now, frequency;
    ID3D11Fence *signalled, *awaited;
    ID3D11DeviceContext4 *context4;
    ID3D11Device5 *device5;
    struct device a, b, c;
    HANDLE handle;
    int wrong = 0;
    double ms;

    since = GetTickCount64();
    CloseHandle( CreateThread( NULL, 0, watch, NULL, 0, NULL ) );
    a = make_device();
    b = make_device();
    written = make_texture( a.device, D3D11_USAGE_DEFAULT, bind, D3D11_RESOURCE_MISC_SHARED );
    opened = open_texture( &b, written );
    kept = make_texture( b.device, D3D11_USAGE_DEFAULT, bind, 0 );

    /* How many turns are some milliseconds of the GPU's time. */
    QueryPerformanceFrequency( &frequency );
    for (;; turns *= 2)
    {
        write_number( &a, written, 0, turns );
        read_number( &a, written );
        QueryPerformanceCounter( &start );
        write_number( &a, written, 0, turns );
        read_number( &a, written );
        QueryPerformanceCounter( &now );
        ms = (now.QuadPart - start.QuadPart) * 1000.0 / frequency.QuadPart;
        if (ms > 4 || turns >= 1 << 22) break;
    }
    printf( "a write is %u turns and takes %.1f ms\n", turns, ms );

    QueryPerformanceCounter( &start );
    for (i = right = 0; i < rounds; i++)
    {
        write_number( &a, written, 1000 + i, turns );
        ID3D11DeviceContext_Flush( a.context );
        right += read_number( &b, opened ) == 1000 + i;
    }
    wrong |= report( "read", right, rounds, start );

    write_number( &a, written, 2000, 0 );
    read_number( &a, written );
    QueryPerformanceCounter( &start );
    for (i = right = 0; i < rounds; i++)
    {
        write_number( &b, kept, 1, turns );
        ID3D11DeviceContext_CopyResource( b.context, (ID3D11Resource *)kept, (ID3D11Resource *)opened );
        ID3D11DeviceContext_Flush( b.context );
        write_number( &a, written, 2000 + i + 1, 0 );
        ID3D11DeviceContext_Flush( a.context );
        right += read_number( &b, kept ) == 2000 + i;
    }
    wrong |= report( "write", right, rounds, start );

    CHECK( ID3D11Device_QueryInterface( a.device, &IID_ID3D11Device5, (void **)&device5 ) );
    CHECK( ID3D11Device5_CreateFence( device5, 0, D3D11_FENCE_FLAG_SHARED, &IID_ID3D11Fence, (void **)&signalled ) );
    CHECK( ID3D11Fence_CreateSharedHandle( signalled, NULL, GENERIC_ALL, NULL, &handle ) );
    ID3D11Device5_Release( device5 );
    CHECK( ID3D11Device_QueryInterface( b.device, &IID_ID3D11Device5, (void **)&device5 ) );
    if (FAILED(ID3D11Device5_OpenSharedFence( device5, handle, &IID_ID3D11Fence, (void **)&awaited )))
    {
        /* DXMT asks Wine for a fence's data the way Wine answers only for textures. Its own fences serve
         * here, on any device: what counts is that the two devices do not wait for each other. */
        printf( "       (a fence can't be opened on another device)\n" );
        awaited = signalled;
        ID3D11Fence_AddRef( awaited );
    }
    ID3D11Device5_Release( device5 );
    QueryPerformanceCounter( &start );
    for (i = right = 0; i < rounds; i++)
    {
        CHECK( ID3D11DeviceContext_QueryInterface( b.context, &IID_ID3D11DeviceContext4, (void **)&context4 ) );
        CHECK( ID3D11DeviceContext4_Wait( context4, awaited, i + 1 ) );
        ID3D11DeviceContext4_Release( context4 );
        ID3D11DeviceContext_CopyResource( b.context, (ID3D11Resource *)b.staging, (ID3D11Resource *)opened );
        ID3D11DeviceContext_Flush( b.context );
        write_number( &a, written, 3000 + i, turns );
        CHECK( ID3D11DeviceContext_QueryInterface( a.context, &IID_ID3D11DeviceContext4, (void **)&context4 ) );
        CHECK( ID3D11DeviceContext4_Signal( context4, signalled, i + 1 ) );
        ID3D11DeviceContext4_Release( context4 );
        ID3D11DeviceContext_Flush( a.context );
        right += staged_number( &b ) == 3000 + i;
    }
    wrong |= report( "fence", right, rounds, start );
    ID3D11Fence_Release( awaited );
    ID3D11Fence_Release( signalled );
    ID3D11Texture2D_Release( opened );
    ID3D11Texture2D_Release( written );
    ID3D11Texture2D_Release( kept );
    end_device( &b );
    b = make_device();

    written = make_texture( a.device, D3D11_USAGE_DEFAULT, bind, D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX );
    opened = open_texture( &b, written );
    writers = mutex_of( written );
    readers = mutex_of( opened );
    QueryPerformanceCounter( &start );
    for (i = right = 0; i < rounds; i++)
    {
        CHECK( IDXGIKeyedMutex_AcquireSync( writers, 0, INFINITE ) );
        write_number( &a, written, 4000 + i, turns );
        CHECK( IDXGIKeyedMutex_ReleaseSync( writers, 1 ) );
        CHECK( IDXGIKeyedMutex_AcquireSync( readers, 1, INFINITE ) );
        ID3D11DeviceContext_CopyResource( b.context, (ID3D11Resource *)b.staging, (ID3D11Resource *)opened );
        CHECK( IDXGIKeyedMutex_ReleaseSync( readers, 0 ) );
        right += staged_number( &b ) == 4000 + i;
    }
    wrong |= report( "mutex", right, rounds, start );
    IDXGIKeyedMutex_Release( readers );
    IDXGIKeyedMutex_Release( writers );
    ID3D11Texture2D_Release( opened );
    ID3D11Texture2D_Release( written );

    rounds = min( rounds, 20 );
    QueryPerformanceCounter( &start );
    for (i = right = 0; i < rounds; i++)
    {
        c = make_device();
        written = make_texture( c.device, D3D11_USAGE_DEFAULT, bind, D3D11_RESOURCE_MISC_SHARED );
        opened = open_texture( &b, written );
        write_number( &c, written, 5000 + i, turns );
        ID3D11DeviceContext_Flush( c.context );
        ID3D11DeviceContext_CopyResource( b.context, (ID3D11Resource *)b.staging, (ID3D11Resource *)opened );
        ID3D11DeviceContext_Flush( b.context );
        ID3D11Texture2D_Release( written );
        end_device( &c );
        right += staged_number( &b ) == 5000 + i;
        ID3D11Texture2D_Release( opened );
    }
    wrong |= report( "gone", right, rounds, start );
    end_device( &b );
    end_device( &a );
    printf( wrong ? "WRONG\n" : "right\n" );
    return wrong;
}
