/*
 * Where a frame's time goes, in the log (xr_cost.h, xr_perf.c): PC games whose frame rate dips, with a log that didn't
 * say why. Crisis Zone VR 764 ("playable with dips"): "frame timing: 44.8 fps, per frame 22.3 ms: in xrWaitFrame 1.2 ...
 * app 7.3, xrEndFrame 2.9" leaves 10.9 ms out. VR Kanojo 763: "xrEndFrame 5.2" with "GPU wait 1.36 ms".
 *
 *   sums     frames made of 764's numbers through xr_cost.h alone: each part, its work, the slowest 1 in 20, a stop left out
 *   threads  a game that asks for its frames on another thread than it draws them (Unreal): both threads' work
 *   live     PS5XR's session and compositor, MoltenVK and the null PS VR2: a game busy between its frames, waiting in
 *            some, with a long one now and then. The lines in PS5XR's log have to say so.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define main layers_main
#include "test_layers.c"
#undef main

#include "xr_cost.h"
#include "xr_perf.h"
#include <unistd.h>

static uint64_t clk, cpu_of[3];
static void go(uint64_t us, int thread, double busy) { clk += us, cpu_of[thread] += (uint64_t)((double)us * busy); }
static bool point(fc_state *c, int p, int thread) { return fc_point(c, p, clk, cpu_of[thread], (uint64_t)thread); }
static bool near(float a, double b, double by) { return fabs((double)a - b) <= by; }

/* 764's frame: 10.9 ms between frames at work, held 1.2, its frame 7.3 of which 3 at work, xrEndFrame 2.9: 2.6 for the GPU */
static bool crisis(fc_state *c, uint64_t between)
{
    go(between, 1, 1.0);
    point(c, FC_WAIT_IN, 1), go(1200, 1, 0.0), point(c, FC_WAIT_OUT, 1);
    point(c, FC_BEGIN_IN, 1), fc_add(c, FC_HAND, 100), go(100, 1, 1.0), point(c, FC_BEGIN_OUT, 1);
    go(3000, 1, 1.0), go(4200, 1, 0.0);
    point(c, FC_END_IN, 1);
    fc_add(c, FC_HAND, 200), go(300, 1, 1.0);
    fc_add(c, FC_GPU, 2600), go(2600, 1, 0.0), c->behind = 1100;
    return point(c, FC_END_OUT, 1);
}

static void sums(void)
{
    fc_state c = {.at = malloc(FC_FRAMES * sizeof(fc_frame))};
    char text[640];
    float m[FP_N];
    clk = 1000000, cpu_of[1] = 5000;
    fc_clear(&c, clk);
    CHECK(!crisis(&c, 10900), "the first xrEndFrame only starts the count");
    for (int i = 0; i < 1000; i++)
        CHECK(crisis(&c, i % 20 == 19 ? 30900 : 10900), "frame %d counted", i);
    CHECK(!crisis(&c, 900000) && c.stops == 1 && near((float)c.longest_stop, 911400, 1), "a stop of 0.9 s is no slow frame (%u)", c.stops);
    CHECK(fc_means(&c, 0, m) == 1000, "1000 frames");
    CHECK(near(m[FP_WHOLE], 23.3, 0.01) && near(m[FP_BETWEEN], 11.9, 0.01) && near(m[FP_WORK_BETWEEN], 11.9, 0.01) &&
          near(m[FP_HELD], 1.2, 0.01) && near(m[FP_BEGIN], 0.1, 0.01) && near(m[FP_GAME], 7.2, 0.01) &&
          near(m[FP_WORK_GAME], 3.1, 0.01) && near(m[FP_END], 2.9, 0.01) && near(m[FP_WORK_END], 0.3, 0.01) &&
          near(m[FP_HAND], 0.2, 0.01) && near(m[FP_GPU], 2.6, 0.01) && near(m[FP_BEHIND], 1.1, 0.01),
          "the parts: whole %.2f between %.2f held %.2f begin %.2f game %.2f (%.2f) end %.2f (%.2f) hand %.2f gpu %.2f behind %.2f",
          m[0], m[1], m[2], m[3], m[4], m[FP_WORK_GAME], m[5], m[FP_WORK_END], m[6], m[7], m[8]);
    CHECK(near(m[FP_BETWEEN] + m[FP_HELD] + m[FP_BEGIN] + m[FP_GAME] + m[FP_END], (double)m[FP_WHOLE], 0.01), "nothing left out");
    const float slow = fc_slow(&c);
    CHECK(slow > 22300 && slow <= 42300, "the slowest 1 in 20 from %.0f us on", slow);
    CHECK(fc_means(&c, slow, m) == 50 && near(m[FP_WHOLE], 42.3, 0.01) && near(m[FP_BETWEEN], 30.9, 0.01),
          "the slowest: %.1f ms, %.1f between frames", m[FP_WHOLE], m[FP_BETWEEN]);
    fc_say(m, false, text, sizeof text);
    CHECK(strstr(text, "42.3 ms: the game between frames 30.9 (30.9 at work), held in xrWaitFrame 1.2") &&
          strstr(text, "the game's frame 7.2 (3.1 at work), xrEndFrame 2.9 (0.3 at work) (to the GPU 0.2, waiting for it 2.6, the GPU 1.1 behind with the game's)"), "%s", text);
    /* more frames than there is room for, and none at all */
    for (int i = 0; i < FC_FRAMES + 10; i++)
        crisis(&c, 1000);
    CHECK(c.n == FC_FRAMES, "%u frames kept", c.n);
    fc_clear(&c, clk);
    CHECK(fc_means(&c, 0, m) == 0 && fc_slow(&c) >= 0, "no frames");
    /* a system without a thread clock: the times are there, the work isn't claimed */
    clk += 1000, cpu_of[1] = 0;
    for (int i = 0; i < 30; i++) {
        const uint64_t none = 0;
        cpu_of[1] = none, clk += 5000, fc_point(&c, FC_WAIT_IN, clk, 0, 1), fc_point(&c, FC_WAIT_OUT, clk, 0, 1);
        fc_point(&c, FC_BEGIN_IN, clk, 0, 1), fc_point(&c, FC_BEGIN_OUT, clk, 0, 1), fc_point(&c, FC_END_IN, clk += 5000, 0, 1);
        fc_point(&c, FC_END_OUT, clk, 0, 1);
    }
    fc_means(&c, 0, m), fc_say(m, false, text, sizeof text);
    CHECK(near(m[FP_WHOLE], 10, 0.1) && !strstr(text, "at work"), "no thread clock: %s", text);
    free(c.at);
}

/* Unreal's way: thread 2 asks for the next frame while thread 1 still draws the one before */
static void threads(void)
{
    fc_state c = {.at = malloc(FC_FRAMES * sizeof(fc_frame))};
    char text[640];
    float m[FP_N];
    clk = 1000000, cpu_of[1] = cpu_of[2] = 5000;
    fc_clear(&c, clk);
    for (int i = 0; i < 100; i++) {
        point(&c, FC_WAIT_IN, 2), go(2000, 1, 1.0), point(&c, FC_WAIT_OUT, 2); /* held 2 of its 20 */
        cpu_of[2] += 15000;                                                 /* and at work for 15 */
        point(&c, FC_BEGIN_IN, 1), point(&c, FC_BEGIN_OUT, 1);
        go(12000, 1, 0.5);
        point(&c, FC_END_IN, 1), fc_add(&c, FC_HAND, 4000), go(5000, 1, 0.1);
        fc_add(&c, FC_GPU, 1000), go(1000, 1, 0.0), point(&c, FC_END_OUT, 1);
    }
    fc_means(&c, 0, m), fc_say(m, c.two > c.n / 2, text, sizeof text);
    CHECK(c.n == 99 && c.two == 99, "%u frames, %u of two threads", c.n, c.two);
    CHECK(near(m[FP_WHOLE], 20, 0.01) && near(m[FP_WORK_ASKS], 15, 0.01) && near(m[FP_WORK_DRAWS], 8.5, 0.01) &&
          near(m[FP_HELD], 2, 0.01) && near(m[FP_END], 6, 0.01) && near(m[FP_HAND], 4, 0.01),
          "asks %.2f draws %.2f held %.2f end %.2f", m[FP_WORK_ASKS], m[FP_WORK_DRAWS], m[FP_HELD], m[FP_END]);
    CHECK(strstr(text, "the thread that asks for frames 15.0 at work, 2.0 held in xrWaitFrame; the one that hands them in 8.5 at work"),
          "%s", text);
    free(c.at);
}

/* -- a session ----------------------------------------------------------------------------------------------------- */
static void work(unsigned us)
{
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    const uint64_t from = (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
    do
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    while ((uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u - from < us);
}

static void live_frame(unsigned between)
{
    work(between);
    XrFrameWaitInfo wi = {XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState st = {XR_TYPE_FRAME_STATE};
    XrFrameBeginInfo bi = {XR_TYPE_FRAME_BEGIN_INFO};
    XR(xrWaitFrame(ss, &wi, &st));
    XR(xrBeginFrame(ss, &bi));
    static int drawn; /* its three images once: on a busy Mac an upload alone takes 90 ms */
    if (drawn++ < 3) {
        const texture one = {{{40, 90, 200, 255}}, 0};
        draw(&proj, (texture[2]){one, one}, VK_FORMAT_R8G8B8A8_UNORM);
    } else {
        uint32_t idx;
        XrSwapchainImageWaitInfo ii = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        ii.timeout = XR_INFINITE_DURATION;
        XR(xrAcquireSwapchainImage(proj.h, NULL, &idx));
        XR(xrWaitSwapchainImage(proj.h, &ii));
        XR(xrReleaseSwapchainImage(proj.h, NULL));
    }
    usleep(4000);
    XrViewLocateInfo li = {XR_TYPE_VIEW_LOCATE_INFO};
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, li.displayTime = st.predictedDisplayTime, li.space = stage_space;
    XrViewState vs = {XR_TYPE_VIEW_STATE};
    XrView v[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
    uint32_t n;
    XR(xrLocateViews(ss, &li, &vs, 2, &n, v));
    XrCompositionLayerProjectionView view[2];
    XrCompositionLayerProjection layer = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer.space = stage_space, layer.viewCount = 2, layer.views = view;
    for (int e = 0; e < 2; e++) {
        view[e] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
        view[e].pose = v[e].pose, view[e].fov = v[e].fov, view[e].subImage = whole(&proj, (uint32_t)e);
    }
    const XrCompositionLayerBaseHeader *l[1] = {(void *)&layer};
    XrFrameEndInfo ei = {XR_TYPE_FRAME_END_INFO};
    ei.displayTime = st.predictedDisplayTime, ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = 1, ei.layers = l;
    XR(xrEndFrame(ss, &ei));
}

/* the log's last line that has `what`, and a number after some words of it (-1: no line, -2: not in it) */
static const char *line_of(const char *what)
{
    static char tail[65536];
    ps5xr_log_tail(tail, sizeof tail);
    char *at = NULL;
    for (char *p = tail; (p = strstr(p, what)); p++)
        at = p;
    if (at && strchr(at, '\n'))
        *strchr(at, '\n') = 0;
    return at;
}
static double said(const char *what, const char *words)
{
    const char *at = line_of(what);
    if (!at)
        return -1;
    at = strstr(at, words);
    return at ? atof(at + strlen(words)) : -2;
}

#define ALL "frame cost: 3 s"
#define SLOW "frame cost: the slowest"
static void live(void)
{
    cost_first_s = cost_every_s = 3;
    xr_init();
    proj = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, 64, 64, 2, 0);
    for (int i = 0; i < 250 && !line_of(SLOW); i++)
        live_frame(i % 12 == 11 ? 34000 : 9000);
    CHECK(line_of(ALL) && line_of(SLOW), "both lines are there");
    if (!line_of(ALL) || !line_of(SLOW))
        return;
    printf("live: %s\n", line_of(ALL));
    printf("live: %s\n", line_of(SLOW));
    const double each = said(ALL, "each "), between = said(ALL, "between frames "), worked = atof(strchr(strstr(line_of(ALL), "between frames "), '(') + 1);
    CHECK(each > 14 && each < 80, "a frame %.1f ms", each);
    CHECK(between > 10 && between < each, "between its frames %.1f ms", between); /* 11 of its own */
    CHECK(worked > 10 && worked < 12.5, "at work there %.1f ms", worked);
    CHECK(said(ALL, "the game's frame ") >= 4, "its own frame %.1f ms", said(ALL, "the game's frame "));
    CHECK(said(ALL, "xrEndFrame ") > 0 && said(ALL, "waiting for it ") >= 0 && said(ALL, "the GPU ") > -2, "xrEndFrame and the GPU");
    CHECK(said(ALL, "a second, ") > 0.2 && said(ALL, "a second, ") < 16, "%.1f cores", said(ALL, "a second, "));
    CHECK(said(SLOW, "each ") > each && said(SLOW, "between frames ") > 30, "the slowest: %.1f ms, %.1f between frames",
          said(SLOW, "each "), said(SLOW, "between frames "));
    /* the next only after as long again */
    static char first[1024];
    snprintf(first, sizeof first, "%s", line_of(ALL));
    for (int i = 0; i < 20; i++)
        live_frame(5000);
    CHECK(!strcmp(first, line_of(ALL)), "no other line right after it");
}

int main(void)
{
    sums();
    threads();
    vk_init();
    live();
    printf(failures ? "FRAME COST TEST FAIL (%d)\n" : "FRAME COST TEST PASS\n", failures);
    return failures != 0;
}
