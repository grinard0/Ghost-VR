/* SPDX-License-Identifier: MIT
 * The room a game may use: the largest rectangle around the stage's middle, along its x and z, that fits inside the
 * outline the player drew when the headset was set up. xrGetReferenceSpaceBoundsRect wants exactly that (centred on
 * the stage, along its axes), and the stage follows the player's recentre here, so the outline's own box would reach
 * past the wall on one side. Its own header so tests/pc/test_room.c checks it. */
#pragma once
#include <math.h>

/* The smallest side given: PS VR2's own area for playing seated or standing, 1 m each way around the player. Those two
 * styles have no outline to read, and a game told there is no area can stop right there: SteamVR always has one, so The
 * Thrill of the Fight asked again every frame for ever, never put the player in the corner or the ring's middle, and its
 * opponent, kept inside an area of 0 by 0 m, stood inside the player. With an outline it is for a player who recentres
 * beside it: that is where they stand, and the headset shows the edge by itself. */
#define XR_ROOM_LEAST 1.0f

/* sceVrTracker2GetPlayAreaBoundaryGeometry's answers while the tracker is still finding the room (its state is 0, 5 or 6;
 * no result yet). 0x8a740021 is the other one: this play style has no outline. */
#define XR_ROOM_NOT_YET(rc) ((unsigned)(rc) == 0x8a740020u || (unsigned)(rc) == 0x8a740009u)
#ifndef XR_ROOM_WAIT_US
#define XR_ROOM_WAIT_US 5000000u /* how long a game is told "not yet" from its first question on */
#endif

/* The middle is inside the outline (n corners, x and z of each). */
static inline int xr_room_inside(const float *xz, int n)
{
    int in = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        const float xi = xz[2 * i], zi = xz[2 * i + 1], xj = xz[2 * j], zj = xz[2 * j + 1];
        if ((zi > 0) != (zj > 0) && 0 < (xj - xi) * (0 - zi) / (zj - zi) + xi)
            in = !in;
    }
    return in;
}

/* How far a rectangle of half sizes a and b can grow before the edge from p to q enters it: the least
 * max(|x|/a, |z|/b) along the edge. That is convex and straight between its kinks, so it is least at one of them. */
static inline float xr_room_edge(const float *p, const float *q, float a, float b)
{
    const float x0 = p[0] / a, z0 = p[1] / b, dx = q[0] / a - x0, dz = q[1] / b - z0;
    const float num[6] = {0, 1, -x0, -z0, z0 - x0, -z0 - x0}, den[6] = {1, 1, dx, dz, dx - dz, dx + dz};
    float least = INFINITY;
    for (int i = 0; i < 6; i++) {
        if (fabsf(den[i]) < 1e-9f)
            continue;
        const float t = fminf(1, fmaxf(0, num[i] / den[i])), x = fabsf(x0 + dx * t), z = fabsf(z0 + dz * t);
        least = fminf(least, fmaxf(x, z));
    }
    return least;
}

static inline float xr_room_fit(const float *xz, int n, float a, float b)
{
    float k = INFINITY;
    for (int i = 0, j = n - 1; i < n; j = i++)
        k = fminf(k, xr_room_edge(xz + 2 * j, xz + 2 * i, a, b));
    return k;
}

/* The rectangle's width (x) and depth (z) in metres: 1, or 0 when there is no outline. */
static inline int xr_room_rect(const float *xz, int n, float *width, float *depth)
{
    *width = *depth = 0;
    if (n < 3)
        return 0;
    float best = 0, at = 0;
    if (xr_room_inside(xz, n))
        /* each shape from flat to tall, a degree at a time, then a twentieth of one around the best */
        for (int fine = 0; fine < 2; fine++) {
            const float from = fine ? at - 1 : 1, step = fine ? 0.05f : 1, mid = at;
            for (int i = 0; i <= (fine ? 40 : 88); i++) {
                const float deg = from + step * (float)i;
                if (deg < 1 || deg > 89 || (fine && deg == mid))
                    continue;
                const float a = cosf(deg * 0.017453293f), b = sinf(deg * 0.017453293f), k = xr_room_fit(xz, n, a, b);
                if (k * k * a * b > best)
                    best = k * k * a * b, at = deg, *width = 2 * k * a, *depth = 2 * k * b;
            }
        }
    *width = fmaxf(*width, XR_ROOM_LEAST);
    *depth = fmaxf(*depth, XR_ROOM_LEAST);
    return 1;
}
