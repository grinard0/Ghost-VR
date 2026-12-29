/*
 * A game that asks for its next frames while it still draws one (Into the Radius 2 765, Unreal 5.5: "flickering and
 * picture in vr is upside down"), on the Mac: PS5XR's session, compositor and psvr2.c as they ship, MoltenVK for the
 * GPU, and a stand-in Hmd2 that answers as the console's did in 765's log. A frame number is taken once: a second
 * picture for it gets 0x8a720019 (one never begun 0x8a720017), and its flip 0x8a720018.
 *
 * 765 (session.log:908-964, 2916-3309): frame 5 was asked for while frame 3 was still being drawn; PS5XR took 3 for
 * abandoned and gave Hmd2 the last picture for it, so the real one was refused ("frame 3 setparam 0x8a720019"). In the
 * game itself: "handed 624 again 312 err 312", every real picture refused, an old one shown from an old head pose. Then
 * the tracker found its place again ("the tracker jumped 1.29 m, cos 0.303": 145 degrees round), and that pose was
 * nearly behind the player for the rest of the run.
 *
 *   unreal   two threads, as Unreal's: one waits for frames, one begins, draws and ends them, after a start in step. The
 *            player looks around, and half way the tracker turns by 765's 145 degrees. Every picture has to reach the
 *            headset, with the head pose it was drawn for.
 *   twice    one thread that waits twice for each frame it draws: never held (nobody else could begin the frame)
 *   late     a game that begins a frame far too late: the wait gives in, and the next repeat shows the newest picture
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <pthread.h>
#include <unistd.h>

/* the console around psvr2.c */
#define main tell_main
#define sceKernelDlsym tell_dlsym
#define sceVideoOutSubmitFlip tell_flip
#define sceVideoOutGetVblankStatus tell_vblank
#define sceKernelUsleep tell_usleep
#include "test_psvr2_tell.c"
#undef main
#undef sceKernelDlsym
#undef sceVideoOutSubmitFlip
#undef sceVideoOutGetVblankStatus
#undef sceKernelUsleep

/* the game's Vulkan and OpenXR half */
#define main layers_main
#include "test_layers.c"
#undef main

null_hmd g_null;
null_dmem g_null_dmem;
void debug_start(void) {}
void debug_stop(void) {}
struct ps5xr_session *debug_session(void) { return 0; }
void debug_set_session(struct ps5xr_session *s) { (void)s; }

static uint64_t now_us(void) { return sceKernelGetProcessTime(); }
int sceKernelUsleep(unsigned us) { usleep(us); return 0; }
int sceVideoOutGetVblankStatus(int h, uint64_t *st)
{
    static uint64_t t0;
    if (!t0)
        t0 = now_us() - 8333;
    (void)h;
    st[0] = (now_us() - t0) / 8333, st[1] = t0 + st[0] * 8333;
    return 0;
}

/* the player looks around, 20 degrees a second; the tracker's own frame turns by 765's angle at jump_at */
static uint64_t jump_at = UINT64_MAX;
static void head_at(uint64_t at, float q[4])
{
    static uint64_t t0;
    if (!t0)
        t0 = at;
    const double yaw = (double)(int64_t)(at - t0) * 1e-6 * 0.349 + (at >= jump_at ? 2.0 * acos(0.303) : 0.0);
    q[0] = q[2] = 0.0f, q[1] = (float)sin(yaw / 2), q[3] = (float)cos(yaw / 2);
}
static double apart(const float a[4], const float b[4])
{
    double d = 0;
    for (int i = 0; i < 4; i++)
        d += (double)a[i] * b[i];
    return 2.0 * acos(fmin(fabs(d), 1.0)) * 57.29578;
}

/* ---- Hmd2 ---- */
#define FRAMES 4096
static pthread_mutex_t hm = PTHREAD_MUTEX_INITIALIZER;
static uint8_t state[FRAMES];      /* 0 never begun, 1 begun, 2 shown */
static int refused_next, watch;    /* the flip after a refused SetParam; count now */
static float drawn_q[256][4];      /* the head each picture (its colour's number) was drawn for */
static struct { int taken, refused, wrong_pose, behind, pictures; int last_id, last_buf; float last_q[4]; } hmd;

static int picture_in(int buf)
{
    const ps5xr_session *s = sess_get(ss);
    const uint8_t *px = (const uint8_t *)s->out_ptr[buf] + ((size_t)(s->eye_h / 2) * s->eye_w * 2 + s->eye_w / 2) * 4;
    return px[2] < 96 ? -1 : px[0] / 16 + px[1] / 16 * 16; /* blue marks a picture of ours */
}
static int fake_begin(uint64_t frame) { pthread_mutex_lock(&hm); state[frame % FRAMES] = 1; pthread_mutex_unlock(&hm); return 0; }
static int fake_when(uint64_t frame, uint64_t *t) { (void)frame; *t = now_us() + 43000; return 0; }
static int fake_param(uint32_t buf, uint64_t frame, const void *param, const void *trace)
{
    (void)trace;
    const uint8_t *lp = *(const uint8_t *const *)param;
    pthread_mutex_lock(&hm);
    const int st = state[frame % FRAMES];
    if (st == 1) {
        state[frame % FRAMES] = 2;
        const int id = ss && sess_get(ss) ? picture_in((int)buf) : -1;
        float q[4];
        memcpy(q, lp + 0x74, 16);
        if (watch) {
            hmd.taken++;
            hmd.pictures += id >= 0 && id != hmd.last_id;
            hmd.wrong_pose += id >= 0 && apart(q, drawn_q[id]) > 0.5;
            float player[4];
            head_at(now_us(), player);
            hmd.behind += apart(q, player) > 90.0;
        }
        hmd.last_id = id, hmd.last_buf = (int)buf;
        memcpy(hmd.last_q, q, 16);
    } else if (watch) {
        hmd.refused++;
    }
    refused_next = st != 1;
    pthread_mutex_unlock(&hm);
    return st == 1 ? 0 : st == 2 ? (int)0x8a720019 : (int)0x8a720017;
}
int sceVideoOutSubmitFlip(int h, int b, int m, int64_t a)
{
    (void)h; (void)b; (void)m; (void)a;
    return refused_next ? (int)0x8a720018 : 0;
}
static int fake_tracker(const void *param, void *result)
{
    uint64_t at;
    memcpy(&at, (const uint8_t *)param + 0x10, 8);
    uint8_t *r = result;
    float q[4];
    head_at(at, q);
    const uint32_t one = 1;
    memcpy(r + 4, &one, 4);
    for (int i = 0; i < 3; i++) { /* the device, the left eye, the right eye */
        const float pos[3] = {i == 1 ? -0.032f : i == 2 ? 0.032f : 0.0f, 1.5f, 0.0f};
        memcpy(r + (i ? 0x60 + 0x40 * i : 0x60), pos, 12);
        memcpy(r + (i ? 0x70 + 0x40 * i : 0x70), q, 16);
    }
    return 0;
}
int sceKernelDlsym(int handle, const char *name, void **out)
{
    static const struct { const char *name; void *fn; } mine[] = {
        {"sceHmd2ReprojectionBeginFrame", (void *)fake_begin}, {"sceHmd2ReprojectionGetPredictedDisplayTime", (void *)fake_when},
        {"sceHmd2ReprojectionSetParam", (void *)fake_param}, {"sceVrTracker2GetResult", (void *)fake_tracker}};
    for (size_t i = 0; i < sizeof mine / sizeof *mine; i++)
        if (!strcmp(mine[i].name, name)) { *out = mine[i].fn; return 0; }
    return tell_dlsym(handle, name, out);
}

/* ---- the game ---- */
static XrTime ask(void)
{
    XrFrameWaitInfo wi = {XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState st = {XR_TYPE_FRAME_STATE};
    XR(xrWaitFrame(ss, &wi, &st));
    return st.predictedDisplayTime;
}
static int next_id;
static void draw_frame(XrTime at, unsigned gpu_us)
{
    XrFrameBeginInfo bi = {XR_TYPE_FRAME_BEGIN_INFO};
    const XrResult begun = xrBeginFrame(ss, &bi);
    CHECK(begun == XR_SUCCESS, "xrBeginFrame -> %d", begun);
    if (begun != XR_SUCCESS)
        return;
    XrViewLocateInfo li = {XR_TYPE_VIEW_LOCATE_INFO};
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = at;
    li.space = stage_space;
    XrViewState vs = {XR_TYPE_VIEW_STATE};
    XrView v[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
    uint32_t n;
    XR(xrLocateViews(ss, &li, &vs, 2, &n, v));
    const int id = next_id++ % 256;
    pthread_mutex_lock(&hm);
    head_at(xr_to_us(at), drawn_q[id]);
    pthread_mutex_unlock(&hm);
    const texture one = {{{id % 16 * 16 + 8, id / 16 * 16 + 8, 200, 255}}, 0};
    draw(&proj, (texture[2]){one, one}, VK_FORMAT_R8G8B8A8_UNORM);
    usleep(gpu_us);
    XrCompositionLayerProjectionView view[2];
    XrCompositionLayerProjection layer = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer.space = stage_space, layer.viewCount = 2, layer.views = view;
    for (int e = 0; e < 2; e++) {
        view[e] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
        view[e].pose = v[e].pose, view[e].fov = v[e].fov, view[e].subImage = whole(&proj, (uint32_t)e);
    }
    const XrCompositionLayerBaseHeader *l[1] = {(void *)&layer};
    XrFrameEndInfo ei = {XR_TYPE_FRAME_END_INFO};
    ei.displayTime = at, ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = 1, ei.layers = l;
    XR(xrEndFrame(ss, &ei));
}

#define PLAYED 60
static struct { pthread_mutex_t m; pthread_cond_t cv; XrTime at; int full, slow_at; } line = {
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, 0, -1};
static void *draws(void *arg) /* Unreal's render side */
{
    for (int i = 0; i < *(int *)arg; i++) {
        pthread_mutex_lock(&line.m);
        while (!line.full)
            pthread_cond_wait(&line.cv, &line.m);
        const XrTime at = line.at;
        line.full = 0;
        pthread_cond_broadcast(&line.cv);
        pthread_mutex_unlock(&line.m);
        if (i == line.slow_at)
            usleep(1400000);
        draw_frame(at, 12000);
    }
    return NULL;
}
static void two_threads(int frames, int slow_at)
{
    pthread_t t;
    line.slow_at = slow_at;
    pthread_create(&t, NULL, draws, &frames);
    for (int i = 0; i < frames; i++) { /* its game thread */
        const XrTime at = ask();
        pthread_mutex_lock(&line.m);
        while (line.full)
            pthread_cond_wait(&line.cv, &line.m);
        line.at = at, line.full = 1;
        pthread_cond_broadcast(&line.cv);
        pthread_mutex_unlock(&line.m);
    }
    pthread_join(t, NULL);
}
static void count(void)
{
    pthread_mutex_lock(&hm);
    const int id = hmd.last_id; /* a repeat of the picture already there is no new one */
    memset(&hmd, 0, sizeof hmd);
    hmd.last_id = id, watch = 1;
    pthread_mutex_unlock(&hm);
}

int main(void)
{
    vk_init();
    xr_init();
    proj = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, 64, 64, 2, 0);

    /* the game loads, a frame at a time; then it runs, and the tracker turns half way */
    for (int i = 0; i < 10; i++)
        draw_frame(ask(), 2000);
    count();
    jump_at = now_us() + 1500000;
    two_threads(PLAYED, -1);
    printf("unreal: %d pictures drawn, %d reached the headset, %d refused; of %d shown, %d from another picture's head pose, "
           "%d more than 90 degrees from where the player looks\n", PLAYED, hmd.pictures, hmd.refused, hmd.taken, hmd.wrong_pose,
           hmd.behind);
    CHECK(hmd.refused == 0, "Hmd2 refused %d pictures", hmd.refused);
    CHECK(hmd.pictures >= PLAYED - 2, "%d of %d pictures reached the headset", hmd.pictures, PLAYED);
    CHECK(hmd.wrong_pose == 0, "%d shown with another picture's head pose", hmd.wrong_pose);
    CHECK(hmd.behind <= 3, "%d shown nearly behind the player", hmd.behind); /* those on their way as the tracker turned */

    /* one thread waiting twice a frame */
    draw_frame(ask(), 1000);
    const uint64_t t0 = now_us();
    for (int i = 0; i < 5; i++) {
        ask();
        draw_frame(ask(), 1000);
    }
    const double each = (double)(now_us() - t0) / 5000.0;
    printf("twice: %.0f ms a frame\n", each);
    CHECK(each < 700.0, "one thread waiting twice is held: %.0f ms a frame", each);

    /* a frame begun 1.4 s late: the game goes on, and what is shown is the newest picture from its own pose */
    count();
    two_threads(12, 4);
    printf("late: %d of 12 pictures reached the headset, %d refused, %d from another head pose; the last is %s\n", hmd.pictures,
           hmd.refused, hmd.wrong_pose, hmd.last_id == (next_id - 1) % 256 ? "the newest" : "an old one");
    CHECK(hmd.wrong_pose == 0 && hmd.last_id == (next_id - 1) % 256, "after a late frame: picture %d, not %d", hmd.last_id,
          (next_id - 1) % 256);
    CHECK(hmd.pictures >= 11 && hmd.refused <= 1, "after a late frame: %d of 12 pictures, %d refused", hmd.pictures, hmd.refused);

    /* psvr2.c by itself: a picture that comes after its frame was given up is what the next repeat shows */
    const uint64_t f = 3000;
    uint64_t disp;
    const psvr2_pose tilted = {{0, 1.5f, 0}, {0, 0, 0.6f, 0.8f}};
    const float tan[4] = {1, 1, 1, 1};
    CHECK(psvr2_begin_frame(f, &disp) == 0 && psvr2_begin_frame(f + 1, &disp) == 0 && psvr2_begin_frame(f + 2, &disp) == 0,
          "three frames begun");
    const int other = (hmd.last_buf + 1) % 3;
    CHECK(psvr2_submit(other, f, disp, &tilted, tan, tan) != 0, "the frame given up takes no second picture");
    psvr2_begin_frame(f + 3, &disp); /* gives f + 1 up */
    CHECK(hmd.last_buf == other && fabsf(hmd.last_q[2] - 0.6f) < 1e-5f, "a repeat shows buffer %d (%.2f), not the newest %d",
          hmd.last_buf, (double)hmd.last_q[2], other);
    printf(failures ? "FRAME ORDER TEST FAIL (%d)\n" : "FRAME ORDER TEST PASS\n", failures);
    return failures != 0;
}
