/* Does Direct3D 8 draw the right picture? Games from 2000 to 2004 use it: the
 * first of its kind with shaders, beside the fixed pipeline that most of them
 * still drew with.
 *
 *   d3d8.exe    in a hidden window: a cleared picture, a coloured triangle pair,
 *               a texture times a colour, vertex shader 1.1 with pixel shader
 *               1.1, blending, and a picture drawn into a texture first
 *
 * Each is read back at two points and compared. Exit code 0: all right.
 */
#define COBJMACROS
#include <windows.h>
#include <d3d8.h>
#include <stdio.h>

enum { WIDTH = 320, HEIGHT = 180 };

static IDirect3DDevice8 *device;
static int failed;

struct flat { float x, y, z, w; DWORD colour; float u, v; };
enum { FLAT = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1 };
struct shaped { float x, y, z, u, v; };

static int near_to(DWORD a, DWORD b)
{
    int i;
    for (i = 0; i < 24; i += 8) if (abs((int)(a >> i & 255) - (int)(b >> i & 255)) > 1) return 0;
    return 1;
}

/* What is on the left and on the right of the picture? */
static void look(const char *what, DWORD left, DWORD right)
{
    IDirect3DSurface8 *back = NULL; D3DLOCKED_RECT lock = { 0 }; DWORD got[2] = { 0xdead, 0xdead };
    if (SUCCEEDED(IDirect3DDevice8_GetBackBuffer(device, 0, D3DBACKBUFFER_TYPE_MONO, &back))
        && SUCCEEDED(IDirect3DSurface8_LockRect(back, &lock, NULL, D3DLOCK_READONLY))) {
        const DWORD *row = (const DWORD *)((const char *)lock.pBits + HEIGHT / 2 * lock.Pitch);
        got[0] = row[WIDTH / 4] & 0xffffff; got[1] = row[WIDTH * 3 / 4] & 0xffffff;
        IDirect3DSurface8_UnlockRect(back);
    }
    if (back) IDirect3DSurface8_Release(back);
    int right_one = near_to(got[0], left) && near_to(got[1], right);
    printf("    %-6s %-32s %06lx %06lx%s", right_one ? "ok" : "WRONG", what, got[0], got[1], right_one ? "\n" : "");
    if (!right_one) printf(", should be %06lx %06lx\n", left, right);
    failed |= !right_one;
}

static void quad(DWORD left, DWORD right)
{
    const float w = WIDTH, h = HEIGHT, m = WIDTH / 2;
    const struct flat v[] = { { 0, 0, 0.5f, 1, left, 0, 0 }, { m, 0, 0.5f, 1, left, 0.5f, 0 }, { 0, h, 0.5f, 1, left, 0, 1 }, { m, h, 0.5f, 1, left, 0.5f, 1 },
                              { m, 0, 0.5f, 1, right, 0.5f, 0 }, { w, 0, 0.5f, 1, right, 1, 0 }, { m, h, 0.5f, 1, right, 0.5f, 1 }, { w, h, 0.5f, 1, right, 1, 1 } };
    IDirect3DDevice8_SetVertexShader(device, FLAT);
    IDirect3DDevice8_DrawPrimitiveUP(device, D3DPT_TRIANGLESTRIP, 2, v, sizeof(*v));
    IDirect3DDevice8_DrawPrimitiveUP(device, D3DPT_TRIANGLESTRIP, 2, v + 4, sizeof(*v));
}

int main(void)
{
    /* position and texture coordinates in, the colour from a constant */
    static const DWORD declaration[] = { D3DVSD_STREAM(0), D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3), D3DVSD_REG(D3DVSDE_TEXCOORD0, D3DVSDT_FLOAT2), D3DVSD_END() };
    static const DWORD vertex_code[] = { 0xfffe0101, 0x00000001, 0xc00f0000, 0x90e40000,  /* vs.1.1, mov oPos, v0 */
                                         0x00000001, 0xe00f0000, 0x90e40007, 0x00000001, 0xd00f0000, 0xa0e40000, 0x0000ffff }; /* mov oT0, v7, mov oD0, c0 */
    static const DWORD pixel_code[] = { 0xffff0101, 0x00000042, 0xb00f0000, 0x00000005, 0x800f0000, 0xb0e40000, 0x90e40000, 0x0000ffff }; /* ps.1.1, tex t0, mul r0, t0, v0 */
    static const struct shaped corners[] = { { -1, 1, 0.5f, 0, 0 }, { 1, 1, 0.5f, 1, 0 }, { -1, -1, 0.5f, 0, 1 }, { 1, -1, 0.5f, 1, 1 } };
    static const float tint[4] = { 0.5f, 1, 0.25f, 1 };
    IDirect3D8 *(WINAPI *create)(UINT); IDirect3D8 *d3d; IDirect3DTexture8 *texture, *target; IDirect3DSurface8 *into, *back, *depth = NULL;
    D3DADAPTER_IDENTIFIER8 who; D3DPRESENT_PARAMETERS pp = { 0 }; D3DLOCKED_RECT lock; DWORD vs, ps; HRESULT hr; int i;
    WNDCLASSA wc = { .lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "d3d8" };
    RegisterClassA(&wc);
    HWND window = CreateWindowA("d3d8", "d3d8", WS_OVERLAPPEDWINDOW, 0, 0, WIDTH, HEIGHT, NULL, NULL, wc.hInstance, NULL);

    create = (void *)GetProcAddress(LoadLibraryA("d3d8.dll"), "Direct3DCreate8");
    if (!create || !(d3d = create(D3D_SDK_VERSION))) { printf("    no Direct3D 8\n"); return 2; }
    if (SUCCEEDED(IDirect3D8_GetAdapterIdentifier(d3d, 0, D3DENUM_NO_WHQL_LEVEL, &who))) printf("    %s, %s\n", who.Description, who.Driver);
    pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_DISCARD; pp.hDeviceWindow = window;
    pp.BackBufferWidth = WIDTH; pp.BackBufferHeight = HEIGHT; pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 1;
    pp.EnableAutoDepthStencil = TRUE; pp.AutoDepthStencilFormat = D3DFMT_D24S8; pp.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    hr = IDirect3D8_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device);
    if (FAILED(hr)) { printf("    no device: %08lx\n", hr); return 2; }

    IDirect3DDevice8_Clear(device, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xff102030, 1, 0);
    look("a cleared picture", 0x102030, 0x102030);

    IDirect3DDevice8_SetRenderState(device, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_BeginScene(device);
    quad(0xffc08040, 0xff336699);
    IDirect3DDevice8_EndScene(device);
    look("two colours", 0xc08040, 0x336699);

    /* left half of it red, right half grey */
    IDirect3DDevice8_CreateTexture(device, 64, 64, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture);
    IDirect3DTexture8_LockRect(texture, 0, &lock, NULL, 0);
    for (i = 0; i < 64 * 64; i++) ((DWORD *)((char *)lock.pBits + i / 64 * lock.Pitch))[i % 64] = i % 64 < 32 ? 0xffff0000 : 0xff808080;
    IDirect3DTexture8_UnlockRect(texture, 0);
    IDirect3DDevice8_SetTexture(device, 0, (IDirect3DBaseTexture8 *)texture);
    IDirect3DDevice8_SetTextureStageState(device, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    IDirect3DDevice8_SetTextureStageState(device, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(device, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    IDirect3DDevice8_BeginScene(device);
    quad(0xff80ffff, 0xffffff80);
    IDirect3DDevice8_EndScene(device);
    look("a texture times a colour", 0x800000, 0x808040);

    IDirect3DDevice8_CreateVertexShader(device, declaration, vertex_code, &vs, 0);
    IDirect3DDevice8_CreatePixelShader(device, pixel_code, &ps);
    IDirect3DDevice8_SetVertexShader(device, vs);
    IDirect3DDevice8_SetPixelShader(device, ps);
    IDirect3DDevice8_SetVertexShaderConstant(device, 0, tint, 1);
    IDirect3DDevice8_BeginScene(device);
    IDirect3DDevice8_DrawPrimitiveUP(device, D3DPT_TRIANGLESTRIP, 2, corners, sizeof(*corners));
    IDirect3DDevice8_EndScene(device);
    look("shaders 1.1", 0x800000, 0x408020);
    IDirect3DDevice8_SetPixelShader(device, 0);

    IDirect3DDevice8_SetTexture(device, 0, NULL);
    IDirect3DDevice8_SetTextureStageState(device, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
    IDirect3DDevice8_SetRenderState(device, D3DRS_ALPHABLENDENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(device, D3DRS_SRCBLEND, D3DBLEND_ONE);
    IDirect3DDevice8_SetRenderState(device, D3DRS_DESTBLEND, D3DBLEND_ONE);
    IDirect3DDevice8_BeginScene(device);
    quad(0xff002000, 0xff100000);
    IDirect3DDevice8_EndScene(device);
    look("added to what is there", 0x802000, 0x508020);
    IDirect3DDevice8_SetRenderState(device, D3DRS_ALPHABLENDENABLE, FALSE);

    /* into a texture, then that texture into the picture */
    IDirect3DDevice8_CreateTexture(device, WIDTH, HEIGHT, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &target);
    IDirect3DTexture8_GetSurfaceLevel(target, 0, &into);
    IDirect3DDevice8_GetRenderTarget(device, &back);
    IDirect3DDevice8_GetDepthStencilSurface(device, &depth);
    IDirect3DDevice8_SetRenderTarget(device, into, NULL);
    IDirect3DDevice8_BeginScene(device);
    quad(0xff00c000, 0xff0000c0);
    IDirect3DDevice8_EndScene(device);
    IDirect3DDevice8_SetRenderTarget(device, back, depth);
    IDirect3DDevice8_SetTexture(device, 0, (IDirect3DBaseTexture8 *)target);
    IDirect3DDevice8_SetTextureStageState(device, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_BeginScene(device);
    quad(0xffffffff, 0xffffffff);
    IDirect3DDevice8_EndScene(device);
    look("a picture drawn before", 0x00c000, 0x0000c0);

    hr = IDirect3DDevice8_Present(device, NULL, NULL, NULL, NULL);
    printf("    %-6s shown: %08lx\n", SUCCEEDED(hr) ? "ok" : "WRONG", hr);
    return failed || FAILED(hr);
}
