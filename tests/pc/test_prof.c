/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * xr_prof.c: a thread that spends three quarters of its time in one function and a quarter in another is seen that way. */
#include "xr_prof.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sys/mman.h>
#include <unistd.h>

static volatile int stop;
static volatile unsigned long sink;
static double now(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
__attribute__((noinline)) static void much(unsigned long n) { for (unsigned long i = 0; i < n; i++) sink += i * 3; }
__attribute__((noinline)) static void little(unsigned long n) { for (unsigned long i = 0; i < n; i++) sink += i ^ 5; }
static double in_much, in_little;
static void *game(void *arg)
{
    (void)arg;
    while (!stop) {
        prof_here(PROF_WAIT);
        const double a = now();
        much(300000);
        const double b = now();
        little(100000);
        in_much += b - a, in_little += now() - b;
    }
    return NULL;
}
/* Wine's call frame on a Unix stack whose next page isn't there: found from below it, and never looked for past it. */
static int frames(void)
{
    const size_t page = (size_t)sysconf(_SC_PAGESIZE);
    char *m = mmap(NULL, page * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    mprotect(m + page * 2, page, PROT_NONE);
    uint64_t *top = (uint64_t *)(m + page * 2), *at = top - 40;
    const uint64_t base = 0x500000, limit = 0x400000, sp = (uint64_t)(uintptr_t)(top - 300);
    at[0] = 0x140001000, at[1] = 0x43, at[2] = 0x202, at[3] = 0x4ff000;
    const uint64_t f = (uint64_t)(uintptr_t)at;
    int bad = 0;
    if (prof_frame(sp, sp + 8 * 299, limit, base) != f) bad++, puts("FAIL the frame isn't found");
    if (prof_frame(f, f, limit, base) != f) bad++, puts("FAIL not found when it starts there");
    if (prof_frame(f + 8, f, limit, base) != 0) bad++, puts("FAIL looked for past the frame"); /* reads the missing page without the end */
    if (prof_frame((uint64_t)(uintptr_t)(top - 1), f, limit, base) != 0) bad++, puts("FAIL looked for at the stack's end");
    munmap(m, page * 3);
    return bad;
}

int main(void)
{
    size_t n = 0;
    const char *why = "";
    int bad = frames();
    if (prof_run(PROF_WAIT, 1000, 100, &n, &why)) bad++, puts("FAIL a thread nobody named was sampled");
    pthread_t t;
    pthread_create(&t, NULL, game, NULL);
    usleep(50000);
    if (prof_run(PROF_WAIT, 100000, 100, &n, &why)) bad++, puts("FAIL 100000 a second was taken");
    for (int round = 0; round < 2; round++) { /* twice: the handler goes in and out */
        prof_sample *s = NULL;
        for (int ms = 1500; ms <= 12000 && (!s || n < 300); ms *= 2) /* a PC with much else to do takes fewer: look for longer */
            free(s), s = prof_run(PROF_WAIT, 1000, ms, &n, &why);
        if (!s || n < 300) { printf("FAIL %zu samples (%s)\n", n, why); return 1; }
        const uint64_t mu = (uint64_t)(uintptr_t)much, li = (uint64_t)(uintptr_t)little;
        size_t m = 0, l = 0;
        for (size_t i = 0; i < n; i++) { /* the nearest function that starts before it */
            const uint64_t pc = s[i].pc, from_m = pc >= mu ? pc - mu : ~0ull, from_l = pc >= li ? pc - li : ~0ull;
            if ((from_m < from_l ? from_m : from_l) < 600)
                *(from_m < from_l ? &m : &l) += 1;
        }
        const double seen = 100.0 * (double)m / (double)(m + l ? m + l : 1), real = 100.0 * in_much / (in_much + in_little);
        printf("round %d: %zu samples, %.0f%% seen in the long one, %.0f%% real\n", round, n, seen, real);
        if (seen < real - 8 || seen > real + 8) bad++, puts("FAIL not where the time went");
        free(s);
    }
    stop = 1;
    pthread_join(t, NULL);
    puts(bad ? "prof: FAILED" : "prof: ok");
    return bad != 0;
}
