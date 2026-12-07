/*
 * gltest.c - standalone Win32 WGL + OpenGL verification client for Zink on Turnip (ruanwddm).
 * SPDX-License-Identifier: MIT. CRT-free except standard UCRT/Win32 imports (kernel32/user32/gdi32).
 * Tests opengl32.dll -> libgallium_wgl.dll -> vulkan-1.dll -> vulkan_freedreno.dll end-to-end:
 *   ChoosePixelFormat -> SetPixelFormat -> wglCreateContext -> wglMakeCurrent ->
 *   glGetString(VENDOR/RENDERER/VERSION) -> glClear(0x20/40/80) + glReadPixels + SwapBuffers.
 * Pass `spin` on argv[1] to keep presenting a colored frame for `N` seconds (default 5 s for `spin`).
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int GLenum;
typedef unsigned int GLbitfield;
typedef int GLint;
typedef int GLsizei;
typedef float GLclampf;
typedef float GLfloat;
typedef unsigned char GLubyte;

#define GL_COLOR_BUFFER_BIT 0x00004000u
#define GL_VENDOR           0x1F00u
#define GL_RENDERER         0x1F01u
#define GL_VERSION          0x1F02u
#define GL_RGBA             0x1908u
#define GL_UNSIGNED_BYTE    0x1401u
#define GL_TRIANGLES        0x0004u

static HGLRC (WINAPI *p_wglCreateContext)(HDC);
static BOOL  (WINAPI *p_wglDeleteContext)(HGLRC);
static BOOL  (WINAPI *p_wglMakeCurrent)(HDC, HGLRC);
static void  (WINAPI *p_glClearColor)(GLclampf, GLclampf, GLclampf, GLclampf);
static void  (WINAPI *p_glClear)(GLbitfield);
static void  (WINAPI *p_glReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
static void  (WINAPI *p_glFinish)(void);
static void  (WINAPI *p_glBegin)(GLenum);
static void  (WINAPI *p_glEnd)(void);
static void  (WINAPI *p_glColor3f)(GLfloat, GLfloat, GLfloat);
static void  (WINAPI *p_glVertex2f)(GLfloat, GLfloat);
static const GLubyte *(WINAPI *p_glGetString)(GLenum);

static LRESULT CALLBACK WndProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(w, m, wp, lp);
}

int main(int argc, char **argv)
{
    int spin_sec = (argc > 1 && strcmp(argv[1], "spin") == 0) ? (argc > 2 ? atoi(argv[2]) : 5) : 0;
    HMODULE gl = LoadLibraryA("opengl32.dll");
    if (!gl) { printf("gltest: LoadLibrary(opengl32.dll) failed (%lu)\n", GetLastError()); return 2; }
    printf("gltest: loaded opengl32.dll at %p\n", (void *)gl);

    p_wglCreateContext = (void *)GetProcAddress(gl, "wglCreateContext");
    p_wglDeleteContext = (void *)GetProcAddress(gl, "wglDeleteContext");
    p_wglMakeCurrent   = (void *)GetProcAddress(gl, "wglMakeCurrent");
    p_glGetString      = (void *)GetProcAddress(gl, "glGetString");
    p_glClearColor     = (void *)GetProcAddress(gl, "glClearColor");
    p_glClear          = (void *)GetProcAddress(gl, "glClear");
    p_glReadPixels     = (void *)GetProcAddress(gl, "glReadPixels");
    p_glFinish         = (void *)GetProcAddress(gl, "glFinish");
    p_glBegin          = (void *)GetProcAddress(gl, "glBegin");
    p_glEnd            = (void *)GetProcAddress(gl, "glEnd");
    p_glColor3f        = (void *)GetProcAddress(gl, "glColor3f");
    p_glVertex2f       = (void *)GetProcAddress(gl, "glVertex2f");
    if (!p_wglCreateContext || !p_wglMakeCurrent || !p_glGetString || !p_glClear || !p_glReadPixels) {
        printf("gltest: missing core WGL/GL exports\n");
        return 3;
    }

    WNDCLASSA wc = { 0 };
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "RuanZinkTestWnd";
    RegisterClassA(&wc);

    HWND hwnd = CreateWindowA(wc.lpszClassName, "ruan Zink GL Test",
                              WS_OVERLAPPEDWINDOW | (spin_sec > 0 ? WS_VISIBLE : 0),
                              60, 60, 320, 240, NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) { printf("gltest: CreateWindowA failed (%lu)\n", GetLastError()); return 4; }
    HDC dc = GetDC(hwnd);

    PIXELFORMATDESCRIPTOR pfd = { 0 };
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.iLayerType = PFD_MAIN_PLANE;
    int pf = ChoosePixelFormat(dc, &pfd);
    if (!pf || !SetPixelFormat(dc, pf, &pfd)) {
        printf("gltest: Choose/SetPixelFormat failed (%d, err %lu)\n", pf, GetLastError());
        return 5;
    }
    HGLRC rc = p_wglCreateContext(dc);
    if (!rc || !p_wglMakeCurrent(dc, rc)) {
        printf("gltest: wglCreateContext/MakeCurrent failed (rc=%p, err=%lu)\n", (void *)rc, GetLastError());
        return 6;
    }

    const GLubyte *ven = p_glGetString(GL_VENDOR);
    const GLubyte *ren = p_glGetString(GL_RENDERER);
    const GLubyte *ver = p_glGetString(GL_VERSION);
    printf("GL_VENDOR  : %s\n", ven ? (const char *)ven : "(null)");
    printf("GL_RENDERER: %s\n", ren ? (const char *)ren : "(null)");
    printf("GL_VERSION : %s\n", ver ? (const char *)ver : "(null)");

    p_glClearColor(0.125f, 0.25f, 0.50f, 1.0f);
    p_glClear(GL_COLOR_BUFFER_BIT);
    if (p_glBegin && p_glEnd && p_glColor3f && p_glVertex2f) {
        p_glBegin(GL_TRIANGLES);
        p_glColor3f(1.0f, 0.2f, 0.2f); p_glVertex2f(0.0f, 0.6f);
        p_glColor3f(0.2f, 1.0f, 0.2f); p_glVertex2f(-0.6f, -0.6f);
        p_glColor3f(0.2f, 0.4f, 1.0f); p_glVertex2f(0.6f, -0.6f);
        p_glEnd();
    }
    if (p_glFinish) p_glFinish();
    unsigned char px[4] = { 0 };
    p_glReadPixels(2, 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    SwapBuffers(dc);
    printf("readback corner(2,2) RGBA = %02x %02x %02x %02x (want ~20 40 80 ff)\n", px[0], px[1], px[2], px[3]);

    if (spin_sec > 0) {
        ULONGLONG end = GetTickCount64() + (ULONGLONG)spin_sec * 1000ull;
        MSG msg;
        while (GetTickCount64() < end) {
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg); DispatchMessageA(&msg);
            }
            p_glClear(GL_COLOR_BUFFER_BIT);
            p_glBegin(GL_TRIANGLES);
            p_glColor3f(1.0f, 0.3f, 0.2f); p_glVertex2f(0.0f, 0.65f);
            p_glColor3f(0.2f, 1.0f, 0.3f); p_glVertex2f(-0.65f, -0.65f);
            p_glColor3f(0.3f, 0.5f, 1.0f); p_glVertex2f(0.65f, -0.65f);
            p_glEnd();
            SwapBuffers(dc);
            Sleep(16);
        }
    }

    p_wglMakeCurrent(NULL, NULL);
    p_wglDeleteContext(rc);
    ReleaseDC(hwnd, dc);
    DestroyWindow(hwnd);
    int pass = (ren && strstr((const char *)ren, "zink") != NULL && px[2] >= 0x78 && px[2] <= 0x88 && px[0] >= 0x18 && px[0] <= 0x28);
    printf("RESULT: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
