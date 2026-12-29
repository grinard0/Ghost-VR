/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Asks a Mesa opengl32.dll for OpenGL ES contexts the way SDL2 does on Windows (SDL_windowsopengl.c): a first context
 * with wglCreateContext, made current, then wglCreateContextAttribsARB with major, minor and the ES profile bit.
 * Silent Hill 3 Quest VR (/gvr 738) asks for ES 3.2 like that and stopped at "Could not create GL context: ".
 *   gles.exe sdl <folder with opengl32.dll and libgallium_wgl.dll>
 *   gles.exe probe <a libgallium_wgl.dll>...
 * sdl:   SDL2's steps. One line per question: RESULT es<M>.<m> made=<0|1> error=<GetLastError, hex> version=<GL_VERSION>
 * probe: each copy of Mesa (under a name of its own, so all load in one process) asked through DrvGetProcAddress, which
 *        opengl32.dll's wglGetProcAddress calls. No pixel format and no first context, so no driver starts (the Mac's
 *        32-bit Wine stops in its Vulkan thunk when Mesa looks for one), and a reset strategy Mesa refuses with
 *        ERROR_INVALID_PARAMETER (57), which it checks right after the version table: 2095 says the table refused the
 *        version, 57 that it let it by. RESULT probe <n> es<M>.<m> made=<0|1> error=<hex>
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB 0x9126
#define WGL_CONTEXT_RESET_NOTIFICATION_STRATEGY_ARB 0x8256
#define WGL_CONTEXT_ES2_PROFILE_BIT_EXT 0x0004
#define GL_VERSION 0x1F02

typedef HGLRC(WINAPI *create_t)(HDC);
typedef BOOL(WINAPI *current_t)(HDC, HGLRC);
typedef BOOL(WINAPI *delete_t)(HGLRC);
typedef PROC(WINAPI *proc_t)(LPCSTR);
typedef int(WINAPI *choose_t)(HDC, const PIXELFORMATDESCRIPTOR *);
typedef BOOL(WINAPI *set_t)(HDC, int, const PIXELFORMATDESCRIPTOR *);
typedef const char *(WINAPI *string_t)(unsigned);
typedef HGLRC(WINAPI *attribs_t)(HDC, HGLRC, const int *);

static const int asked[][2] = {{3, 2}, {3, 1}};

static int probe(int count, char **paths) {
    for (int k = 0; k < count; k++) {
        HMODULE mesa = LoadLibraryA(paths[k]);
        proc_t proc = mesa ? (proc_t)GetProcAddress(mesa, "DrvGetProcAddress") : NULL;
        attribs_t attribs = proc ? (attribs_t)proc("wglCreateContextAttribsARB") : NULL;
        if (!attribs) { printf("RESULT probe %d no wglCreateContextAttribsARB (%lu)\n", k, GetLastError()); continue; }
        for (unsigned i = 0; i < sizeof asked / sizeof asked[0]; i++) {
            const int list[] = {WGL_CONTEXT_MAJOR_VERSION_ARB, asked[i][0], WGL_CONTEXT_MINOR_VERSION_ARB, asked[i][1],
                                WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_ES2_PROFILE_BIT_EXT,
                                WGL_CONTEXT_RESET_NOTIFICATION_STRATEGY_ARB, 0x1234, 0};
            SetLastError(0);
            HGLRC context = attribs(GetDC(NULL), NULL, list);
            printf("RESULT probe %d es%d.%d made=%d error=%lx\n", k, asked[i][0], asked[i][1], context != NULL, GetLastError());
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);   /* the lines out before a crash, too */
    if (!strcmp(argv[1], "probe")) return probe(argc - 2, argv + 2);
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\opengl32.dll", argv[2]);
    HMODULE gl = LoadLibraryExA(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!gl) { printf("RESULT load failed %lu\n", GetLastError()); return 1; }
    create_t create = (create_t)GetProcAddress(gl, "wglCreateContext");
    current_t current = (current_t)GetProcAddress(gl, "wglMakeCurrent");
    delete_t destroy = (delete_t)GetProcAddress(gl, "wglDeleteContext");
    proc_t proc = (proc_t)GetProcAddress(gl, "wglGetProcAddress");
    choose_t choose = (choose_t)GetProcAddress(gl, "wglChoosePixelFormat");
    set_t set = (set_t)GetProcAddress(gl, "wglSetPixelFormat");
    string_t string = (string_t)GetProcAddress(gl, "glGetString");
    if (!create || !current || !destroy || !proc || !choose || !set || !string) { printf("RESULT exports missing\n"); return 1; }

    WNDCLASSA wc = {CS_OWNDC, DefWindowProcA, 0, 0, GetModuleHandleA(NULL), 0, 0, 0, 0, "gles"};
    RegisterClassA(&wc);
    HWND window = CreateWindowA("gles", "gles", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, 0, 0, wc.hInstance, 0);
    HDC dc = window ? GetDC(window) : NULL;
    if (!dc) { printf("RESULT no window\n"); return 1; }
    PIXELFORMATDESCRIPTOR pfd = {sizeof pfd, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32};
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    const int format = choose(dc, &pfd);
    const BOOL formatted = format > 0 && set(dc, format, &pfd);
    HGLRC first = create(dc);
    const BOOL made_current = first && current(dc, first);
    printf("RESULT first format=%d set=%d context=%d current=%d\n", format, formatted, first != NULL, made_current);
    attribs_t attribs = (attribs_t)proc("wglCreateContextAttribsARB");
    if (!attribs) { printf("RESULT no wglCreateContextAttribsARB\n"); return 1; }
    for (unsigned i = 0; i < sizeof asked / sizeof asked[0]; i++) {
        const int list[] = {WGL_CONTEXT_MAJOR_VERSION_ARB, asked[i][0], WGL_CONTEXT_MINOR_VERSION_ARB, asked[i][1],
                            WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_ES2_PROFILE_BIT_EXT, 0};
        SetLastError(0);
        HGLRC context = attribs(dc, NULL, list);
        const DWORD error = GetLastError();
        const char *version = NULL;
        if (context && current(dc, context)) version = string(GL_VERSION);
        printf("RESULT es%d.%d made=%d error=%lx version=%s\n", asked[i][0], asked[i][1], context != NULL, error,
               version ? version : "-");
        if (context) { current(dc, first); destroy(context); }
    }
    fflush(stdout);
    if (first) { current(NULL, NULL); destroy(first); }
    ReleaseDC(window, dc);
    DestroyWindow(window);
    return 0;
}
