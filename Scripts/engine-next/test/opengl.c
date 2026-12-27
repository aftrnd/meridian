/* An OpenGL 3.2 core context in a window made the way SDL2 makes one:
 * opengl.exe [seconds]
 * What a context with the old functions says its version is:
 * opengl.exe version <the number it has to say>
 *
 * The context: a game on SDL2 names a version and the core profile and leaves
 * the forward-compatible bit out, and SDL 2.0.6 to 2.26 adds
 * WGL_CONTEXT_OPENGL_NO_ERROR_ARB wherever WGL_ARB_create_context_no_error is
 * offered. A driver that refuses either ends such a game at its start ("Could
 * not create GL context: Invalid parameter"). This makes that context, draws
 * with it and reads a pixel back: RESULT PASS or FAIL, and the exit code says
 * the same.
 *
 * The window: SDL2's class has no background brush, its window answers
 * WM_ERASEBKGND and WM_PAINT without drawing, and it is created hidden, given
 * its pixel format and only then shown (SDL 2.0.7, WIN_CreateWindow and
 * WIN_WindowProc). So nothing but OpenGL ever draws in it, which is the case
 * a window driver has to count as drawn.
 *
 * With seconds it then prints "ready" and keeps drawing for that long, so the
 * window can be looked at from outside (run-opengl.sh).
 *
 * The version: a game on SFML asks for 3.0 without a profile, draws with the
 * functions of OpenGL 1 and shaders of 2.1, and may look at nothing but the
 * number it is told (MoonQuest: "Cannot initialise OpenGL 3.0!"). This asks the
 * same way, reads the number both ways a program can, and draws with the old
 * functions and a shader, which has to work whatever the number is.
 */
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message)
    {
    case WM_PAINT:      ValidateRect(hwnd, NULL); return 0;
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcA(hwnd, message, wparam, lparam);
}

/* asks for 3.0 the way SFML does; the number read is <wanted>, and the old functions and a shader still draw */
static int says_version(HDC hdc, const char *wanted)
{
    static const char source[] = "#version 120\nuniform vec4 tint; void main() { gl_FragColor = gl_Color * tint; }";
    const int attribs[] = { WGL_CONTEXT_MAJOR_VERSION_ARB, 3, WGL_CONTEXT_MINOR_VERSION_ARB, 0, 0, 0 };
    PFNWGLCREATECONTEXTATTRIBSARBPROC create = (void *)wglGetProcAddress("wglCreateContextAttribsARB");
    PFNGLCREATESHADERPROC create_shader = (void *)wglGetProcAddress("glCreateShader");
    PFNGLSHADERSOURCEPROC shader_source = (void *)wglGetProcAddress("glShaderSource");
    PFNGLCOMPILESHADERPROC compile_shader = (void *)wglGetProcAddress("glCompileShader");
    PFNGLCREATEPROGRAMPROC create_program = (void *)wglGetProcAddress("glCreateProgram");
    PFNGLATTACHSHADERPROC attach_shader = (void *)wglGetProcAddress("glAttachShader");
    PFNGLLINKPROGRAMPROC link_program = (void *)wglGetProcAddress("glLinkProgram");
    PFNGLUSEPROGRAMPROC use_program = (void *)wglGetProcAddress("glUseProgram");
    PFNGLGETUNIFORMLOCATIONPROC uniform_location = (void *)wglGetProcAddress("glGetUniformLocation");
    PFNGLUNIFORM4FPROC uniform = (void *)wglGetProcAddress("glUniform4f");
    const char *text = source, *version;
    unsigned char pixel[4] = {0};
    GLint major = 0, minor = 0, extensions = 0;
    GLenum error;
    char number[16];
    GLuint shader, program;
    HGLRC context;
    int ok;

    context = create ? create(hdc, NULL, attribs) : NULL;
    if (!context || !wglMakeCurrent(hdc, context)) { printf("no 3.0 context\n"); return 0; }
    version = (const char *)glGetString(GL_VERSION);
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    glGetIntegerv(GL_NUM_EXTENSIONS, &extensions);
    snprintf(number, sizeof number, "%d.%d", major, minor);
    error = glGetError();

    shader = create_shader(GL_FRAGMENT_SHADER);
    shader_source(shader, 1, &text, NULL);
    compile_shader(shader);
    program = create_program();
    attach_shader(program, shader);
    link_program(program);
    use_program(program);
    uniform(uniform_location(program, "tint"), 1, 0.5f, 0, 1);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glBegin(GL_QUADS);
    glColor3f(1, 1, 1);
    glVertex2f(-1, -1); glVertex2f(1, -1); glVertex2f(1, 1); glVertex2f(-1, 1);
    glEnd();
    glReadPixels(160, 120, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    ok = pixel[0] == 255 && pixel[1] >= 127 && pixel[1] <= 128 && pixel[2] == 0;
    printf("asked for 3.0: %s, by number %s%s, %d extensions, pixel %02x%02x%02x\n", version, number,
           error ? " and an error" : "", (int)extensions, pixel[0], pixel[1], pixel[2]);
    /* OpenGL 2 does not know these names and says so; from 3.0 on they are part of it */
    return ok && !strcmp(number, wanted) && !strncmp(version, wanted, strlen(wanted)) && extensions > 0 &&
           (major < 3 || !error);
}

int main(int argc, char **argv)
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
    DWORD until;
    MSG msg;

    WNDCLASSA class = { .style = CS_BYTEALIGNCLIENT | CS_OWNDC, .lpfnWndProc = window_proc,
                        .hInstance = GetModuleHandleA(NULL), .lpszClassName = "opengl test" };
    HWND hwnd;
    HDC hdc;

    setvbuf(stdout, NULL, _IONBF, 0);
    RegisterClassA(&class);
    hwnd = CreateWindowA(class.lpszClassName, "opengl test",
                         WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
                         300, 300, 400, 300, NULL, NULL, class.hInstance, NULL);
    if (!hwnd) { printf("no window\nRESULT FAIL\n"); return 1; }
    hdc = GetDC(hwnd);
    if (!SetPixelFormat(hdc, ChoosePixelFormat(hdc, &pfd), &pfd)) { printf("SetPixelFormat failed\nRESULT FAIL\n"); return 1; }
    ShowWindow(hwnd, SW_SHOW);
    legacy = wglCreateContext(hdc);
    if (!legacy || !wglMakeCurrent(hdc, legacy)) { printf("no legacy context\nRESULT FAIL\n"); return 1; }
    printf("legacy: %s\n", (const char *)glGetString(GL_VERSION));
    if (argc > 2 && !strcmp(argv[1], "version"))
    {
        ok = says_version(hdc, argv[2]);
        printf("RESULT %s\n", ok ? "PASS" : "FAIL");
        return !ok;
    }

    create = (void *)wglGetProcAddress("wglCreateContextAttribsARB");
    extensions = (void *)wglGetProcAddress("wglGetExtensionsStringARB");
    if (!create || !extensions) { printf("no wglCreateContextAttribsARB\nRESULT FAIL\n"); return 1; }
    offered = strstr(extensions(hdc), "WGL_ARB_create_context_no_error") != NULL;
    if (offered) attribs[6] = WGL_CONTEXT_OPENGL_NO_ERROR_ARB;

    core = create(hdc, NULL, attribs);
    if (!core || !wglMakeCurrent(hdc, core))
    {
        printf("no 3.2 core context (no_error %s): error 0x%lx\nRESULT FAIL\n",
               offered ? "offered" : "not offered", GetLastError());
        return 1;
    }
    version = (const char *)glGetString(GL_VERSION);
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glClearColor(1, 0.5f, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glReadPixels(160, 120, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    SwapBuffers(hdc);
    ok = major >= 3 && pixel[0] == 255 && pixel[1] >= 127 && pixel[1] <= 128 && pixel[2] == 0;
    printf("core: %s (no_error %s), pixel %02x%02x%02x\nRESULT %s\n", version,
           offered ? "offered" : "not offered", pixel[0], pixel[1], pixel[2], ok ? "PASS" : "FAIL");

    if (argc > 1)
    {
        until = GetTickCount() + atoi(argv[1]) * 1000;
        printf("ready\n");
        while ((int)(until - GetTickCount()) > 0)
        {
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
            glClear(GL_COLOR_BUFFER_BIT);
            SwapBuffers(hdc);
            Sleep(50);
        }
    }
    return !ok;
}
