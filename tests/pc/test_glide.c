/* A console run's head and hands on their way (pc/ps5xr/runtime/src/xr_glide.h): no step a tracker's jump is read
 * from, the speed is the path's own, and it ends exactly where it was sent. */
#include <stdio.h>
#include "xr_glide.h"
#include "xr_jump.h"

static int fails;
#define CHECK(what, ok) do { if (!(ok)) { printf("FAIL %s\n", what); fails++; } } while (0)
static float dist(const float *a, const float *b, int n) { float d = 0; for (int i = 0; i < n; i++) d += (a[i] - b[i]) * (a[i] - b[i]); return sqrtf(d); }

int main(void)
{
    const float a[3] = {0.1f, 0.65f, -0.2f}, b[3] = {0.6f, 1.6f, -0.9f};
    const float qa[4] = {0, 0, 0, 1}, qb[4] = {0, sinf(1.2f), 0, cosf(1.2f)}, qneg[4] = {0, -qb[1], 0, -qb[3]}; /* 137 degrees */
    xr_glide g;
    memset(&g, 0, sizeof g); /* as it is before the first pose */
    float p[3], q[4], lin[3], ang[3], pp[3], pq[4];
    xr_glide_to(&g, 1000000, a, qa, 0);
    xr_glide_at(&g, 1000000, p, q, lin, ang);
    CHECK("at once: there", dist(p, a, 3) < 1e-6f && dist(q, qa, 4) < 1e-6f);
    CHECK("at once: no speed", dist(lin, (float[3]){0}, 3) == 0 && dist(ang, (float[3]){0}, 3) == 0);
    /* a walk and a turn, seen at 60 Hz: xr_tracker_jumped never says so */
    xr_glide_to(&g, 1000000, b, qb, 1500);
    int jumps = 0;
    float worst = 0;
    memcpy(pp, p, 12), memcpy(pq, q, 16);
    for (uint64_t t = 1016667; t < 2600000; t += 16667) {
        xr_glide_at(&g, t, p, q, lin, ang);
        jumps += xr_tracker_jumped(pp, pq, p, q, 16667, NULL, NULL);
        /* the speed told is the path's: against 1 ms of it */
        float p2[3], q2[4];
        xr_glide_at(&g, t + 1000, p2, q2, NULL, NULL);
        for (int i = 0; i < 3; i++) p2[i] = (p2[i] - p[i]) / 0.001f;
        const float off = dist(p2, lin, 3);
        worst = off > worst ? off : worst;
        memcpy(pp, p, 12), memcpy(pq, q, 16);
    }
    CHECK("a walk is no jump", jumps == 0);
    CHECK("the speed is the path's own", worst < 0.02f);
    CHECK("arrived", dist(p, b, 3) < 1e-5f && dist(q, qb, 4) < 1e-3f);
    /* the same turn written with the other sign goes the short way too */
    xr_glide_to(&g, 3000000, a, qa, 0);
    xr_glide_to(&g, 3000000, a, qneg, 1000);
    xr_glide_at(&g, 3500000, p, q, NULL, ang);
    CHECK("half way: 69 degrees left", fabsf(fabsf(q[1]) - sinf(0.6f)) < 1e-3f && ang[1] > 0);
    /* a punch: 0.55 m in 120 ms peaks near 7 m/s; sent back half way it turns round where it is */
    const float out[3] = {0.1f, 0.65f, -0.75f};
    xr_glide_to(&g, 5000000, a, qa, 0);
    xr_glide_to(&g, 5000000, out, qa, 120);
    xr_glide_at(&g, 5060000, p, q, lin, NULL);
    CHECK("a punch has a punch's speed", lin[2] < -6.5f && lin[2] > -7.2f);
    xr_glide_to(&g, 5060000, a, qa, 200);
    xr_glide_at(&g, 5060000, pp, pq, NULL, NULL);
    CHECK("sent back from where it was", dist(p, pp, 3) < 1e-6f);
    printf("test_glide: %s\n", fails ? "FAIL" : "PASS");
    return fails != 0;
}
