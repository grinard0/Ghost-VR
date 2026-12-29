// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/*
 * pe/memnote.h under the Mac's Wine (run_memnote.sh, 64- and 32-bit): what holds a game process's own memory (HL:A 744,
 * where PS5XR could only call Wine's 6.67 GB 'anon').
 *   census   a 300 MB private allocation is the largest and named read/write, 3000 small ones are counted, a 1 GB
 *            reservation is reserved and not committed, 2 MB of executable memory is executable, a 64 MB file mapped is
 *            named by its file; freeing the 300 MB takes it out again
 *   when     the steps (3 GB, 1 GB, 256 MB of the console's left), each once, a census on its own thread
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static CRITICAL_SECTION log_lock;
static char logged[16384];
static void memnote_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
#define memnote_log memnote_log
#include "memnote.h"

static void memnote_log(const char *format, ...)
{
    char line[600];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    EnterCriticalSection(&log_lock);
    printf("  | %s\n", line);
    fflush(stdout);
    if (strlen(logged) + strlen(line) + 2 < sizeof logged) strcat(strcat(logged, line), "\n");
    LeaveCriticalSection(&log_lock);
}

static int checks, failed;
#define CHECK(c, ...) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fflush(stdout); } } while (0)

static BOOL has(const char *text)
{
    BOOL r;
    EnterCriticalSection(&log_lock);
    r = strstr(logged, text) != NULL;
    LeaveCriticalSection(&log_lock);
    return r;
}
static BOOL wait_for(const char *text)
{
    int i;
    for (i = 0; i < 100 && !has(text); i++) Sleep(50);
    return has(text);
}

int main(void)
{
    struct memnote_sum s, after;
    char path[MAX_PATH], text[128];
    void *big, *reserve, *code, *view, *small[3000];
    HANDLE file, mapping;
    DWORD wrote;
    int i;
    InitializeCriticalSection(&log_lock);

    big = VirtualAlloc(NULL, 300u << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    reserve = VirtualAlloc(NULL, 1024u << 20, MEM_RESERVE, PAGE_NOACCESS);
    code = VirtualAlloc(NULL, 2u << 20, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    for (i = 0; i < 3000; i++) small[i] = VirtualAlloc(NULL, 64u << 10, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CHECK(big && code && small[2999], "allocations made (%p %p %p)", big, code, small[2999]);
    CHECK(reserve != NULL, "1 GB reserved");
    GetTempPathA(sizeof path, path);
    strcat(path, "memnote-test.bin");
    file = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
    SetFilePointer(file, 64 << 20, NULL, FILE_BEGIN);
    SetEndOfFile(file);
    WriteFile(file, "x", 1, &wrote, NULL);
    mapping = CreateFileMappingA(file, NULL, PAGE_READONLY, 0, 0, NULL);
    view = mapping ? MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 64u << 20) : NULL;
    CHECK(view != NULL, "a 64 MB view of a file (%p)", view);

    memnote_walk(&s, 5000);
    printf("walked %u regions in %lu ms\n", s.regions, (unsigned long)s.ms);
    CHECK(s.priv >= (300ull << 20) + 3000ull * (64u << 10), "private %llu MB, 300 MB + 3000 x 64 KB at least",
          (unsigned long long)(s.priv >> 20));
    CHECK(s.npriv >= 3002, "3002 private allocations at least (%u)", s.npriv);
    CHECK(s.top_priv[0].base == (ULONG_PTR)big && s.top_priv[0].bytes == (300ull << 20), "the largest private: the 300 MB one");
    CHECK(!strcmp(memnote_prot(s.top_priv[0].prot), "read/write"), "read/write (%s)", memnote_prot(s.top_priv[0].prot));
    CHECK(s.reserved >= (1024ull << 20), "reserved, not committed: 1 GB at least (%llu MB)", (unsigned long long)(s.reserved >> 20));
    CHECK(s.exec >= (2ull << 20), "executable private: 2 MB at least (%llu MB)", (unsigned long long)(s.exec >> 20));
    CHECK(s.mapped >= (64ull << 20), "files mapped: 64 MB at least (%llu MB)", (unsigned long long)(s.mapped >> 20));
    CHECK(s.image > 0 && s.nimage > 0, "modules counted (%llu MB in %u)", (unsigned long long)(s.image >> 20), s.nimage);
    CHECK(!s.stopped, "the walk wasn't stopped");

    memnote_tally("in the test");
    CHECK(has("memory of the game's process in the test: "), "the census line");
    CHECK(has("the largest private allocations: 300.0 MB at "), "the 300 MB allocation first");
    CHECK(has("memnote-test.bin 64.0 MB read-only"), "the file mapped by its name");

    VirtualFree(big, 0, MEM_RELEASE);
    memnote_walk(&after, 5000);
    CHECK(after.priv + (300ull << 20) <= s.priv + (8ull << 20) && after.top_priv[0].base != (ULONG_PTR)big,
          "freed: 300 MB less private (%llu MB, was %llu)", (unsigned long long)(after.priv >> 20), (unsigned long long)(s.priv >> 20));

    /* when */
    CHECK(memnote_step_at(~0ull) == 0 && memnote_step_at(0) == 0 && memnote_step_at(5000ull << 20) == 0, "not known or plenty: none");
    CHECK(memnote_step_at(3000ull << 20) == 1 && memnote_step_at(1000ull << 20) == 2 && memnote_step_at(100ull << 20) == 3,
          "under 3 GB, 1 GB, 256 MB: steps 1, 2, 3");
    CHECK(!memnote_poll(8000ull << 20), "8 GB left: no census");
    CHECK(memnote_poll(2048ull << 20), "2 GB left: a census");
    CHECK(wait_for("memory of the game's process with 2048 MB of the console's left"), "its line, from its thread");
    for (i = 0; i < 100 && memnote_busy; i++) Sleep(20);
    CHECK(!memnote_poll(2000ull << 20), "the same step again: none");
    CHECK(memnote_poll(100ull << 20), "100 MB left (past 1 GB and 256 MB at once): one census");
    CHECK(wait_for("with 100 MB of the console's left"), "its line");
    for (i = 0; i < 100 && memnote_busy; i++) Sleep(20);
    CHECK(!memnote_poll(50ull << 20), "past the last step: no more");
    snprintf(text, sizeof text, "with 2048 MB of the console's left");
    CHECK(strstr(logged, text) && !strstr(strstr(logged, text) + 1, text), "each step once");

    UnmapViewOfFile(view);
    CloseHandle(mapping);
    CloseHandle(file);
    DeleteFileA(path);
    printf("memnote (%d-bit): %d checks, %d failed\n", (int)sizeof(void *) * 8, checks, failed);
    return failed != 0;
}
