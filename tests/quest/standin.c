/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * A stand-in for venture-runtime.exe: it imports ghostvr_jitmap.dll (as venture_patch.py makes the real one do),
 * so the DLL patches this exe's imports, and writes its log the way Venture does (append: offset all ones) to the
 * file named by --log. Lines from 696's venture.log go in; tests/quest/run.sh reads what the DLL added after them.
 * Arguments: --game <install> --log <venture.log> --data <account data> */
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>

__declspec(dllimport) unsigned ghostvr_jitmap_sections(void);

static void put(HANDLE log, const char *text)
{
    OVERLAPPED end = { 0 };
    DWORD n;
    end.Offset = end.OffsetHigh = MAXDWORD;
    WriteFile(log, text, (DWORD)strlen(text), &n, &end);
}

static int arg(const WCHAR *name, WCHAR *out)
{
    const WCHAR *at = wcsstr(GetCommandLineW(), name);
    int n = 0;
    if (!at) return 0;
    for (at += lstrlenW(name); *at == L' '; at++) {}
    if (*at == L'"') for (at++; *at && *at != L'"' && n < 1023; at++) out[n++] = *at;
    else for (; *at && *at != L' ' && n < 1023; at++) out[n++] = *at;
    out[n] = 0;
    return n;
}

/* Venture's sampler (src/runtime/core/hot_spots.cpp run() and platform/win32/profile.cpp, 0.3.2.3 to 0.3.3), its numbers
 * kept: threads that took over 10 ms of a second are looked at every 10 ms, the four busiest of them, and a look counts
 * when the thread ran for half of the time since the last one. Three threads whose work is known: one always in
 * translated code, one always waiting, one half and half. */
static volatile LONG over;
static struct known { const char *name; HANDLE h; DWORD tid; ULONGLONG second, last, delta; unsigned looks, ran, targets; } known[3];
static HANDLE never, ready;
static int (*translated)(volatile LONG *);

static BOOL cpu_time(HANDLE h, ULONGLONG *ns)
{
    FILETIME a, b, k, u;
    if (!GetThreadTimes(h, &a, &b, &k, &u)) return FALSE;
    *ns = (((ULONGLONG)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((ULONGLONG)u.dwHighDateTime << 32 | u.dwLowDateTime)) * 100;
    return TRUE;
}

static DWORD WINAPI known_thread(LPVOID which)
{
    struct known *k = which;
    ULONGLONG ns;
    k->tid = GetCurrentThreadId();
    k->h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, k->tid);
    cpu_time(k->h, &ns);                           /* describe(): each thread asks for its own once */
    ReleaseSemaphore(ready, 1, NULL);
    if (k == &known[0]) translated(&over);
    else if (k == &known[1]) WaitForSingleObject(never, INFINITE);
    else while (!over) {
        LARGE_INTEGER hz, from, now;
        QueryPerformanceFrequency(&hz);
        QueryPerformanceCounter(&from);
        do QueryPerformanceCounter(&now); while ((now.QuadPart - from.QuadPart) * 1000 < hz.QuadPart * 20);
        Sleep(20);
    }
    return 0;
}

/* for ms: how many looks were made */
static unsigned sample_for(DWORD ms)
{
    ULONGLONG until = GetTickCount64() + ms, choose = 0, now;
    struct known *target[3];
    unsigned n = 0, looks = 0, i;
    while ((now = GetTickCount64()) < until) {
        if (now >= choose) {
            choose = now + 1000;
            for (n = i = 0; i < 3; i++) {
                ULONGLONG ns = 0;
                if (!cpu_time(known[i].h, &ns)) continue;
                known[i].delta = ns >= known[i].second && known[i].second ? ns - known[i].second : 0;
                known[i].second = ns;
                if (known[i].delta > 10000000) target[n++] = &known[i], known[i].targets++;
            }
        }
        for (i = 0; i < n; i++) {
            CONTEXT c;
            ULONGLONG ns = 0, ran;
            BOOL valid;
            c.ContextFlags = CONTEXT_CONTROL;
            if (SuspendThread(target[i]->h) == (DWORD)-1) continue;
            valid = GetThreadContext(target[i]->h, &c);
            ResumeThread(target[i]->h);
            cpu_time(target[i]->h, &ns);
            looks++;
            if (!valid) continue;
            ran = target[i]->last && ns >= target[i]->last ? ns - target[i]->last : 0;
            target[i]->last = ns;
            target[i]->looks++;
            if (ran * 2 >= 10000000) target[i]->ran++;
        }
        Sleep(10);
    }
    return looks;
}

static DWORD WINAPI slow_game(LPVOID log)
{
    static const BYTE loop[] = { 0x8b, 0x01, 0x85, 0xc0, 0x74, 0xfa, 0xc3 };   /* until (*rcx) {} */
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, 256 << 20, NULL);
    BYTE *code = section ? MapViewOfFile(section, FILE_MAP_ALL_ACCESS | FILE_MAP_EXECUTE, 0, 0, 0) : NULL;
    HANDLE threads[3];
    char line[400];
    unsigned i;

    if (!code || !VirtualAlloc(code, 4096, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) { printf("no code section\n"); return 1; }
    CopyMemory(code, loop, sizeof(loop));
    translated = (int (*)(volatile LONG *))(void *)code;
    never = CreateEventW(NULL, TRUE, FALSE, NULL);
    ready = CreateSemaphoreW(NULL, 0, 3, NULL);
    for (i = 0; i < 3; i++) threads[i] = CreateThread(NULL, 0, known_thread, &known[i], 0, NULL);
    for (i = 0; i < 3; i++) WaitForSingleObject(ready, INFINITE);
    snprintf(line, sizeof(line), "      6540.763%6lu I [xr] Frames submitted=5700 xrEndFrame_errors=0 submission_fps=89.61 "
             "runtime_period_hz=90.00 worst_frame_ms=23.4 long_frames=1 long_excess_ms=12\n", known[0].tid);
    put(log, line);
    printf("looks while the game holds its rate: %u\n", sample_for(2500));
    snprintf(line, sizeof(line), "      6477.557%6lu I [xr] Frames submitted=1800 xrEndFrame_errors=0 submission_fps=50.64 "
             "runtime_period_hz=90.00 worst_frame_ms=128.3 long_frames=150 long_excess_ms=2093\n", known[0].tid);
    put(log, line);
    printf("looks while it is slow: %u\n", sample_for(7200) > 0);
    for (i = 0; i < 3; i++)
        printf("thread %lu %s: chosen %u times, ran in %u%% of %u looks\n", known[i].tid,
               i == 0 ? "translated" : i == 1 ? "waiting" : "half", known[i].targets,
               known[i].looks ? known[i].ran * 100 / known[i].looks : 0, known[i].looks);
    printf("looks after the window: %u\n", sample_for(1500));
    InterlockedExchange(&over, 1);
    SetEvent(never);
    WaitForMultipleObjects(3, threads, TRUE, 5000);
    for (i = 0; i < 3; i++) CloseHandle(known[i].h);
    return 0;
}

int main(void)
{
    WCHAR path[1024], data[1024];
    char utf[2048], line[4096];
    static ULONG_PTR ws[1 << 20];
    HANDLE log, text = INVALID_HANDLE_VALUE;
    static char bytes_read[1000];
    HANDLE slow;

    if (!arg(L"--log", path) || !arg(L"--data", data)) return 2;
    /* Venture reads its switches from the process environment (common/environment.cpp capture), after the DLL loads */
    if (!GetEnvironmentVariableA("VENTURE_ISOLATED_GAME_CACHE", utf, sizeof utf)) lstrcpyA(utf, "none");
    printf("the cache switch: %s\n", utf);
    log = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, 0, NULL);
    if (log == INVALID_HANDLE_VALUE) return 3;
    put(log, "       165.579    36 I [launch] Process started\n");
    WideCharToMultiByte(CP_UTF8, 0, data, -1, utf, sizeof(utf), NULL, NULL);
    snprintf(line, sizeof(line), "       165.625    36 I [obb] Could not link %s/external/Android/obb\\com.test.game to the "
             "expansion files beside the install: General failure.\n", utf);
    put(log, line);
    slow = CreateThread(NULL, 0, slow_game, log, 0, NULL);
    printf("working set through the exe's import: %s\n",
           K32QueryWorkingSet(GetCurrentProcess(), ws, sizeof(ws)) ? "answered" : "failed");
    /* 718: the game's own text file open, read in part, then read on after the stall line (its pointer moves) */
    {
        static const WCHAR *const dirs[] = {L"\\external", L"\\external\\Android", L"\\external\\Android\\data",
            L"\\external\\Android\\data\\com.test.game", L"\\external\\Android\\data\\com.test.game\\files",
            L"\\external\\Android\\data\\com.test.game\\files\\gamedata",
            L"\\external\\Android\\data\\com.test.game\\files\\gamedata\\TEXT"};
        static char bytes[5000];
        WCHAR gxt[1024];
        DWORD n;
        for (unsigned i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
            wsprintfW(gxt, L"%s%s", data, dirs[i]);
            CreateDirectoryW(gxt, NULL);
        }
        lstrcatW(gxt, L"\\american.gxt");
        text = CreateFileW(gxt, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        WriteFile(text, bytes, sizeof(bytes), &n, NULL);
        CloseHandle(text);
        text = CreateFileW(gxt, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        ReadFile(text, bytes, 1000, &n, NULL);
    }
    put(log, "       216.101   204 W [startup-snapshot] No first frame; logging guest thread state\n");
    Sleep(3000);
    {
        DWORD n;
        ReadFile(text, bytes_read, 1000, &n, NULL);
    }
    Sleep(9500);
    CloseHandle(text);
    WaitForSingleObject(slow, 20000);
    CloseHandle(log);
    printf("sections %u\n", ghostvr_jitmap_sections());
    return 0;
}
