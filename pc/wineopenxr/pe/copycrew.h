/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Rows of a picture copied by a few threads at once: an OpenGL game's pictures go through the CPU (gl.h), 23.6 MB a frame
 * for two eyes of 1700x1734. Crisis Zone VR 764: the game's own log has "end 7.45 ms" for xrEndFrame, PS5XR's half of it
 * was 2.9, so 4.5 ms of every frame went by in here, copying on the game's thread, with 20 ms a frame to do and 16.7 to
 * do it in.
 *
 * The caller copies too and never waits for a helper that hasn't begun: a helper that gets no core costs nothing. */
#ifndef WINEOPENXR_COPYCREW_H
#define WINEOPENXR_COPYCREW_H
#include <stdint.h>
#include <string.h>
#include <windows.h>

enum { CREW_MOST = 3, CREW_ROWS = 64 };       /* helpers; rows taken at a time */
#define CREW_WORTH ((size_t)1 << 20)          /* bytes: below this a wake-up costs more than it saves */

static struct {
    CRITICAL_SECTION lock;                    /* one picture at a time */
    HANDLE go;                                /* a semaphore: one count for each helper wanted */
    LONG helpers;
    volatile LONG ready, open, inside;        /* 1: made; a picture is being copied; helpers that may look at it */
    volatile LONG next;                       /* the next row */
    LONG rows;
    uint8_t *to;
    const uint8_t *from;
    ptrdiff_t to_step, from_step;
    size_t row;
} crew;

static void crew_work(void)
{
    for (;;) {
        const LONG at = InterlockedExchangeAdd(&crew.next, CREW_ROWS), end = at + CREW_ROWS < crew.rows ? at + CREW_ROWS : crew.rows;
        if (at >= crew.rows)
            return;
        for (LONG y = at; y < end; y++)
            memcpy(crew.to + y * crew.to_step, crew.from + y * crew.from_step, crew.row);
    }
}

static DWORD WINAPI crew_helper(void *unused)
{
    (void)unused;
    while (WaitForSingleObject(crew.go, INFINITE) == WAIT_OBJECT_0) {
        /* counted first, then looked at: crew_copy closes the picture first and then looks at the count */
        InterlockedIncrement(&crew.inside);
        if (InterlockedCompareExchange(&crew.open, 0, 0))
            crew_work();
        InterlockedDecrement(&crew.inside);
    }
    return 0;
}

/* The helpers, once. They live as long as the process: the DLL is kept loaded for them. */
static void crew_start(void)
{
    HMODULE self;
    SYSTEM_INFO si;
    if (InterlockedCompareExchange(&crew.ready, 2, 0))
        return;
    InitializeCriticalSection(&crew.lock);
    GetSystemInfo(&si);
    const LONG want = si.dwNumberOfProcessors > CREW_MOST + 1 ? CREW_MOST : (LONG)si.dwNumberOfProcessors - 1;
    crew.go = CreateSemaphoreW(NULL, 0, 1 << 20, NULL);
    if (crew.go && want > 0 &&
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (const WCHAR *)&crew, &self))
        while (crew.helpers < want) {
            HANDLE t = CreateThread(NULL, 0, crew_helper, NULL, 0, NULL);
            if (!t)
                break;
            CloseHandle(t);
            crew.helpers++;
        }
    InterlockedExchange(&crew.ready, 1);
}

/* `rows` rows of `row` bytes; the steps may go backwards. Back: threads that could take part. */
static LONG crew_copy(uint8_t *to, ptrdiff_t to_step, const uint8_t *from, ptrdiff_t from_step, size_t row, LONG rows)
{
    if (InterlockedCompareExchange(&crew.ready, 0, 0) != 1 || !crew.helpers || (size_t)rows * row < CREW_WORTH) {
        for (LONG y = 0; y < rows; y++)
            memcpy(to + y * to_step, from + y * from_step, row);
        return 1;
    }
    EnterCriticalSection(&crew.lock);
    crew.to = to, crew.to_step = to_step, crew.from = from, crew.from_step = from_step, crew.row = row, crew.rows = rows;
    crew.next = 0;
    InterlockedExchange(&crew.open, 1);
    ReleaseSemaphore(crew.go, crew.helpers, NULL);
    crew_work();
    InterlockedExchange(&crew.open, 0);
    while (InterlockedCompareExchange(&crew.inside, 0, 0)) { /* those still at their last rows */
        for (int i = 0; i < 64; i++)
            YieldProcessor();
        SwitchToThread();
    }
    LeaveCriticalSection(&crew.lock);
    return crew.helpers + 1;
}
#endif
