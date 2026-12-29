/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Where a frame's time goes, for the log. The lines there were gave averages of xrWaitFrame, xrWaitFrame to xrEndFrame
 * and xrEndFrame. A game that dips wasn't explained by them (12-27): Crisis Zone VR 764 had 24.2 ms a frame and 12.7 of
 * them in none of the three, VR Kanojo 763 10.5 of 40.2, Turok 2 761 24.2 of 40.9; and of VR Kanojo's 6.1 ms in
 * xrEndFrame the wait for the GPU was 1.9, Into the Radius 2 765's 3.9 of 17.0. So every frame is taken apart here: each
 * part's time, how much of it the thread was at work (its processor time) and not waiting, and the slowest 1 in 20 beside
 * all of them.
 *
 * Plain numbers in, text out; xr_perf.c has the clocks. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FC_WAIT_IN, FC_WAIT_OUT, FC_BEGIN_IN, FC_BEGIN_OUT, FC_END_IN, FC_END_OUT, FC_POINTS }; /* the calls, in and out */
enum { FC_HAND, FC_GPU, FC_ADDS };   /* inside them: handing work to the GPU (vkQueueSubmit), waiting until it is done */
enum {
    FP_WHOLE,    /* xrEndFrame's end to the next one's */
    FP_BETWEEN,  /* xrEndFrame's end to xrWaitFrame: the game between its frames */
    FP_HELD,     /* in xrWaitFrame: held for the headset */
    FP_BEGIN,    /* in xrBeginFrame */
    FP_GAME,     /* xrWaitFrame's end to xrEndFrame, xrBeginFrame left out: the game's frame */
    FP_END,      /* in xrEndFrame ... */
    FP_HAND,     /* ... of it handing work to the GPU ... */
    FP_GPU,      /* ... and waiting for it */
    FP_BEHIND,   /* how long the GPU was still at the game's own work then; < 0: not known */
    FP_WORK_BETWEEN, FP_WORK_GAME, FP_WORK_END, /* the thread's processor time in those */
    FP_WORK_ASKS, FP_WORK_DRAWS, /* two threads: each one's in a whole frame of its own */
    FP_N
};

#define FC_FRAMES 8192          /* a minute at 120 and some */
#define FC_STOP_US 250000       /* longer than this isn't a slow frame: loading, or a pause */
#define FC_BUCKETS 1000         /* of FC_STOP_US / FC_BUCKETS us, to find the slowest 1 in 20 */

typedef struct { float us[FP_N]; } fc_frame;

typedef struct {
    fc_frame *at;
    uint32_t n, stops, two;     /* frames; stops; frames whose xrWaitFrame came from another thread */
    uint64_t longest_stop, from;
    uint64_t t[FC_POINTS], cpu[FC_POINTS], who[FC_POINTS]; /* each call's last time, its thread's clock, its thread */
    uint64_t end_was, asks_was, asks_who, draws_was, draws_who;
    float asks;                 /* the asking thread's work in its last frame */
    float held, add[FC_ADDS], behind; /* us; behind < 0: not known */
    bool begun, waited;
} fc_state;

static inline void fc_clear(fc_state *c, uint64_t now)
{
    c->n = c->stops = c->two = 0;
    c->longest_stop = 0;
    c->from = now;
}

static inline void fc_add(fc_state *c, int what, uint64_t us) { c->add[what] += (float)us; }

/* A call's start or end: the time, its thread's processor time (0: not known) and the thread. Back: true when a frame is
 * complete with it. */
static inline bool fc_point(fc_state *c, int p, uint64_t now, uint64_t cpu, uint64_t who)
{
    c->t[p] = now, c->cpu[p] = cpu, c->who[p] = who;
    if (p == FC_WAIT_IN) {
        c->asks = c->asks_who == who && cpu && cpu >= c->asks_was ? (float)(cpu - c->asks_was) : -1.0f;
        c->asks_was = cpu, c->asks_who = who;
        return false;
    }
    if (p == FC_WAIT_OUT) {
        c->held = now > c->t[FC_WAIT_IN] ? (float)(now - c->t[FC_WAIT_IN]) : 0.0f; /* the next one may be asked for already */
        c->waited = true;
        return false;
    }
    if (p == FC_BEGIN_OUT)
        c->begun = true;
    if (p == FC_END_IN)
        c->add[FC_HAND] = c->add[FC_GPU] = 0.0f, c->behind = -1.0f;
    if (p != FC_END_OUT)
        return false;
    const uint64_t was = c->end_was, draws_was = c->draws_was;
    const bool same = c->draws_who == who && cpu && cpu >= draws_was, waited = c->waited, begun = c->begun, two = c->who[FC_WAIT_IN] != who;
    c->end_was = now, c->draws_was = cpu, c->draws_who = who;
    c->waited = c->begun = false;
    if (!was || !(waited || two) || !begun || now <= was)
        return false;
    if (now - was > FC_STOP_US) {
        c->stops++;
        if (now - was > c->longest_stop)
            c->longest_stop = now - was;
        return false;
    }
    if (!c->at || c->n >= FC_FRAMES)
        return false;
    float *const f = c->at[c->n++].us;
    const uint64_t *const t = c->t, *const w = c->cpu;
#define FC_SPAN(a, b) ((b) > (a) ? (float)((b) - (a)) : 0.0f)
    f[FP_WHOLE] = (float)(now - was);
    f[FP_BETWEEN] = FC_SPAN(was, t[FC_WAIT_IN]);
    f[FP_HELD] = c->held;
    f[FP_BEGIN] = FC_SPAN(t[FC_BEGIN_IN], t[FC_BEGIN_OUT]);
    f[FP_GAME] = FC_SPAN(t[FC_WAIT_OUT], t[FC_END_IN]) - f[FP_BEGIN];
    f[FP_END] = FC_SPAN(t[FC_END_IN], now);
    f[FP_HAND] = c->add[FC_HAND];
    f[FP_GPU] = c->add[FC_GPU];
    f[FP_BEHIND] = c->behind;
    f[FP_WORK_BETWEEN] = !two && same ? FC_SPAN(draws_was, w[FC_WAIT_IN]) : -1.0f;
    f[FP_WORK_GAME] = !two && same ? FC_SPAN(w[FC_WAIT_OUT], w[FC_END_IN]) : -1.0f;
    f[FP_WORK_END] = same && c->who[FC_END_IN] == who ? FC_SPAN(w[FC_END_IN], cpu) : -1.0f;
#undef FC_SPAN
    f[FP_WORK_ASKS] = two ? c->asks : -1.0f;
    f[FP_WORK_DRAWS] = two && same ? (float)(cpu - draws_was) : -1.0f;
    if (f[FP_GAME] < 0.0f)
        f[FP_GAME] = 0.0f;
    c->two += two;
    return true;
}

/* each part's mean over the frames of at least `least` us, in ms; back: how many those are */
static inline uint32_t fc_means(const fc_state *c, float least, float out[FP_N])
{
    double sum[FP_N] = {0};
    uint32_t have[FP_N] = {0}, n = 0;
    for (uint32_t i = 0; i < c->n; i++) {
        const float *const f = c->at[i].us;
        if (f[FP_WHOLE] < least)
            continue;
        n++;
        for (int p = 0; p < FP_N; p++)
            if (f[p] >= 0.0f)
                sum[p] += (double)f[p], have[p]++;
    }
    for (int p = 0; p < FP_N; p++)
        out[p] = have[p] ? (float)(sum[p] / have[p] / 1000.0) : -1.0f;
    return n;
}

/* the length the slowest 1 in 20 reach (us) */
static inline float fc_slow(const fc_state *c)
{
    static const float step = (float)FC_STOP_US / FC_BUCKETS;
    uint32_t in[FC_BUCKETS + 1] = {0}, left = c->n / 20;
    for (uint32_t i = 0; i < c->n; i++) {
        const int b = (int)(c->at[i].us[FP_WHOLE] / step);
        in[b < 0 ? 0 : b > FC_BUCKETS ? FC_BUCKETS : b]++;
    }
    int b = FC_BUCKETS;
    for (left = left ? left : 1; b > 0 && in[b] < left; b--)
        left -= in[b];
    return (float)b * step;
}

static inline int fc_work(char *out, size_t cap, float ms) /* " (3.1 at work)" */
{
    if (cap)
        out[0] = 0;
    return ms >= 0.0f ? snprintf(out, cap, " (%.1f at work)", (double)ms) : 0;
}

/* One set of frames in words. */
static inline void fc_say(const float m[FP_N], bool two, char *out, size_t cap)
{
    char a[24], b[24], e[24], gpu[64] = "";
    fc_work(a, sizeof a, m[FP_WORK_BETWEEN]), fc_work(b, sizeof b, m[FP_WORK_GAME]), fc_work(e, sizeof e, m[FP_WORK_END]);
    if (m[FP_BEHIND] >= 0.0f)
        snprintf(gpu, sizeof gpu, ", the GPU %.1f behind with the game's", (double)m[FP_BEHIND]);
    if (two)
        snprintf(out, cap,
                 "%.1f ms: the thread that asks for frames %.1f at work, %.1f held in xrWaitFrame; the one that hands them in "
                 "%.1f at work, xrEndFrame %.1f%s of it (to the GPU %.1f, waiting for it %.1f%s)",
                 (double)m[FP_WHOLE], (double)m[FP_WORK_ASKS], (double)m[FP_HELD], (double)m[FP_WORK_DRAWS],
                 (double)m[FP_END], e, (double)m[FP_HAND], (double)m[FP_GPU], gpu);
    else
        snprintf(out, cap,
                 "%.1f ms: the game between frames %.1f%s, held in xrWaitFrame %.1f, xrBeginFrame %.1f, the game's frame "
                 "%.1f%s, xrEndFrame %.1f%s (to the GPU %.1f, waiting for it %.1f%s)",
                 (double)m[FP_WHOLE], (double)m[FP_BETWEEN], a, (double)m[FP_HELD], (double)m[FP_BEGIN], (double)m[FP_GAME],
                 b, (double)m[FP_END], e, (double)m[FP_HAND], (double)m[FP_GPU], gpu);
}
