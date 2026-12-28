/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * See xr_prof.h. The handler touches nothing but its own buffer: no TLS, no locks, no calls. */
#include "xr_prof.h"
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define PROF_SIGNAL SIGPROF      /* Wine and the driver use none of the timer signals */
#define UNIX_SCAN 700            /* how far up a Unix call's stack its way in is looked for, in words */

static struct {
    pthread_t thread;
    uint64_t base, limit;        /* its Windows stack, from the TEB */
    uint64_t frame;              /* Wine's call frame at the top of its Unix stack: nothing is read past it */
    volatile int known;
} who[PROF_THREADS];

static struct {
    prof_sample *at;
    size_t cap;
    volatile size_t n;
    volatile int on, tick;
    uint64_t base, limit, frame;
} P;

/* Where Wine's call frame lies: rip, cs, flags, rsp of the Windows side. It is looked for from sp up to `last` (0: none).
 * The scan had no end before: RE7's drawing thread was hit near the top of its Unix stack and the next page isn't there
 * (12-28, the game closed). */
__attribute__((no_stack_protector)) uint64_t prof_frame(uint64_t sp, uint64_t last, uint64_t limit, uint64_t base)
{
    sp &= ~7ull;
    for (unsigned k = 0; k < UNIX_SCAN && sp + 8 * k <= last; k++) {
        const uint64_t *w = (const uint64_t *)sp + k;
        if ((w[1] & 0xffff) == 0x43 && w[3] >= limit && w[3] < base && w[0] > 0x10000)
            return sp + 8 * k;
    }
    return 0;
}

void prof_here(int which)
{
    if (which < 0 || which >= PROF_THREADS)
        return;
    const pthread_t me = pthread_self();
    if (who[which].known && pthread_equal(who[which].thread, me))
        return;
    who[which].known = 0;
    who[which].base = who[which].limit = who[which].frame = 0;
#if defined(__x86_64__) && defined(PS5XR_HOSTED) && !defined(__APPLE__)
    uint64_t teb = 0; /* Wine's: %gs:0x30 is the TEB itself, 8 the stack's end, 0x10 its start */
    __asm__ volatile("movq %%gs:0x30, %0" : "=r"(teb));
    if (teb) {
        who[which].base = ((const uint64_t *)teb)[1];
        who[which].limit = ((const uint64_t *)teb)[2];
        /* this is inside a Unix call of that thread, so its frame is there */
        const uint64_t sp = (uint64_t)__builtin_frame_address(0);
        who[which].frame = prof_frame(sp, sp + 8 * UNIX_SCAN, who[which].limit, who[which].base);
    }
#endif
    who[which].thread = me;
    __sync_synchronize();
    who[which].known = 1;
}

static uint64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

__attribute__((no_stack_protector)) static void on_signal(int sig, siginfo_t *info, void *context)
{
    (void)sig, (void)info;
    const size_t i = P.n;
    if (!P.on || i >= P.cap)
        return;
    prof_sample *s = &P.at[i];
#if defined(__APPLE__)
    const ucontext_t *u = context;
# if defined(__arm64__)
    s->pc = (uint64_t)__darwin_arm_thread_state64_get_pc(u->uc_mcontext->__ss);
    s->sp = (uint64_t)__darwin_arm_thread_state64_get_sp(u->uc_mcontext->__ss);
# else
    s->pc = u->uc_mcontext->__ss.__rip, s->sp = u->uc_mcontext->__ss.__rsp;
# endif
#else
    const uint64_t *mc = (const uint64_t *)((const char *)context + 64); /* FreeBSD's mcontext_t, at 64 on the PS5 */
    s->pc = mc[20], s->sp = mc[23], s->rax = mc[7];
#endif
    uint64_t from = s->sp;
    s->call_pc = s->call_sp = 0;
    if (P.base && !(s->sp >= P.limit && s->sp < P.base)) { /* on the Unix side: Wine's call frame has rip, cs, flags, rsp */
        const uint64_t at = P.frame ? prof_frame(s->sp, P.frame, P.limit, P.base) : 0;
        from = 0;
        if (at)
            s->call_pc = ((const uint64_t *)at)[0], s->call_sp = from = ((const uint64_t *)at)[3];
    }
    const uint64_t end = P.base ? P.base : 0;
    for (unsigned k = 0; k < PROF_STACK; k++)
        s->stack[k] = from && end && from + 8 * k + 8 <= end ? ((const uint64_t *)(from & ~7ull))[k] : 0;
    __sync_synchronize();
    P.n = i + 1;
}

static void on_probe(int sig) { (void)sig; P.tick = 1; }

prof_sample *prof_run(int which, unsigned hz, unsigned ms, size_t *n, const char **why)
{
    struct sigaction sa, old;
    *n = 0, *why = "";
    if (which < 0 || which >= PROF_THREADS || !who[which].known) { *why = "no such thread yet"; return NULL; }
    if (hz < 1 || hz > 4000 || !ms || ms > 60000) { *why = "1 to 4000 a second, up to 60000 ms"; return NULL; }
    /* First to this thread: the signal's default ends the process, so nothing goes to the game's before one came through. */
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_probe;
    sa.sa_flags = SA_RESTART;
    sigemptyset(&sa.sa_mask);
    P.tick = 0;
    if (sigaction(PROF_SIGNAL, &sa, &old) != 0) { *why = "sigaction failed"; return NULL; }
    sigset_t only;
    sigemptyset(&only), sigaddset(&only, PROF_SIGNAL);
    pthread_sigmask(SIG_UNBLOCK, &only, NULL);
    pthread_kill(pthread_self(), PROF_SIGNAL);
    for (int i = 0; i < 100 && !P.tick; i++)
        usleep(1000);
    if (!P.tick) { sigaction(PROF_SIGNAL, &old, NULL); *why = "the signal doesn't arrive"; return NULL; }
    P.cap = (size_t)hz * ms / 1000 + 16;
    P.at = calloc(P.cap, sizeof *P.at);
    if (!P.at) { sigaction(PROF_SIGNAL, &old, NULL); *why = "no memory"; return NULL; }
    P.n = 0, P.base = who[which].base, P.limit = who[which].limit, P.frame = who[which].frame;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK;
    sigfillset(&sa.sa_mask);
    sigaction(PROF_SIGNAL, &sa, NULL);
    __sync_synchronize();
    P.on = 1;
    const uint64_t start = now_us(), step = 1000000u / hz;
    for (uint64_t next = start; next < start + (uint64_t)ms * 1000u && P.n < P.cap - 8; ) {
        const size_t had = P.n;
        const uint64_t sent = now_us();
        if (pthread_kill(who[which].thread, PROF_SIGNAL) != 0) { *why = "the thread is gone"; break; }
        while (P.n == had && now_us() - sent < 20000)
            usleep(50);
        if (P.n > had)
            P.at[had].t_us = sent - start;
        /* not a fixed beat: a game's frame has one too, and the two would keep step */
        next += step / 2 + (uint64_t)(rand() % (int)(step ? step : 1));
        const uint64_t now = now_us();
        if (next > now)
            usleep((unsigned)(next - now));
        else
            next = now;
    }
    P.on = 0;
    usleep(20000);
    /* SIG_IGN stays: one that is still on its way must not end the process */
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = SIG_IGN;
    sigaction(PROF_SIGNAL, &sa, NULL);
    *n = P.n;
    prof_sample *out = P.at;
    P.at = NULL, P.cap = 0;
    return out;
}
