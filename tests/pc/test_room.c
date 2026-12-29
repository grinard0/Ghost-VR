/* The room told to games (pc/ps5xr/runtime/src/xr_room.h): the largest rectangle around the stage's middle inside the
 * outline the player drew. */
#include "xr_room.h"
#include <stdio.h>
#include <stdlib.h>

static int bad, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { bad++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static int near_(float a, float b, float e) { return fabsf(a - b) <= e; }

/* every point of the rectangle's rim is inside the outline (moved so that the point is the middle) */
static int fits(const float *xz, int n, float w, float d)
{
    static float m[512];
    for (int k = 0; k < 400; k++) {
        const float t = (float)(k % 100) / 100 * 2 - 1, s = 0.998f;
        const float x = (k / 100 == 0 ? t : k / 100 == 1 ? 1 : k / 100 == 2 ? -t : -1) * w / 2 * s;
        const float z = (k / 100 == 0 ? -1 : k / 100 == 1 ? t : k / 100 == 2 ? 1 : -t) * d / 2 * s;
        for (int i = 0; i < n; i++)
            m[2 * i] = xz[2 * i] - x, m[2 * i + 1] = xz[2 * i + 1] - z;
        if (!xr_room_inside(m, n))
            return 0;
    }
    return 1;
}

static int box(float *o, float w, float d, float cx, float cz, float deg)
{
    const float c = cosf(deg * 0.017453293f), s = sinf(deg * 0.017453293f);
    const float k[8] = {-w / 2, -d / 2, w / 2, -d / 2, w / 2, d / 2, -w / 2, d / 2};
    for (int i = 0; i < 4; i++)
        o[2 * i] = cx + k[2 * i] * c + k[2 * i + 1] * s, o[2 * i + 1] = cz + k[2 * i + 1] * c - k[2 * i] * s;
    return 4;
}

int main(void)
{
    float o[512], w, d;
    /* no outline: nothing told */
    CHECK(!xr_room_rect(o, 0, &w, &d) && w == 0 && d == 0, "empty");
    CHECK(!xr_room_rect(o, 2, &w, &d), "two corners");
    /* the player in the middle of a drawn box: the box, whichever way round it was drawn */
    int n = box(o, 2.6f, 2.0f, 0, 0, 0);
    CHECK(xr_room_rect(o, n, &w, &d) && near_(w, 2.6f, .02f) && near_(d, 2.0f, .02f), "box %.3f %.3f", w, d);
    for (int i = 0; i < 2; i++) { /* corners the other way round */
        const float x = o[2 * i], z = o[2 * i + 1];
        o[2 * i] = o[2 * (3 - i)], o[2 * i + 1] = o[2 * (3 - i) + 1], o[2 * (3 - i)] = x, o[2 * (3 - i) + 1] = z;
    }
    CHECK(xr_room_rect(o, n, &w, &d) && near_(w, 2.6f, .02f) && near_(d, 2.0f, .02f), "reversed %.3f %.3f", w, d);
    n = box(o, 2.0f, 1.5f, 0, 0, 0); /* what The Thrill of the Fight asks for, not a centimetre less than it shows */
    CHECK(xr_room_rect(o, n, &w, &d) && w > 1.99f && d > 1.49f && w < 2.001f && d < 1.501f, "2 x 1.5: %.4f %.4f", w, d);
    n = box(o, 2.0f, 6.0f, 0, 0, 0); /* a corridor */
    CHECK(xr_room_rect(o, n, &w, &d) && near_(w, 2, .02f) && near_(d, 6, .06f), "corridor %.3f %.3f", w, d);
    /* recentred half a metre to one side: that side is the nearer wall, and the rectangle ends there */
    n = box(o, 3, 2, 0.5f, 0, 0);
    CHECK(xr_room_rect(o, n, &w, &d) && near_(w, 2, .02f) && near_(d, 2, .02f), "aside %.3f %.3f", w, d);
    /* recentred facing a quarter turn: width and depth change places; 30 degrees: inside, never past the wall */
    n = box(o, 3, 2, 0, 0, 90);
    CHECK(xr_room_rect(o, n, &w, &d) && near_(w, 2, .02f) && near_(d, 3, .03f), "quarter turn %.3f %.3f", w, d);
    n = box(o, 3, 3, 0, 0, 30);
    CHECK(xr_room_rect(o, n, &w, &d) && fits(o, n, w, d) && w * d > 4.5f, "30 degrees %.3f %.3f", w, d);
    /* recentred at the wall or outside: the smallest standing area, never nothing */
    n = box(o, 3, 3, 1.4f, 0, 0);
    CHECK(xr_room_rect(o, n, &w, &d) && w == XR_ROOM_LEAST && d > 2.9f, "at the wall %.3f %.3f", w, d);
    n = box(o, 3, 3, 5, 0, 0);
    CHECK(xr_room_rect(o, n, &w, &d) && w == XR_ROOM_LEAST && d == XR_ROOM_LEAST, "outside %.3f %.3f", w, d);
    /* a circle (standing play): the square in it */
    for (int i = 0; i < 64; i++)
        o[2 * i] = cosf((float)i * 0.09817477f), o[2 * i + 1] = sinf((float)i * 0.09817477f);
    CHECK(xr_room_rect(o, 64, &w, &d) && near_(w * d, 2, .02f) && fits(o, 64, w, d), "circle %.3f %.3f", w, d);
    /* an L: the notch keeps the rectangle out of the wall it isn't in */
    const float l[] = {-1.5f, -1.5f, 1.5f, -1.5f, 1.5f, .6f, .7f, .6f, .7f, 1.5f, -1.5f, 1.5f};
    CHECK(xr_room_rect(l, 6, &w, &d) && fits(l, 6, w, d) && w * d > 3.5f, "L %.3f %.3f", w, d);
    /* drawn by hand: 200 rough outlines of up to 256 corners; always inside, and no smaller than a plain search finds */
    srand(7);
    for (int t = 0; t < 200; t++) {
        n = 5 + rand() % 252;
        for (int i = 0; i < n; i++) {
            const float a = 6.2831853f * (float)i / (float)n, r = 1.0f + 1.5f * (float)rand() / (float)RAND_MAX;
            o[2 * i] = r * cosf(a), o[2 * i + 1] = r * sinf(a);
        }
        const int ok = xr_room_rect(o, n, &w, &d);
        float best = 0;
        for (int i = 1; i < 90; i++) {
            const float a = cosf((float)i * 0.017453293f), b = sinf((float)i * 0.017453293f), k = xr_room_fit(o, n, a, b);
            best = fmaxf(best, 4 * k * k * a * b);
        }
        CHECK(ok && (w == XR_ROOM_LEAST || d == XR_ROOM_LEAST || fits(o, n, w, d)), "rough %d: %.3f x %.3f reaches out", t, w, d);
        CHECK(w * d >= best * 0.98f, "rough %d: %.3f of %.3f", t, w * d, best);
    }
    printf("room: %s (%d checks)\n", bad ? "FAILED" : "PASS", checks);
    return bad != 0;
}
