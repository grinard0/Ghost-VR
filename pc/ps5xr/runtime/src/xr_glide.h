/* A console run's head or hand on its way from one place to another (xr_debug.c `stand`, `pose ... <travel>`): a start
 * and a stop as a person's, with the speed it has on the way. A place set at once is a jump: the head's reads as the
 * tracker relocalising (xr_jump.h) and a punch thrown that way has no speed (The Thrill of the Fight). Its own header
 * so tests/pc/test_glide.c checks it. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    float p0[3], q0[4], p1[3], q1[4];
    uint64_t t0, t1; /* t1 <= t0: there already */
} xr_glide;

static inline void xr_glide_at(const xr_glide *g, uint64_t now, float p[3], float q[4], float lin[3], float ang[3])
{
    float s = 1, ds = 0;
    if (g->t1 > g->t0 && now < g->t1) {
        const float T = (float)(g->t1 - g->t0) / 1e6f, x = now > g->t0 ? (float)(now - g->t0) / 1e6f / T : 0;
        s = x * x * (3 - 2 * x), ds = 6 * x * (1 - x) / T;
    }
    for (int i = 0; i < 3; i++) {
        p[i] = g->p0[i] + (g->p1[i] - g->p0[i]) * s;
        if (lin)
            lin[i] = (g->p1[i] - g->p0[i]) * ds;
    }
    /* the turn from q0 to q1, the short way round: d = q1 * conj(q0) */
    const float *a = g->q0, *b = g->q1;
    float d[4] = {-b[3] * a[0] + b[0] * a[3] - b[1] * a[2] + b[2] * a[1], -b[3] * a[1] + b[0] * a[2] + b[1] * a[3] - b[2] * a[0],
                  -b[3] * a[2] - b[0] * a[1] + b[1] * a[0] + b[2] * a[3], b[3] * a[3] + b[0] * a[0] + b[1] * a[1] + b[2] * a[2]};
    if (d[3] < 0)
        for (int i = 0; i < 4; i++)
            d[i] = -d[i];
    const float n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), angle = 2 * atan2f(n, d[3]);
    const float axis[3] = {n > 1e-6f ? d[0] / n : 0, n > 1e-6f ? d[1] / n : 1, n > 1e-6f ? d[2] / n : 0};
    const float h = angle * s / 2, sh = sinf(h), r[4] = {axis[0] * sh, axis[1] * sh, axis[2] * sh, cosf(h)};
    q[0] = r[3] * a[0] + r[0] * a[3] + r[1] * a[2] - r[2] * a[1];
    q[1] = r[3] * a[1] - r[0] * a[2] + r[1] * a[3] + r[2] * a[0];
    q[2] = r[3] * a[2] + r[0] * a[1] - r[1] * a[0] + r[2] * a[3];
    q[3] = r[3] * a[3] - r[0] * a[0] - r[1] * a[1] - r[2] * a[2];
    if (ang)
        for (int i = 0; i < 3; i++)
            ang[i] = axis[i] * angle * ds;
}

/* on to a new place from wherever it is now, over ms */
static inline void xr_glide_to(xr_glide *g, uint64_t now, const float p[3], const float q[4], uint32_t ms)
{
    float p0[3], q0[4];
    if (ms)
        xr_glide_at(g, now, p0, q0, NULL, NULL);
    else
        memcpy(p0, p, sizeof p0), memcpy(q0, q, sizeof q0);
    memcpy(g->p0, p0, sizeof p0), memcpy(g->q0, q0, sizeof q0);
    memcpy(g->p1, p, sizeof g->p1), memcpy(g->q1, q, sizeof g->q1);
    g->t0 = now, g->t1 = now + (uint64_t)ms * 1000;
}
