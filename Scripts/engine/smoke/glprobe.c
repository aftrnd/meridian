/*
 * glprobe — an OpenGL 3.2 core context, asked for the way SDL2 asks.
 *
 * A game on SDL2 names a version and the core profile and leaves the
 * forward-compatible bit out, and SDL 2.0.6 to 2.26 adds
 * WGL_CONTEXT_OPENGL_NO_ERROR_ARB wherever WGL_ARB_create_context_no_error is
 * offered. Wine 11's Mac driver refused both, and (the) Gnorp Apologue ended at
 * its start: "Could not create GL context: Invalid parameter". The probe makes that context in a small window, draws with it and
 * reads a pixel back. Exit code 0 on success.
 *
 * Build: x86_64-w64-mingw32-gcc -O2 -o glprobe64.exe glprobe.c -lopengl32 -lgdi32
 */
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    PIXELFORMATDESCRIPTOR pfd = { sizeof pfd, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
                                  PFD_TYPE_RGBA, 32, .cDepthBits = 24, .cStencilBits = 8 };
    PFNWGLCREATECONTEXTATTRIBSARBPROC create;
    PFNWGLGETEXTENSIONSSTRINGARBPROC extensions;
    int attribs[] = { WGL_CONTEXT_MAJOR_VERSION_ARB, 3, WGL_CONTEXT_MINOR_VERSION_ARB, 2,
                      WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB, 0, 0, 0 };
    unsigned char pixel[4] = {0};
    const char *version;
    HGLRC legacy, core;
    int offered, major = 0, ok;

    HWND hwnd = CreateWindowA("STATIC", "Meridian OpenGL probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              100, 100, 320, 240, NULL, NULL, NULL, NULL);
    HDC hdc = GetDC(hwnd);
    if (!SetPixelFormat(hdc, ChoosePixelFormat(hdc, &pfd), &pfd)) { printf("SetPixelFormat failed\n"); return 1; }
    legacy = wglCreateContext(hdc);
    if (!legacy || !wglMakeCurrent(hdc, legacy)) { printf("no legacy context\n"); return 1; }
    printf("legacy: %s\n", (const char *)glGetString(GL_VERSION));

    create = (void *)wglGetProcAddress("wglCreateContextAttribsARB");
    extensions = (void *)wglGetProcAddress("wglGetExtensionsStringARB");
    if (!create || !extensions) { printf("no wglCreateContextAttribsARB\n"); return 1; }
    offered = strstr(extensions(hdc), "WGL_ARB_create_context_no_error") != NULL;
    if (offered) attribs[6] = WGL_CONTEXT_OPENGL_NO_ERROR_ARB;

    core = create(hdc, NULL, attribs);
    if (!core || !wglMakeCurrent(hdc, core)) {
        printf("no 3.2 core context (no_error %s): error 0x%lx\nRESULT FAIL\n", offered ? "offered" : "not offered", GetLastError());
        return 1;
    }
    version = (const char *)glGetString(GL_VERSION);
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glClearColor(1, 0.5f, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glReadPixels(160, 120, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    SwapBuffers(hdc);
    ok = major >= 3 && pixel[0] == 255 && pixel[1] >= 127 && pixel[1] <= 128 && pixel[2] == 0;
    printf("core: %s (no_error %s), pixel %02x%02x%02x\nRESULT %s\n", version, offered ? "offered" : "not offered",
           pixel[0], pixel[1], pixel[2], ok ? "PASS" : "FAIL");
    return !ok;
}
