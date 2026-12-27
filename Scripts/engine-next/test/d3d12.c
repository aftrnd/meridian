/* Direct3D 12: is there a device, and is what it draws right? d3d12.exe [draws]
 *
 * First which Direct3D 11 this program gets, by the library behind it: the two
 * come as a pair, and a game that needs Direct3D 12 may use both. Then a
 * device, and with it
 *   a compute shader: a million numbers, every one checked;
 *   a picture: 1,000 rectangles, each a draw of its own, every one checked;
 *   a window: 120 frames through a swap chain, each for one refresh of the
 *   display, the last one read back. The first half gets the window onto the
 *   screen, the second is timed: showing it may not go faster than the display.
 * With a number, what that many draws a frame cost: the time to record one, and
 * a frame from its first command to the graphics chip's last.
 *
 * RESULT PASS, FAIL, or NO DEVICE, and an exit code of 0, 1 or 4.
 */
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#include <initguid.h>
#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>

#define WIDTH 1280
#define HEIGHT 720

static ID3D12Device *device;
static ID3D12CommandQueue *queue;
static ID3D12CommandAllocator *allocator;
static ID3D12GraphicsCommandList *list;
static ID3D12Fence *fence;
static HANDLE done;
static UINT64 submitted;

static void result(const char *text, int code)
{
    printf("RESULT %s\n", text);
    fflush(stdout);
    ExitProcess(code);
}

static void check(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) return;
    printf("%s: 0x%08lx\n", what, (unsigned long)hr);
    result("FAIL", 1);
}

static double now(void)
{
    LARGE_INTEGER count, rate;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&rate);
    return (double)count.QuadPart / rate.QuadPart;
}

/* hands the list to the graphics chip and waits for it */
static void run(void)
{
    ID3D12CommandList *lists[] = { (ID3D12CommandList *)list };

    check(ID3D12GraphicsCommandList_Close(list), "closing the list");
    ID3D12CommandQueue_ExecuteCommandLists(queue, 1, lists);
    check(ID3D12CommandQueue_Signal(queue, fence, ++submitted), "the signal");
    if (ID3D12Fence_GetCompletedValue(fence) >= submitted) return;
    check(ID3D12Fence_SetEventOnCompletion(fence, submitted, done), "the fence's event");
    if (WaitForSingleObject(done, 20000)) check(E_FAIL, "the graphics chip's work never ended");
}

static void again(ID3D12PipelineState *pipeline)
{
    check(ID3D12CommandAllocator_Reset(allocator), "resetting the allocator");
    check(ID3D12GraphicsCommandList_Reset(list, allocator, pipeline), "resetting the list");
}

static ID3D12Resource *buffer(UINT64 size, D3D12_HEAP_TYPE type, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state)
{
    D3D12_HEAP_PROPERTIES heap = { type };
    D3D12_RESOURCE_DESC desc = { D3D12_RESOURCE_DIMENSION_BUFFER, 0, size, 1, 1, 1, DXGI_FORMAT_UNKNOWN, { 1, 0 },
                                 D3D12_TEXTURE_LAYOUT_ROW_MAJOR, flags };
    ID3D12Resource *made;

    check(ID3D12Device_CreateCommittedResource(device, &heap, D3D12_HEAP_FLAG_NONE, &desc, state, NULL,
                                               &IID_ID3D12Resource, (void **)&made), "a buffer");
    return made;
}

static void barrier(ID3D12Resource *resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER desc = { D3D12_RESOURCE_BARRIER_TYPE_TRANSITION };

    desc.Transition.pResource = resource;
    desc.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    desc.Transition.StateBefore = before;
    desc.Transition.StateAfter = after;
    ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &desc);
}

static D3D12_SHADER_BYTECODE compile(const char *source, const char *entry, const char *target)
{
    ID3DBlob *code = NULL, *errors = NULL;
    D3D12_SHADER_BYTECODE made;

    if (FAILED(D3DCompile(source, strlen(source), NULL, NULL, NULL, entry, target, 0, 0, &code, &errors)))
    {
        printf("%s: %s\n", entry, errors ? (char *)ID3D10Blob_GetBufferPointer(errors) : "?");
        result("FAIL", 1);
    }
    made.pShaderBytecode = ID3D10Blob_GetBufferPointer(code);
    made.BytecodeLength = ID3D10Blob_GetBufferSize(code);
    return made;
}

static ID3D12RootSignature *root_signature(D3D12_ROOT_PARAMETER *parameter)
{
    D3D12_ROOT_SIGNATURE_DESC desc = { 1, parameter, 0, NULL, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT };
    ID3D12RootSignature *made;
    ID3DBlob *blob;

    check(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, NULL), "writing a root signature");
    check(ID3D12Device_CreateRootSignature(device, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
                                           &IID_ID3D12RootSignature, (void **)&made), "a root signature");
    return made;
}

/* the first row of a texture's pixels in memory the program can read; <pitch> gets the bytes from row to row */
static const BYTE *read_back(ID3D12Resource *texture, D3D12_RESOURCE_STATES state, UINT *pitch)
{
    D3D12_TEXTURE_COPY_LOCATION from = { texture, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX };
    D3D12_TEXTURE_COPY_LOCATION to = { NULL, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
    D3D12_RESOURCE_DESC desc;
    UINT64 size;
    void *memory;

    desc = ID3D12Resource_GetDesc(texture);
    ID3D12Device_GetCopyableFootprints(device, &desc, 0, 1, 0, &to.PlacedFootprint, NULL, NULL, &size);
    to.pResource = buffer(size, D3D12_HEAP_TYPE_READBACK, 0, D3D12_RESOURCE_STATE_COPY_DEST);
    barrier(texture, state, D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12GraphicsCommandList_CopyTextureRegion(list, &to, 0, 0, 0, &from, NULL);
    barrier(texture, D3D12_RESOURCE_STATE_COPY_SOURCE, state);
    run();
    check(ID3D12Resource_Map(to.pResource, 0, NULL, &memory), "reading a picture");
    *pitch = to.PlacedFootprint.Footprint.RowPitch;
    return memory;
}

static int numbers(void)
{
    static const char source[] =
        "RWStructuredBuffer<uint> o : register(u0);"
        "[numthreads(64, 1, 1)] void main(uint3 i : SV_DispatchThreadID) { o[i.x] = i.x * 2654435761u ^ (i.x >> 3); }";
    const UINT count = 1 << 20;
    ID3D12Resource *out = buffer(count * 4, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    ID3D12Resource *back = buffer(count * 4, D3D12_HEAP_TYPE_READBACK, 0, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_ROOT_PARAMETER parameter = { D3D12_ROOT_PARAMETER_TYPE_UAV };
    D3D12_COMPUTE_PIPELINE_STATE_DESC desc = { root_signature(&parameter) };
    ID3D12PipelineState *pipeline;
    UINT i, wrong = 0, *got;

    desc.CS = compile(source, "main", "cs_5_0");
    check(ID3D12Device_CreateComputePipelineState(device, &desc, &IID_ID3D12PipelineState, (void **)&pipeline), "a compute pipeline");
    again(pipeline);
    ID3D12GraphicsCommandList_SetComputeRootSignature(list, desc.pRootSignature);
    ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(list, 0, ID3D12Resource_GetGPUVirtualAddress(out));
    ID3D12GraphicsCommandList_Dispatch(list, count / 64, 1, 1);
    barrier(out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12GraphicsCommandList_CopyResource(list, back, out);
    run();
    check(ID3D12Resource_Map(back, 0, NULL, (void **)&got), "reading the numbers");
    for (i = 0; i < count; i++) wrong += got[i] != (i * 2654435761u ^ (i >> 3));
    printf("numbers: %u, %u wrong\n", count, wrong);
    return !wrong;
}

static ID3D12PipelineState *rectangles;
static ID3D12RootSignature *rectangles_root;

/* <count> rectangles in rows of 200, each a draw of its own with its own colour */
static void draw_rectangles(D3D12_CPU_DESCRIPTOR_HANDLE target, int count)
{
    static const float black[4] = { 0, 0, 0, 1 };
    const D3D12_VIEWPORT viewport = { 0, 0, WIDTH, HEIGHT, 0, 1 };
    const D3D12_RECT scissor = { 0, 0, WIDTH, HEIGHT };
    const int columns = 200, rows = count / columns;
    int i;

    ID3D12GraphicsCommandList_SetGraphicsRootSignature(list, rectangles_root);
    ID3D12GraphicsCommandList_RSSetViewports(list, 1, &viewport);
    ID3D12GraphicsCommandList_RSSetScissorRects(list, 1, &scissor);
    ID3D12GraphicsCommandList_OMSetRenderTargets(list, 1, &target, FALSE, NULL);
    ID3D12GraphicsCommandList_ClearRenderTargetView(list, target, black, 0, NULL);
    ID3D12GraphicsCommandList_IASetPrimitiveTopology(list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    for (i = 0; i < count; i++)
    {
        const float constants[8] = { -1 + 2.0f * (i % columns) / columns, -1 + 2.0f * (i / columns) / rows, 2.0f / columns, 2.0f / rows,
                                     (i % 256) / 255.0f, (i / 256 % 256) / 255.0f, 0.5f, 1 };
        ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(list, 0, 8, constants, 0);
        ID3D12GraphicsCommandList_DrawInstanced(list, 4, 1, 0, 0);
    }
}

static int picture(int draws)
{
    static const char source[] =
        "cbuffer c : register(b0) { float4 rect; float4 color; };"
        "float4 vs(uint id : SV_VertexID) : SV_Position { return float4(rect.xy + float2(id & 1, id >> 1) * rect.zw, 0.5, 1); }"
        "float4 ps() : SV_Target { return color; }";
    const D3D12_HEAP_PROPERTIES heap = { D3D12_HEAP_TYPE_DEFAULT };
    const D3D12_RESOURCE_DESC desc = { D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, WIDTH, HEIGHT, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
                                       { 1, 0 }, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET };
    const D3D12_CLEAR_VALUE clear = { DXGI_FORMAT_R8G8B8A8_UNORM, { .Color = { 0, 0, 0, 1 } } };
    const D3D12_DESCRIPTOR_HEAP_DESC views_desc = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1 };
    D3D12_ROOT_PARAMETER parameter = { D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC state = { 0 };
    D3D12_CPU_DESCRIPTOR_HANDLE target;
    ID3D12DescriptorHeap *views;
    ID3D12Resource *texture;
    const BYTE *pixels;
    UINT pitch;
    int i, wrong = 0;

    parameter.Constants.Num32BitValues = 8;
    state.pRootSignature = rectangles_root = root_signature(&parameter);
    state.VS = compile(source, "vs", "vs_5_0");
    state.PS = compile(source, "ps", "ps_5_0");
    state.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    state.SampleMask = ~0u;
    state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    state.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    state.NumRenderTargets = 1;
    state.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    state.SampleDesc.Count = 1;
    check(ID3D12Device_CreateGraphicsPipelineState(device, &state, &IID_ID3D12PipelineState, (void **)&rectangles), "a graphics pipeline");
    check(ID3D12Device_CreateCommittedResource(device, &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_RENDER_TARGET, &clear,
                                               &IID_ID3D12Resource, (void **)&texture), "a texture");
    check(ID3D12Device_CreateDescriptorHeap(device, &views_desc, &IID_ID3D12DescriptorHeap, (void **)&views), "a descriptor heap");
    target = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(views);
    ID3D12Device_CreateRenderTargetView(device, texture, NULL, target);

    again(rectangles);
    draw_rectangles(target, 1000);
    pixels = read_back(texture, D3D12_RESOURCE_STATE_RENDER_TARGET, &pitch);
    for (i = 0; i < 1000; i++)
    {
        const BYTE *p = pixels + (HEIGHT - 1 - ((i / 200) * HEIGHT / 5 + 30)) * pitch + ((i % 200) * WIDTH / 200 + 3) * 4;
        wrong += p[0] != i % 256 || p[1] != i / 256 % 256 || abs(p[2] - 128) > 1 || p[3] != 255;
    }
    printf("picture: 1000 rectangles, %d wrong\n", wrong);

    if (draws)
    {
        double recording = 0, start = now(), began;

        for (i = 0; i < 60; i++)
        {
            again(rectangles);
            began = now();
            draw_rectangles(target, draws);
            recording += now() - began;
            run();
        }
        printf("cost: %d draws a frame, %.0f ns each to record, %.2f ms a frame from start to end\n",
               draws, recording / 60 / draws * 1e9, (now() - start) / 60 * 1e3);
    }
    return !wrong;
}

static int window(void)
{
    const DXGI_SWAP_CHAIN_DESC1 desc = { 320, 200, DXGI_FORMAT_R8G8B8A8_UNORM, FALSE, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 3,
                                         DXGI_SCALING_STRETCH, DXGI_SWAP_EFFECT_FLIP_DISCARD };
    const D3D12_DESCRIPTOR_HEAP_DESC views_desc = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 3 };
    D3D12_CPU_DESCRIPTOR_HANDLE first, target;
    ID3D12DescriptorHeap *views;
    ID3D12Resource *images[3];
    IDXGIFactory2 *factory;
    IDXGISwapChain1 *chain;
    IDXGISwapChain3 *chain3;
    const BYTE *pixel = NULL;
    double start = 0;
    UINT i, at, pitch, step;
    HWND hwnd;
    MSG msg;
    int right;

    hwnd = CreateWindowExA(0, "static", "Direct3D 12", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 60, 60, 340, 240, NULL, NULL, NULL, NULL);
    check(CreateDXGIFactory1(&IID_IDXGIFactory2, (void **)&factory), "the factory");
    check(IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)queue, hwnd, &desc, NULL, NULL, &chain), "a swap chain");
    check(IDXGISwapChain1_QueryInterface(chain, &IID_IDXGISwapChain3, (void **)&chain3), "IDXGISwapChain3");
    check(ID3D12Device_CreateDescriptorHeap(device, &views_desc, &IID_ID3D12DescriptorHeap, (void **)&views), "a descriptor heap");
    step = ID3D12Device_GetDescriptorHandleIncrementSize(device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    first = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(views);
    for (i = 0; i < 3; i++)
    {
        check(IDXGISwapChain3_GetBuffer(chain3, i, &IID_ID3D12Resource, (void **)&images[i]), "the swap chain's images");
        target.ptr = first.ptr + i * step;
        ID3D12Device_CreateRenderTargetView(device, images[i], NULL, target);
    }

    for (i = 0; i < 120; i++)
    {
        const float colour[4] = { i / 255.0f, 0.5f, 1 - i / 255.0f, 1 };

        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        if (i == 60) start = now();
        at = IDXGISwapChain3_GetCurrentBackBufferIndex(chain3);
        target.ptr = first.ptr + at * step;
        again(NULL);
        barrier(images[at], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list, target, colour, 0, NULL);
        barrier(images[at], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        if (i == 119) pixel = read_back(images[at], D3D12_RESOURCE_STATE_PRESENT, &pitch) + 100 * pitch + 160 * 4;
        else run();
        check(IDXGISwapChain3_Present(chain3, 1, 0), "showing a frame");
    }
    start = now() - start;
    right = pixel[0] == 119 && abs(pixel[1] - 128) <= 1 && pixel[2] == 136 && pixel[3] == 255;
    printf("window: %.0f frames a second, the last one %s (%d %d %d %d)\n", 60 / start, right ? "right" : "WRONG",
           pixel[0], pixel[1], pixel[2], pixel[3]);
    DestroyWindow(hwnd);
    return right;
}

int main(int argc, char **argv)
{
    static const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0,
                                                D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    const D3D12_COMMAND_QUEUE_DESC queue_desc = { D3D12_COMMAND_LIST_TYPE_DIRECT };
    D3D12_FEATURE_DATA_SHADER_MODEL model = { D3D_SHADER_MODEL_6_6 };
    ID3D11Device *device11 = NULL;
    HRESULT hr;
    int i;

    hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &device11, NULL, NULL);
    printf("Direct3D 11: %s, 0x%08lx\n", GetModuleHandleA("winemetal.dll") ? "DXMT" : "Wine's own", (unsigned long)hr);
    if (device11) ID3D11Device_Release(device11);

    for (i = 0; i < ARRAYSIZE(levels); i++)
        if (SUCCEEDED(hr = D3D12CreateDevice(NULL, levels[i], &IID_ID3D12Device, (void **)&device))) break;
    if (FAILED(hr))
    {
        printf("Direct3D 12: no device, 0x%08lx\n", (unsigned long)hr);
        result("NO DEVICE", 4);
    }
    while (model.HighestShaderModel > D3D_SHADER_MODEL_5_1 &&
           FAILED(ID3D12Device_CheckFeatureSupport(device, D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model)))) model.HighestShaderModel--;
    printf("Direct3D 12: feature level %x, shader model %x\n", levels[i], model.HighestShaderModel);

    check(ID3D12Device_CreateCommandQueue(device, &queue_desc, &IID_ID3D12CommandQueue, (void **)&queue), "a queue");
    check(ID3D12Device_CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&allocator), "an allocator");
    check(ID3D12Device_CreateCommandList(device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, NULL, &IID_ID3D12GraphicsCommandList, (void **)&list), "a list");
    check(ID3D12GraphicsCommandList_Close(list), "closing the list");
    check(ID3D12Device_CreateFence(device, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence), "a fence");
    done = CreateEventA(NULL, FALSE, FALSE, NULL);

    /* all three, whatever the first says */
    i = numbers();
    i &= picture(argc > 1 ? atoi(argv[1]) : 0);
    i &= window();
    result(i ? "PASS" : "FAIL", i ? 0 : 1);
    return 0;
}
