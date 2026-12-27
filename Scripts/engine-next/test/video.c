/* The videos and the music inside games, without a window and without a sound.
 * The files are makemedia.swift's, in which every frame and every tone is known.
 *
 *   video <way> <file> [songs]
 *
 *   mp3      DirectShow decodes an MP3 file: every sample arrives, with its tone
 *   music    DirectShow plays it on the sound device at no volume, the way
 *            Fallout New Vegas does: the position asked for and the volume set
 *            all the time, with seeks, pauses and stops. Nothing may get stuck,
 *            and no song may leave handles behind. 24 songs, or as many as asked.
 *   reader   Media Foundation's source reader: every frame and every sample
 *   texture  the same frames as Direct3D 11 textures, made on one device and
 *            read on another, the way Unity plays a video: the reader's converter
 *            is told to make them shared
 *   shared   the same, with the reader told
 *   session  Media Foundation's session plays the file by its own clock, the
 *            way Unreal does
 *   repack   Media Foundation's two converters lay HD video out in another way,
 *            for a program that names its colours only at the start: every value
 *            stays what it was. Reads no file.
 *
 * Exits with 0 when all of it is right, 1 when something came out wrong, 2 when
 * a call failed and 3 when one never returned. */
#define COBJMACROS
#include <initguid.h>
#include <windows.h>
#include <winternl.h>
#include <d3d11.h>
#include <dshow.h>
#include <qedit.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <math.h>
#include <stdio.h>

/* From qedit.dll; mingw's header has only its neighbour. */
DEFINE_GUID( CLSID_NullRenderer, 0xc1f400a4, 0x3f08, 0x11d3, 0x9f, 0x0b, 0x00, 0x60, 0x08, 0x03, 0x9e, 0x37 );
static const GUID no_guid;
/* Media Foundation's converters: CLSID_VideoProcessorMFT and CLSID_CColorConvertDMO. */
static const GUID video_processor = { 0x88753b26, 0x5b24, 0x49bd, { 0xb2, 0xe7, 0x0c, 0x44, 0x5c, 0x78, 0xc9, 0x82 } };
static const GUID colour_converter = { 0x98230571, 0x0087, 0x4204, { 0xb0, 0x20, 0x32, 0x82, 0x53, 0x8e, 0x57, 0xd3 } };

#define STUCK_AFTER 15000

static const char *volatile step = "the start";
static volatile ULONGLONG since;
static int wrong;

/* The step that runs now, for the thread that watches over it. */
#define STEP( name ) ( step = (name), since = GetTickCount64() )
#define CHECK( call ) do { HRESULT hr_; STEP( #call ); hr_ = (call); if (FAILED(hr_)) failed( #call, hr_ ); } while (0)
#define WRONG( ... ) do { printf( "WRONG: " __VA_ARGS__ ); putchar( '\n' ); wrong++; } while (0)

static void failed( const char *call, HRESULT hr )
{
    printf( "FAILED: %.120s: %08lx\n", call, hr );
    fflush( stdout );
    ExitProcess( 2 );
}

static DWORD CALLBACK watch( void *arg )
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

/* ---- what comes out ---- */

static struct { short *data; size_t size, room; unsigned rate, channels; } heard;
static CRITICAL_SECTION heard_cs;

static void hear( const void *data, size_t size )
{
    EnterCriticalSection( &heard_cs );
    if (heard.size + size > heard.room)
    {
        heard.room = 2 * (heard.size + size);
        heard.data = realloc( heard.data, heard.room );
    }
    memcpy( (char *)heard.data + heard.size, data, size );
    heard.size += size;
    LeaveCriticalSection( &heard_cs );
}

/* How much of one channel is a tone of this frequency, from 0 to 1. */
static double share( unsigned channel, double frequency, size_t from, size_t count )
{
    double w = 2 * 3.14159265358979 * frequency / heard.rate, sine = 0, cosine = 0, all = 0;
    size_t i;
    for (i = 0; i < count; i++)
    {
        double value = heard.data[(from + i) * heard.channels + channel];
        sine += value * sin( w * i );
        cosine += value * cos( w * i );
        all += value * value;
    }
    return all ? 2 * (sine * sine + cosine * cosine) / count / all : 0;
}

static void check_heard( double seconds, double left, double right, double clean )
{
    size_t frames = heard.channels ? heard.size / 2 / heard.channels : 0, half = heard.rate / 2;
    double length = heard.rate ? (double)frames / heard.rate : 0, a = 0, b = 0;

    if (heard.channels == 2 && frames > 2 * heard.rate - half)
    {
        a = share( 0, left, half, heard.rate );
        b = share( 1, right, half, heard.rate );
    }
    printf( "sound: %.3f s at %u Hz in %u channels, %.0f%% of the left is %.0f Hz, %.0f%% of the right %.0f Hz\n",
            length, heard.rate, heard.channels, 100 * a, left, 100 * b, right );
    if (fabs( length - seconds ) > 0.1) WRONG( "%.3f s of sound, not %.3f", length, seconds );
    if (a < clean || b < clean) WRONG( "the tones" );
}

static unsigned frames, off, late, black, upside_down;
static LONGLONG first_time = -1, last_time = -1;

static int distance( const BYTE *bgr, int red, int green, int blue )
{
    return abs( bgr[2] - red ) + abs( bgr[1] - green ) + abs( bgr[0] - blue );
}

/* One frame of clip.mp4 as 32-bit pixels, top row first. */
static void see( const BYTE *top, int pitch, unsigned width, unsigned height, LONGLONG time )
{
    const BYTE *mark = top + 32 * pitch + 32 * 4, *middle = top + height / 2 * pitch + width / 2 * 4;
    const BYTE *foot = top + (height - 32) * pitch + 32 * 4, *corner = top + (height - 1) * pitch + (width - 1) * 4;
    int n, i, shown = 0;

    if (first_time < 0) first_time = time;
    n = (int)(((time - first_time) * 30 + 5000000) / 10000000);
    for (i = 1; i < 60; i++)
        if (distance( middle, 4 * i, 255 - 4 * i, 128 ) < distance( middle, 4 * shown, 255 - 4 * shown, 128 )) shown = i;
    if (!distance( middle, 0, 0, 0 )) black++;
    else if (shown != n) late++;
    if (distance( mark, 255, 255, 255 ) > 12 && distance( foot, 255, 255, 255 ) <= 12) upside_down++;
    if (width != 640 || height != 360 || time <= last_time || distance( middle, 4 * n, 255 - 4 * n, 128 ) > 12 ||
        distance( corner, 4 * n, 255 - 4 * n, 128 ) > 12 || distance( mark, 255, 255, 255 ) > 12)
        if (off++ < 3)
            printf( "    frame %u at %.3f s, %u x %u: middle %u %u %u, corner %u %u %u, mark %u %u %u; wanted %d %d 128\n", frames,
                    time / 1e7, width, height, middle[2], middle[1], middle[0], corner[2], corner[1], corner[0], mark[2], mark[1],
                    mark[0], 4 * n, 255 - 4 * n );
    last_time = time;
    frames++;
}

static void check_seen(void)
{
    printf( "picture: %u frames from %.3f to %.3f s, %u right, %u black, %u show another frame\n", frames, first_time / 1e7,
            last_time / 1e7, frames - off, black, late );
    if (upside_down) WRONG( "%u frames upside down", upside_down );
    if (frames != 60 || off) WRONG( "the picture" );
}

/* ---- DirectShow ---- */

static IPin *pin_of( IBaseFilter *filter, PIN_DIRECTION wanted )
{
    PIN_DIRECTION direction;
    IEnumPins *pins;
    IPin *pin;

    CHECK( IBaseFilter_EnumPins( filter, &pins ) );
    while (IEnumPins_Next( pins, 1, &pin, NULL ) == S_OK)
    {
        IPin_QueryDirection( pin, &direction );
        if (direction == wanted) break;
        IPin_Release( pin );
        pin = NULL;
    }
    IEnumPins_Release( pins );
    if (!pin) failed( "a filter's pin", E_FAIL );
    return pin;
}

static void print_filters( IGraphBuilder *graph )
{
    IEnumFilters *filters;
    IBaseFilter *filter;
    FILTER_INFO info;

    CHECK( IGraphBuilder_EnumFilters( graph, &filters ) );
    printf( "filters:" );
    while (IEnumFilters_Next( filters, 1, &filter, NULL ) == S_OK)
    {
        IBaseFilter_QueryFilterInfo( filter, &info );
        printf( " [%ls]", info.achName );
        if (info.pGraph) IFilterGraph_Release( info.pGraph );
        IBaseFilter_Release( filter );
    }
    printf( "\n" );
    IEnumFilters_Release( filters );
}

static HRESULT WINAPI grabber_QueryInterface( ISampleGrabberCB *iface, REFIID iid, void **out ) { *out = iface; return S_OK; }
static ULONG WINAPI grabber_AddRef( ISampleGrabberCB *iface ) { return 2; }
static ULONG WINAPI grabber_Release( ISampleGrabberCB *iface ) { return 1; }
static HRESULT WINAPI grabber_SampleCB( ISampleGrabberCB *iface, double time, IMediaSample *sample ) { return S_OK; }
static HRESULT WINAPI grabber_BufferCB( ISampleGrabberCB *iface, double time, BYTE *data, LONG size ) { hear( data, size ); return S_OK; }
static ISampleGrabberCBVtbl grabber_vtbl = { grabber_QueryInterface, grabber_AddRef, grabber_Release, grabber_SampleCB, grabber_BufferCB };
static ISampleGrabberCB grabber_callback = { &grabber_vtbl };

static void run_mp3( const WCHAR *file )
{
    AM_MEDIA_TYPE type = { .majortype = MEDIATYPE_Audio, .subtype = MEDIASUBTYPE_PCM }, got;
    IBaseFilter *source, *grabber, *null;
    ISampleGrabber *samples;
    IMediaControl *control;
    IGraphBuilder *graph;
    IMediaFilter *clock;
    IMediaEvent *event;
    LONG code = 0;

    CHECK( CoCreateInstance( &CLSID_FilterGraph, NULL, CLSCTX_INPROC_SERVER, &IID_IGraphBuilder, (void **)&graph ) );
    CHECK( CoCreateInstance( &CLSID_SampleGrabber, NULL, CLSCTX_INPROC_SERVER, &IID_IBaseFilter, (void **)&grabber ) );
    CHECK( CoCreateInstance( &CLSID_NullRenderer, NULL, CLSCTX_INPROC_SERVER, &IID_IBaseFilter, (void **)&null ) );
    CHECK( IBaseFilter_QueryInterface( grabber, &IID_ISampleGrabber, (void **)&samples ) );
    CHECK( ISampleGrabber_SetMediaType( samples, &type ) );
    CHECK( ISampleGrabber_SetCallback( samples, &grabber_callback, 1 ) );
    CHECK( IGraphBuilder_AddFilter( graph, grabber, L"Sample Grabber" ) );
    CHECK( IGraphBuilder_AddFilter( graph, null, L"Null Renderer" ) );
    CHECK( IGraphBuilder_AddSourceFilter( graph, file, L"File", &source ) );
    CHECK( IGraphBuilder_Connect( graph, pin_of( source, PINDIR_OUTPUT ), pin_of( grabber, PINDIR_INPUT ) ) );
    CHECK( IGraphBuilder_Connect( graph, pin_of( grabber, PINDIR_OUTPUT ), pin_of( null, PINDIR_INPUT ) ) );
    CHECK( ISampleGrabber_GetConnectedMediaType( samples, &got ) );
    heard.rate = ((WAVEFORMATEX *)got.pbFormat)->nSamplesPerSec;
    heard.channels = ((WAVEFORMATEX *)got.pbFormat)->nChannels;
    print_filters( graph );

    CHECK( IGraphBuilder_QueryInterface( graph, &IID_IMediaFilter, (void **)&clock ) );
    CHECK( IMediaFilter_SetSyncSource( clock, NULL ) );
    CHECK( IGraphBuilder_QueryInterface( graph, &IID_IMediaControl, (void **)&control ) );
    CHECK( IGraphBuilder_QueryInterface( graph, &IID_IMediaEvent, (void **)&event ) );
    CHECK( IMediaControl_Run( control ) );
    CHECK( IMediaEvent_WaitForCompletion( event, 10000, &code ) );
    if (code != EC_COMPLETE) WRONG( "it ended with event %ld", code );
    CHECK( IMediaControl_Stop( control ) );
    /* The tones of the MP3 file are made by hand, and four fifths clean. */
    check_heard( 153 * 1152 / 44100.0, 440.2, 210.5, 0.75 );
}

/* GetProcessHandleCount always says 0 in Wine. */
static unsigned my_handles(void)
{
    struct { ULONG owner; BYTE type, flags; USHORT value; void *object; ULONG access; } *entry;
    ULONG size = 1 << 20, *all = NULL, i;
    unsigned mine = 0;

    do all = realloc( all, size *= 2 );
    while (NtQuerySystemInformation( 16 /* SystemHandleInformation */, all, size, NULL ) == (NTSTATUS)0xc0000004 && size < 1 << 28);
    entry = (void *)((void **)all + 1);
    for (i = 0; i < *all; i++) if (entry[i].owner == GetCurrentProcessId()) mine++;
    free( all );
    return mine;
}

static void run_music( const WCHAR *file, int songs )
{
    REFERENCE_TIME length = 0, at;
    IMediaPosition *position;
    IMediaSeeking *seeking;
    IMediaControl *control;
    IGraphBuilder *graph;
    IBasicAudio *volume;
    unsigned handles = 0, held;
    double now = 0;
    int round, i;

    srand( 1 );
    for (round = 0; round < songs; round++)
    {
        if (round == 4) handles = my_handles();
        CHECK( CoCreateInstance( &CLSID_FilterGraph, NULL, CLSCTX_INPROC_SERVER, &IID_IGraphBuilder, (void **)&graph ) );
        CHECK( IGraphBuilder_RenderFile( graph, file, NULL ) );
        CHECK( IGraphBuilder_QueryInterface( graph, &IID_IBasicAudio, (void **)&volume ) );
        CHECK( IBasicAudio_put_Volume( volume, -10000 ) );
        CHECK( IGraphBuilder_QueryInterface( graph, &IID_IMediaControl, (void **)&control ) );
        CHECK( IGraphBuilder_QueryInterface( graph, &IID_IMediaPosition, (void **)&position ) );
        CHECK( IGraphBuilder_QueryInterface( graph, &IID_IMediaSeeking, (void **)&seeking ) );
        CHECK( IMediaSeeking_GetDuration( seeking, &length ) );
        if (!round)
        {
            ULONGLONG started;
            double first = 0;

            print_filters( graph );
            CHECK( IMediaControl_Run( control ) );
            for (started = GetTickCount64(); !first && GetTickCount64() - started < 3000; Sleep( 5 ))
                CHECK( IMediaPosition_get_CurrentPosition( position, &first ) );
            started = GetTickCount64();
            Sleep( 1000 );
            CHECK( IMediaPosition_get_CurrentPosition( position, &now ) );
            now = (now - first) * 1000 / (GetTickCount64() - started);
            printf( "music: %.2f s long, plays at %.2f times its speed\n", length / 1e7, now );
            if (fabs( now - 1 ) > 0.1) WRONG( "the speed" );
            if (fabs( length / 1e7 - 4 ) > 0.1) WRONG( "the length" );
        }
        for (i = 0; i < 12; i++)
        {
            CHECK( IMediaControl_Run( control ) );
            CHECK( IBasicAudio_put_Volume( volume, -10000 + rand() % 2 ) );
            CHECK( IMediaPosition_get_CurrentPosition( position, &now ) );
            Sleep( rand() % 20 );
            at = (REFERENCE_TIME)(rand() % 39) * 1000000;
            switch (rand() % 4)
            {
            case 0: CHECK( IMediaSeeking_SetPositions( seeking, &at, AM_SEEKING_AbsolutePositioning, NULL, AM_SEEKING_NoPositioning ) ); break;
            case 1: CHECK( IMediaControl_Pause( control ) ); break;
            case 2: CHECK( IMediaControl_Stop( control ) ); break;
            }
        }
        if (round % 2) CHECK( IMediaControl_Stop( control ) );
        STEP( "the graph's release" );
        IMediaSeeking_Release( seeking );
        IMediaPosition_Release( position );
        IMediaControl_Release( control );
        IBasicAudio_Release( volume );
        if ((i = IGraphBuilder_Release( graph ))) WRONG( "the graph is still held %d times", i );
    }
    held = my_handles();
    printf( "music: %d songs with seeks, pauses and stops, none got stuck; %u handles after the fourth, %u after the last\n",
            round, handles, held );
    if (!handles || held > handles + songs / 4) WRONG( "songs leave handles behind" );
}

/* ---- Media Foundation ---- */

static const char *name_of( const GUID *subtype )
{
    static char name[40];
    DWORD code = subtype->Data1;
    if (code == 22) return "RGB32";
    if (code == 21) return "ARGB32";
    if (code == WAVE_FORMAT_PCM) return "PCM";
    if (code == 0x1610) return "AAC";
    if (code == 0xff) return "raw AAC";
    sprintf( name, "%.4s", (const char *)&code );
    return name;
}

enum picture { IN_MEMORY, IN_TEXTURES, IN_SHARED_TEXTURES };

static IMFSourceReader *open_reader( const WCHAR *file, enum picture kind, IMFDXGIDeviceManager *manager )
{
    IMFAttributes *attributes;
    IMFSourceReader *reader;
    IMFMediaType *type;
    GUID subtype;
    int i;

    CHECK( MFCreateAttributes( &attributes, 6 ) );
    if (manager)
    {
        CHECK( IMFAttributes_SetUnknown( attributes, &MF_SOURCE_READER_D3D_MANAGER, (IUnknown *)manager ) );
        CHECK( IMFAttributes_SetUINT32( attributes, &MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE ) );
        CHECK( IMFAttributes_SetUINT32( attributes, &MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE ) );
        CHECK( IMFAttributes_SetUINT32( attributes, &MF_SOURCE_READER_D3D11_BIND_FLAGS, D3D11_BIND_SHADER_RESOURCE ) );
        if (kind == IN_SHARED_TEXTURES) CHECK( IMFAttributes_SetUINT32( attributes, &MF_SA_D3D11_SHARED_WITHOUT_MUTEX, TRUE ) );
    }
    else CHECK( IMFAttributes_SetUINT32( attributes, &MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE ) );
    CHECK( MFCreateSourceReaderFromURL( file, attributes, &reader ) );

    for (i = 0; SUCCEEDED( IMFSourceReader_GetNativeMediaType( reader, i, 0, &type ) ); i++)
    {
        CHECK( IMFMediaType_GetGUID( type, &MF_MT_SUBTYPE, &subtype ) );
        printf( "%s%s", i ? " and " : "in the file: ", name_of( &subtype ) );
        IMFMediaType_Release( type );
    }
    printf( "\n" );

    CHECK( MFCreateMediaType( &type ) );
    CHECK( IMFMediaType_SetGUID( type, &MF_MT_MAJOR_TYPE, &MFMediaType_Video ) );
    CHECK( IMFMediaType_SetGUID( type, &MF_MT_SUBTYPE, kind ? &MFVideoFormat_ARGB32 : &MFVideoFormat_RGB32 ) );
    CHECK( IMFSourceReader_SetCurrentMediaType( reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, type ) );
    IMFMediaType_Release( type );
    if (kind == IN_TEXTURES)
    {
        IMFTransform *converter;
        IMFAttributes *output;
        CHECK( IMFSourceReader_GetServiceForStream( reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &no_guid, &IID_IMFTransform, (void **)&converter ) );
        CHECK( IMFTransform_GetOutputStreamAttributes( converter, 0, &output ) );
        CHECK( IMFAttributes_SetUINT32( output, &MF_SA_D3D11_USAGE, D3D11_USAGE_DEFAULT ) );
        CHECK( IMFAttributes_SetUINT32( output, &MF_SA_D3D11_BINDFLAGS, D3D11_BIND_DECODER | D3D11_BIND_SHADER_RESOURCE ) );
        CHECK( IMFAttributes_SetUINT32( output, &MF_SA_D3D11_SHARED_WITHOUT_MUTEX, TRUE ) );
        IMFAttributes_Release( output );
        IMFTransform_Release( converter );
    }
    CHECK( MFCreateMediaType( &type ) );
    CHECK( IMFMediaType_SetGUID( type, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio ) );
    CHECK( IMFMediaType_SetGUID( type, &MF_MT_SUBTYPE, &MFAudioFormat_PCM ) );
    CHECK( IMFSourceReader_SetCurrentMediaType( reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, NULL, type ) );
    IMFMediaType_Release( type );
    CHECK( IMFSourceReader_GetCurrentMediaType( reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, &type ) );
    CHECK( IMFMediaType_GetUINT32( type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &heard.rate ) );
    CHECK( IMFMediaType_GetUINT32( type, &MF_MT_AUDIO_NUM_CHANNELS, &heard.channels ) );
    IMFMediaType_Release( type );
    return reader;
}

/* The pitch of a frame that is one block of memory, and its first pixel. */
static const BYTE *top_of( IMFMediaType *type, const BYTE *data, int *pitch, unsigned *width, unsigned *height )
{
    UINT64 size = 0;
    UINT32 stride = 0;

    IMFMediaType_GetUINT64( type, &MF_MT_FRAME_SIZE, &size );
    *width = size >> 32;
    *height = (UINT32)size;
    *pitch = SUCCEEDED( IMFMediaType_GetUINT32( type, &MF_MT_DEFAULT_STRIDE, &stride ) ) ? (int)stride : -4 * (int)*width;
    return *pitch < 0 ? data - *pitch * (int)(*height - 1) : data;
}

static void see_memory( IMFSourceReader *reader, IMFMediaBuffer *buffer, LONGLONG time )
{
    unsigned width, height;
    IMFMediaType *type;
    const BYTE *top;
    BYTE *data;
    int pitch;

    CHECK( IMFSourceReader_GetCurrentMediaType( reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &type ) );
    CHECK( IMFMediaBuffer_Lock( buffer, &data, NULL, NULL ) );
    top = top_of( type, data, &pitch, &width, &height );
    see( top, pitch, width, height, time );
    IMFMediaBuffer_Unlock( buffer );
    IMFMediaType_Release( type );
}

static ID3D11Device *make_device( ID3D11DeviceContext **context )
{
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    ID3D10Multithread *multithread;
    ID3D11Device *device;

    CHECK( D3D11CreateDevice( NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                              &level, 1, D3D11_SDK_VERSION, &device, NULL, context ) );
    CHECK( ID3D11Device_QueryInterface( device, &IID_ID3D10Multithread, (void **)&multithread ) );
    ID3D10Multithread_SetMultithreadProtected( multithread, TRUE );
    ID3D10Multithread_Release( multithread );
    return device;
}

static ID3D11Device *render;
static ID3D11DeviceContext *render_context;

/* The frame is a texture of the video's device: open it on the other one, and
 * read it there right away. */
static void see_texture( IMFMediaBuffer *buffer, LONGLONG time )
{
    static struct { HANDLE shared; ID3D11Texture2D *texture; } opened[32];
    static ID3D11Texture2D *copy;
    static unsigned count;
    D3D11_MAPPED_SUBRESOURCE map;
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D *texture;
    IDXGIResource *resource;
    IMFDXGIBuffer *dxgi;
    HANDLE shared;
    unsigned i;
    UINT index;

    CHECK( IMFMediaBuffer_QueryInterface( buffer, &IID_IMFDXGIBuffer, (void **)&dxgi ) );
    CHECK( IMFDXGIBuffer_GetResource( dxgi, &IID_ID3D11Texture2D, (void **)&texture ) );
    CHECK( IMFDXGIBuffer_GetSubresourceIndex( dxgi, &index ) );
    CHECK( ID3D11Texture2D_QueryInterface( texture, &IID_IDXGIResource, (void **)&resource ) );
    CHECK( IDXGIResource_GetSharedHandle( resource, &shared ) );
    if (!shared) failed( "a texture that was to be shared has no handle", E_FAIL );
    ID3D11Texture2D_GetDesc( texture, &desc );
    for (i = 0; i < count && opened[i].shared != shared; i++) ;
    if (i == count)
    {
        if (count++ == ARRAYSIZE(opened)) failed( "more than 32 textures", E_FAIL );
        opened[i].shared = shared;
        CHECK( ID3D11Device_OpenSharedResource( render, shared, &IID_ID3D11Texture2D, (void **)&opened[i].texture ) );
    }
    if (!copy)
    {
        printf( "textures: %u x %u, format %u, bind %x, misc %x\n", desc.Width, desc.Height, desc.Format, desc.BindFlags, desc.MiscFlags );
        desc.ArraySize = desc.MipLevels = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = desc.MiscFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        CHECK( ID3D11Device_CreateTexture2D( render, &desc, NULL, &copy ) );
    }
    ID3D11DeviceContext_CopySubresourceRegion( render_context, (ID3D11Resource *)copy, 0, 0, 0, 0,
                                               (ID3D11Resource *)opened[i].texture, index, NULL );
    CHECK( ID3D11DeviceContext_Map( render_context, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map ) );
    see( map.pData, map.RowPitch, desc.Width, desc.Height, time );
    ID3D11DeviceContext_Unmap( render_context, (ID3D11Resource *)copy, 0 );
    IDXGIResource_Release( resource );
    ID3D11Texture2D_Release( texture );
    IMFDXGIBuffer_Release( dxgi );
}

static void run_reader( const WCHAR *file, enum picture kind )
{
    IMFDXGIDeviceManager *manager = NULL;
    ID3D11DeviceContext *context;
    IMFSourceReader *reader;
    ID3D11Device *device;
    int ended = 0;
    UINT token;

    if (kind)
    {
        device = make_device( &context );
        render = make_device( &render_context );
        CHECK( MFCreateDXGIDeviceManager( &token, &manager ) );
        CHECK( IMFDXGIDeviceManager_ResetDevice( manager, (IUnknown *)device, token ) );
    }
    reader = open_reader( file, kind, manager );
    while (ended < 2)
    {
        IMFSample *sample = NULL;
        IMFMediaBuffer *buffer;
        IMFMediaType *type;
        DWORD index, flags;
        LONGLONG time;
        GUID major;

        CHECK( IMFSourceReader_ReadSample( reader, MF_SOURCE_READER_ANY_STREAM, 0, &index, &flags, &time, &sample ) );
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) ended++;
        if (flags & MF_SOURCE_READERF_ERROR) failed( "a sample", E_FAIL );
        if (!sample) continue;
        CHECK( IMFSourceReader_GetCurrentMediaType( reader, index, &type ) );
        CHECK( IMFMediaType_GetMajorType( type, &major ) );
        IMFMediaType_Release( type );
        if (IsEqualGUID( &major, &MFMediaType_Audio ))
        {
            DWORD size;
            BYTE *data;
            CHECK( IMFSample_ConvertToContiguousBuffer( sample, &buffer ) );
            CHECK( IMFMediaBuffer_Lock( buffer, &data, NULL, &size ) );
            hear( data, size );
            IMFMediaBuffer_Unlock( buffer );
        }
        else if (kind)
        {
            CHECK( IMFSample_GetBufferByIndex( sample, 0, &buffer ) );
            see_texture( buffer, time );
        }
        else
        {
            CHECK( IMFSample_ConvertToContiguousBuffer( sample, &buffer ) );
            see_memory( reader, buffer, time );
        }
        IMFMediaBuffer_Release( buffer );
        IMFSample_Release( sample );
    }
    STEP( "the reader's release" );
    IMFSourceReader_Release( reader );
    check_seen();
    check_heard( 2, 440, 880, 0.99 );
}

/* What the session's two sinks are given. */
static IMFMediaType *session_picture;
static HRESULT WINAPI sink_QueryInterface( IMFSampleGrabberSinkCallback *iface, REFIID iid, void **out )
{
    if (!IsEqualGUID( iid, &IID_IUnknown ) && !IsEqualGUID( iid, &IID_IMFClockStateSink ) && !IsEqualGUID( iid, &IID_IMFSampleGrabberSinkCallback ))
    {
        *out = NULL;
        return E_NOINTERFACE;
    }
    *out = iface;
    return S_OK;
}
static ULONG WINAPI sink_AddRef( IMFSampleGrabberSinkCallback *iface ) { return 2; }
static ULONG WINAPI sink_Release( IMFSampleGrabberSinkCallback *iface ) { return 1; }
static HRESULT WINAPI sink_OnClockStart( IMFSampleGrabberSinkCallback *iface, MFTIME time, LONGLONG offset ) { return S_OK; }
static HRESULT WINAPI sink_OnClockStop( IMFSampleGrabberSinkCallback *iface, MFTIME time ) { return S_OK; }
static HRESULT WINAPI sink_OnClockPause( IMFSampleGrabberSinkCallback *iface, MFTIME time ) { return S_OK; }
static HRESULT WINAPI sink_OnClockRestart( IMFSampleGrabberSinkCallback *iface, MFTIME time ) { return S_OK; }
static HRESULT WINAPI sink_OnClockSetRate( IMFSampleGrabberSinkCallback *iface, MFTIME time, float rate ) { return S_OK; }
static HRESULT WINAPI sink_OnSetPresentationClock( IMFSampleGrabberSinkCallback *iface, IMFPresentationClock *clock ) { return S_OK; }
static HRESULT WINAPI sink_OnShutdown( IMFSampleGrabberSinkCallback *iface ) { return S_OK; }
static HRESULT WINAPI sink_OnProcessSample( IMFSampleGrabberSinkCallback *iface, REFGUID major, DWORD flags, LONGLONG time,
                                            LONGLONG duration, const BYTE *data, DWORD size )
{
    if (IsEqualGUID( major, &MFMediaType_Audio )) hear( data, size );
    else
    {
        unsigned width, height;
        const BYTE *top;
        int pitch;
        top = top_of( session_picture, data, &pitch, &width, &height );
        see( top, pitch, width, height, time );
    }
    return S_OK;
}
static IMFSampleGrabberSinkCallbackVtbl sink_vtbl =
{
    sink_QueryInterface, sink_AddRef, sink_Release, sink_OnClockStart, sink_OnClockStop, sink_OnClockPause, sink_OnClockRestart,
    sink_OnClockSetRate, sink_OnSetPresentationClock, sink_OnProcessSample, sink_OnShutdown,
};
static IMFSampleGrabberSinkCallback sink_callback = { &sink_vtbl };

static void run_session( const WCHAR *file )
{
    IMFPresentationDescriptor *presentation;
    ULONGLONG started = 0, given = 0, took;
    IMFSourceResolver *resolver;
    IMFMediaSession *session;
    MF_OBJECT_TYPE object;
    IMFTopology *topology;
    IMFMediaSource *source;
    PROPVARIANT start;
    IUnknown *unknown;
    DWORD i, count;

    CHECK( MFCreateSourceResolver( &resolver ) );
    CHECK( IMFSourceResolver_CreateObjectFromURL( resolver, file, MF_RESOLUTION_MEDIASOURCE, NULL, &object, &unknown ) );
    CHECK( IUnknown_QueryInterface( unknown, &IID_IMFMediaSource, (void **)&source ) );
    CHECK( IMFMediaSource_CreatePresentationDescriptor( source, &presentation ) );
    CHECK( IMFPresentationDescriptor_GetStreamDescriptorCount( presentation, &count ) );
    CHECK( MFCreateTopology( &topology ) );
    for (i = 0; i < count; i++)
    {
        IMFTopologyNode *from, *to;
        IMFMediaTypeHandler *handler;
        IMFStreamDescriptor *stream;
        IMFActivate *activate;
        IMFMediaType *type;
        BOOL selected;
        GUID major;

        CHECK( IMFPresentationDescriptor_GetStreamDescriptorByIndex( presentation, i, &selected, &stream ) );
        CHECK( IMFPresentationDescriptor_SelectStream( presentation, i ) );
        CHECK( IMFStreamDescriptor_GetMediaTypeHandler( stream, &handler ) );
        CHECK( IMFMediaTypeHandler_GetMajorType( handler, &major ) );
        CHECK( MFCreateMediaType( &type ) );
        CHECK( IMFMediaType_SetGUID( type, &MF_MT_MAJOR_TYPE, &major ) );
        if (IsEqualGUID( &major, &MFMediaType_Video ))
        {
            CHECK( IMFMediaType_SetGUID( type, &MF_MT_SUBTYPE, &MFVideoFormat_RGB32 ) );
            CHECK( IMFMediaType_SetUINT64( type, &MF_MT_FRAME_SIZE, (UINT64)640 << 32 | 360 ) );
            CHECK( IMFMediaType_SetUINT32( type, &MF_MT_DEFAULT_STRIDE, 640 * 4 ) );
            session_picture = type;
        }
        else
        {
            heard.rate = 48000;
            heard.channels = 2;
            CHECK( IMFMediaType_SetGUID( type, &MF_MT_SUBTYPE, &MFAudioFormat_PCM ) );
            CHECK( IMFMediaType_SetUINT32( type, &MF_MT_AUDIO_NUM_CHANNELS, 2 ) );
            CHECK( IMFMediaType_SetUINT32( type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000 ) );
            CHECK( IMFMediaType_SetUINT32( type, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16 ) );
            CHECK( IMFMediaType_SetUINT32( type, &MF_MT_AUDIO_BLOCK_ALIGNMENT, 4 ) );
            CHECK( IMFMediaType_SetUINT32( type, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 192000 ) );
        }
        CHECK( MFCreateSampleGrabberSinkActivate( type, &sink_callback, &activate ) );
        CHECK( MFCreateTopologyNode( MF_TOPOLOGY_SOURCESTREAM_NODE, &from ) );
        CHECK( IMFTopologyNode_SetUnknown( from, &MF_TOPONODE_SOURCE, (IUnknown *)source ) );
        CHECK( IMFTopologyNode_SetUnknown( from, &MF_TOPONODE_PRESENTATION_DESCRIPTOR, (IUnknown *)presentation ) );
        CHECK( IMFTopologyNode_SetUnknown( from, &MF_TOPONODE_STREAM_DESCRIPTOR, (IUnknown *)stream ) );
        CHECK( MFCreateTopologyNode( MF_TOPOLOGY_OUTPUT_NODE, &to ) );
        CHECK( IMFTopologyNode_SetObject( to, (IUnknown *)activate ) );
        CHECK( IMFTopologyNode_SetUINT32( to, &MF_TOPONODE_STREAMID, 0 ) );
        CHECK( IMFTopologyNode_SetUINT32( to, &MF_TOPONODE_NOSHUTDOWN_ON_REMOVE, FALSE ) );
        CHECK( IMFTopology_AddNode( topology, from ) );
        CHECK( IMFTopology_AddNode( topology, to ) );
        CHECK( IMFTopologyNode_ConnectOutput( from, 0, to, 0 ) );
    }
    CHECK( MFCreateMediaSession( NULL, &session ) );
    CHECK( IMFMediaSession_SetTopology( session, 0, topology ) );
    PropVariantInit( &start );
    CHECK( IMFMediaSession_Start( session, &no_guid, &start ) );
    for (;;)
    {
        MediaEventType what;
        IMFMediaEvent *event;
        HRESULT status;

        CHECK( IMFMediaSession_GetEvent( session, 0, &event ) );
        CHECK( IMFMediaEvent_GetType( event, &what ) );
        CHECK( IMFMediaEvent_GetStatus( event, &status ) );
        IMFMediaEvent_Release( event );
        if (FAILED( status )) failed( "the session", status );
        if (what == MESessionStarted) started = GetTickCount64();
        if (what == MEEndOfPresentation) given = GetTickCount64() - started;
        if (what == MESessionEnded) break;
    }
    took = GetTickCount64() - started;
    printf( "session: %.2f s for a clip of 2, its source at the end after %.2f\n", took / 1000.0, given / 1000.0 );
    if (took < 1800 || took > 2600) WRONG( "the clock" );
    CHECK( IMFMediaSession_Close( session ) );
    STEP( "the session's shutdown" );
    Sleep( 200 );
    IMFMediaSource_Shutdown( source );
    IMFMediaSession_Shutdown( session );
    check_seen();
    check_heard( 2, 440, 880, 0.99 );
}

/* The brightness and the colours of a frame, all of it one colour. */
static const BYTE repacked[3] = { 100, 90, 200 };

static IMFMediaType *video_type( const GUID *subtype )
{
    IMFMediaType *type;
    CHECK( MFCreateMediaType( &type ) );
    CHECK( IMFMediaType_SetGUID( type, &MF_MT_MAJOR_TYPE, &MFMediaType_Video ) );
    CHECK( IMFMediaType_SetGUID( type, &MF_MT_SUBTYPE, subtype ) );
    CHECK( IMFMediaType_SetUINT64( type, &MF_MT_FRAME_SIZE, (UINT64)1280 << 32 | 720 ) );
    return type;
}

static IMFSample *video_sample( IMFMediaBuffer **buffer )
{
    const DWORD size = 1280 * 720 * 3 / 2;
    IMFSample *sample;
    CHECK( MFCreateMemoryBuffer( size, buffer ) );
    CHECK( IMFMediaBuffer_SetCurrentLength( *buffer, size ) );
    CHECK( MFCreateSample( &sample ) );
    CHECK( IMFSample_AddBuffer( sample, *buffer ) );
    return sample;
}

static void run_repack( const char *name, const GUID *clsid )
{
    const DWORD pixels = 1280 * 720;
    MFT_OUTPUT_DATA_BUFFER output = {0};
    IMFMediaBuffer *from, *to;
    IMFTransform *converter;
    IMFMediaType *type;
    IMFSample *sample;
    DWORD i, status;
    BYTE *data, got[3];

    CHECK( CoCreateInstance( clsid, NULL, CLSCTX_INPROC_SERVER, &IID_IMFTransform, (void **)&converter ) );
    type = video_type( &MFVideoFormat_NV12 );
    CHECK( IMFMediaType_SetUINT32( type, &MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709 ) );
    CHECK( IMFTransform_SetInputType( converter, 0, type, 0 ) );
    IMFMediaType_Release( type );
    type = video_type( &MFVideoFormat_I420 );
    CHECK( IMFTransform_SetOutputType( converter, 0, type, 0 ) );
    IMFMediaType_Release( type );

    sample = video_sample( &from );
    CHECK( IMFMediaBuffer_Lock( from, &data, NULL, NULL ) );
    memset( data, repacked[0], pixels );
    for (i = 0; i < pixels / 2; i++) data[pixels + i] = repacked[1 + i % 2];
    IMFMediaBuffer_Unlock( from );
    CHECK( IMFTransform_ProcessInput( converter, 0, sample, 0 ) );
    output.pSample = video_sample( &to );
    CHECK( IMFTransform_ProcessOutput( converter, 0, 1, &output, &status ) );
    CHECK( IMFMediaBuffer_Lock( to, &data, NULL, NULL ) );
    got[0] = data[pixels / 2 + 640];
    got[1] = data[pixels + pixels / 8 + 320];
    got[2] = data[pixels + pixels / 4 + pixels / 8 + 320];
    IMFMediaBuffer_Unlock( to );
    printf( "%s: %u %u %u from %u %u %u\n", name, got[0], got[1], got[2], repacked[0], repacked[1], repacked[2] );
    if (memcmp( got, repacked, 3 )) WRONG( "the %s changed the colours", name );
    IMFSample_Release( output.pSample );
    IMFSample_Release( sample );
    IMFMediaBuffer_Release( from );
    IMFMediaBuffer_Release( to );
    IMFTransform_Release( converter );
}

int wmain( int argc, WCHAR **argv )
{
    if (argc < 3) return 2;
    InitializeCriticalSection( &heard_cs );
    since = GetTickCount64();
    CloseHandle( CreateThread( NULL, 0, watch, NULL, 0, NULL ) );
    CHECK( CoInitializeEx( NULL, COINIT_MULTITHREADED ) );
    if (!lstrcmpW( argv[1], L"mp3" )) run_mp3( argv[2] );
    else if (!lstrcmpW( argv[1], L"music" )) run_music( argv[2], argc > 3 ? _wtoi( argv[3] ) : 24 );
    else
    {
        CHECK( MFStartup( MF_VERSION, MFSTARTUP_FULL ) );
        if (!lstrcmpW( argv[1], L"reader" )) run_reader( argv[2], IN_MEMORY );
        else if (!lstrcmpW( argv[1], L"texture" )) run_reader( argv[2], IN_TEXTURES );
        else if (!lstrcmpW( argv[1], L"shared" )) run_reader( argv[2], IN_SHARED_TEXTURES );
        else if (!lstrcmpW( argv[1], L"session" )) run_session( argv[2] );
        else if (!lstrcmpW( argv[1], L"repack" ))
        {
            run_repack( "video processor", &video_processor );
            run_repack( "colour converter", &colour_converter );
        }
        else return 2;
        CHECK( MFShutdown() );
    }
    printf( wrong ? "NOT RIGHT\n" : "right\n" );
    fflush( stdout );
    return wrong ? 1 : 0;
}
