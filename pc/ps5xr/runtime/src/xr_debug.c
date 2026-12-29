/*
 * PS5XR - the debug server: a line protocol on TCP port 9330 (ps5xr.ini
 * "debug_port", 0 = off) for testing without wearing the headset. With it off (every player's tile), the port still
 * opens on 9330 while a console run stands in (core/standin.h, the run's file), and closes when it ends.
 *
 *   ping                          pong
 *   state                         session, fps, head and hand poses (LOCAL_FLOOR space)
 *   log                           the newest log lines
 *   mirror                        "OK <bytes>\n" then the TV mirror's display buffers as Hmd2 writes them
 *                                 (three 3840x2176 10-bit pictures, tiled)
 *   mirrorcount                   how many of the mirror's pixels are near white (on the console)
 *   osdbar <y>                    a white bar across both eyes at y (fraction of the height), < 0 off:
 *                                 with mirrorcount, which rows the TV shows (for a TV-only banner)
 *   shot [scale]                  "OK <bytes>\n" then a binary PPM of the last
 *                                 frame sent to the headset (both eyes), 1/scale size
 *   press <hand> <buttons> [ms]   hold buttons: trigger,grip,a,b,x,y,menu,stick (or none)
 *   stick <hand> <x> <y> [ms]
 *   pose <hand> <x y z> [qx qy qz qw [ms [travel ms]]]   place a hand (LOCAL_FLOOR space); "pose <hand> off". With
 *                                 a travel time it goes there with a hand's speed (a punch)
 *   release <hand|all>            give the hand back to the real controller
 *   head <yaw> <pitch> [roll] [ms] a console run's stand-in head (core/standin.h): degrees from where the headset
 *                                 looked level (yaw left +, pitch up +); "head off". Only while the run stands in
 *   stand <x y z> [travel ms]     and that head's place (LOCAL_FLOOR space, y is the eyes' height): it walks there
 *   room                          the room games are told of (xr_room.h): "<width> <depth>" in metres, or "none"
 *   room <width> <depth> [yaw]    a stand-in room of that size around the LOCAL_FLOOR origin; "room off"
 *   recenter                      place LOCAL at the head again
 *   mode 90|120|60                headset refresh (60 = 120 Hz with half-rate frames)
 *   quit                          end the session the way the system would
 */
#include "xr_frames.h"
#include "xr_clock.h"
#include "xr_gpustart.h"
#include "xr_prof.h"
#include "xr_internal.h"
#include "standin.h" /* core/ */

#include <arpa/inet.h>
#include <math.h>
#include <stdarg.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t dlock = PTHREAD_MUTEX_INITIALIZER;

/* A console run stands in (core/standin.h): its file, read at most once a second. */
static int debug_standin(void)
{
    static uint64_t checked;
    static int live;
    const uint64_t now = psvr2_now_us();
    if (checked && now - checked < 1000000)
        return live;
    checked = now;
    char text[128] = {0};
    FILE *f = fopen(STANDIN_FILE, "r");
    if (!f)
        return live = 0;
    size_t n = fread(text, 1, sizeof text - 1, f);
    text[n] = 0;
    fclose(f);
    return live = standin_text_live(text, (long long)time(NULL));
}
static ps5xr_session *g_sess;

/* What the debug server holds per hand. */
static struct {
    int pose_on, input_on;
    psvr2_pose pose;
    psvr2_controller input;
    uint64_t until;
} inj[2];

void debug_set_session(ps5xr_session *s)
{
    pthread_mutex_lock(&dlock);
    g_sess = s;
    pthread_mutex_unlock(&dlock);
}

ps5xr_session *debug_session(void)
{
    return g_sess;
}

static void send_all(int fd, const void *data, size_t n)
{
    const char *p = data;
    while (n) {
        ssize_t w = send(fd, p, n, 0);
        if (w <= 0)
            return;
        p += w;
        n -= (size_t)w;
    }
}

static void sendf(int fd, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void sendf(int fd, const char *fmt, ...)
{
    char buf[2048];
    va_list a;
    va_start(a, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, a);
    va_end(a);
    if (n > 0)
        send_all(fd, buf, (size_t)(n < (int)sizeof buf ? n : (int)sizeof buf - 1));
}

static int hand_of(const char *s)
{
    if (!s)
        return -1;
    if (!strcmp(s, "left") || !strcmp(s, "l") || !strcmp(s, "0"))
        return 0;
    if (!strcmp(s, "right") || !strcmp(s, "r") || !strcmp(s, "1"))
        return 1;
    return -1;
}

static uint32_t buttons_of(const char *s)
{
    uint32_t b = 0;
    if (!s)
        return 0;
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s", s);
    for (char *t = strtok(tmp, ",+"); t; t = strtok(NULL, ",+")) {
        if (!strcmp(t, "trigger")) b |= PSVR2_BTN_TRIGGER;
        else if (!strcmp(t, "grip")) b |= PSVR2_BTN_GRIP;
        else if (!strcmp(t, "a") || !strcmp(t, "cross")) b |= PSVR2_BTN_A;
        else if (!strcmp(t, "b") || !strcmp(t, "circle")) b |= PSVR2_BTN_B;
        else if (!strcmp(t, "x") || !strcmp(t, "square")) b |= PSVR2_BTN_X;
        else if (!strcmp(t, "y") || !strcmp(t, "triangle")) b |= PSVR2_BTN_Y;
        else if (!strcmp(t, "menu") || !strcmp(t, "options")) b |= PSVR2_BTN_MENU;
        else if (!strcmp(t, "stick")) b |= PSVR2_BTN_STICK;
    }
    return b;
}

static void apply_over(int hand, uint64_t ms, int travel)
{
    inj[hand].until = psvr2_now_us() + (ms ? ms : 3600000ull) * 1000ull;
    psvr2_inject(hand | PSVR2_INJECT_OVER(travel), inj[hand].pose_on, &inj[hand].pose, inj[hand].input_on, &inj[hand].input, inj[hand].until);
}

static void apply(int hand, uint64_t ms) { apply_over(hand, ms, 0); }

#define HEAD_TURN_MS 400 /* a stand-in head's turn: at once it reads as the tracker relocalising (xr_jump.h) */
static float head_turn[4] = {0, 0, 0, 1};
static int travel_of(const char *s) /* 0 to 60 s */
{
    const int ms = atoi(s);
    return ms < 0 ? 0 : ms > 60000 ? 60000 : ms;
}

static void fmt_pose(char *out, size_t n, xpose p)
{
    snprintf(out, n, "%.3f %.3f %.3f  q %.3f %.3f %.3f %.3f", (double)p.p[0], (double)p.p[1], (double)p.p[2],
             (double)p.q[0], (double)p.q[1], (double)p.q[2], (double)p.q[3]);
}

static void cmd_state(int fd)
{
    pthread_mutex_lock(&dlock);
    ps5xr_session *s = g_sess;
    psvr2_stats st;
    psvr2_get_stats(&st);
    psvr2_info info;
    psvr2_get_info(&info);
    if (!s) {
        pthread_mutex_unlock(&dlock);
        sendf(fd, "session none\nheadset status %d worn %d real %d\n.\n", info.status, psvr2_worn(), info.worn);
        return;
    }
    static const char *names[] = {"UNKNOWN", "IDLE", "READY", "SYNCHRONIZED", "VISIBLE", "FOCUSED", "STOPPING",
                                  "LOSS_PENDING", "EXITING"};
    const XrTime now = xr_now();
    const xpose floor_inv = xp_inv(sess_ref_origin(s, XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT, now));
    psvr2_pose dev;
    int tracked = psvr2_head(0, &dev, NULL, NULL, NULL);
    xpose head = {{dev.quat[0], dev.quat[1], dev.quat[2], dev.quat[3]}, {dev.pos[0], dev.pos[1], dev.pos[2]}};
    char hp[128], raw[128];
    fmt_pose(hp, sizeof hp, xp_mul(floor_inv, head));
    fmt_pose(raw, sizeof raw, head);
    sendf(fd, "session %s app \"%s\" frames %lu fps %.1f mode %d eye %ux%u\n", names[s->state < 9 ? s->state : 0],
          s->inst->app_name, (unsigned long)s->frames_ended, s->fps, psvr2_output_mode(), s->eye_w, s->eye_h);
    sendf(fd, "headset status %d worn %d real %d tracked %d head %s\n", info.status, psvr2_worn(), info.worn, tracked, hp);
    sendf(fd, "head-tracker-space %s local_set %d\n", raw, s->local_set);
    sendf(fd, "hmd2 frames %lu errors %lu queue_full %lu\n", (unsigned long)st.frames, (unsigned long)st.errors,
          (unsigned long)st.queue_full);
    uint64_t pool, used, largest;
    psvr2_direct_memory(&pool, &used, &largest);
    sendf(fd, "direct memory MB: pool %lu allocated %lu largest free %lu\n", (unsigned long)(pool >> 20),
          (unsigned long)(used >> 20), (unsigned long)(largest >> 20));
    sendf(fd, "timing ms: wait %.1f app %.1f end %.1f interval %.1f\n", (double)s->tm_last[0],
          (double)s->tm_last[1], (double)s->tm_last[2], (double)s->tm_last[3]);
    sendf(fd, "profile %s\n", s->profile[1] ? path_str(s->inst, s->profile[1]) : "(none)");
    for (int h = 0; h < 2; h++) {
        psvr2_controller c;
        psvr2_get_controller(h, 0, &c);
        xpose p = {{c.pose.quat[0], c.pose.quat[1], c.pose.quat[2], c.pose.quat[3]},
                   {c.pose.pos[0], c.pose.pos[1], c.pose.pos[2]}};
        char cp[128];
        fmt_pose(cp, sizeof cp, xp_mul(floor_inv, p));
        sendf(fd, "%s source %d connected %d tracked %d buttons 0x%x trigger %.2f grip %.2f stick %.2f %.2f pose %s\n",
              h ? "right" : "left", c.source, c.connected, c.tracked, c.buttons, (double)c.trigger, (double)c.grip,
              (double)c.stick[0], (double)c.stick[1], cp);
    }
    pthread_mutex_unlock(&dlock);
    sendf(fd, ".\n");
}

static void cmd_shot(int fd, int scale)
{
    pthread_mutex_lock(&dlock);
    ps5xr_session *s = g_sess;
    if (!s || s->shown_index < 0 || !s->out_ptr[s->shown_index]) {
        pthread_mutex_unlock(&dlock);
        sendf(fd, "ERR no frame\n");
        return;
    }
    if (scale < 1)
        scale = 1;
    const uint32_t W = s->eye_w * 2, H = s->eye_h;
    const uint32_t w = W / (uint32_t)scale, h = H / (uint32_t)scale;
    const uint32_t *px = s->out_ptr[s->shown_index];
    char hdr[64];
    int hn = snprintf(hdr, sizeof hdr, "P6\n%u %u\n255\n", w, h);
    size_t total = (size_t)hn + (size_t)w * h * 3;
    uint8_t *img = malloc(total);
    if (!img) {
        pthread_mutex_unlock(&dlock);
        sendf(fd, "ERR memory\n");
        return;
    }
    memcpy(img, hdr, (size_t)hn);
    uint8_t *o = img + hn;
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            const uint32_t v = px[(size_t)y * scale * W + (size_t)x * scale];
            const int bits = s->tenbit ? 10 : 8, drop = bits - 8; /* 2_10_10_10: each channel's top 8 bits */
            *o++ = (uint8_t)(v >> drop & 0xff);
            *o++ = (uint8_t)(v >> (bits + drop) & 0xff);
            *o++ = (uint8_t)(v >> (2 * bits + drop) & 0xff);
        }
    pthread_mutex_unlock(&dlock);
    sendf(fd, "OK %zu\n", total);
    send_all(fd, img, total);
    free(img);
}

static void handle(int fd, char *line)
{
    char *argv[16];
    int argc = 0;
    for (char *t = strtok(line, " \t\r\n"); t && argc < 16; t = strtok(NULL, " \t\r\n"))
        argv[argc++] = t;
    if (!argc)
        return;
    const char *c = argv[0];
    if (!strcmp(c, "ping")) {
        sendf(fd, "pong\n");
    } else if (!strcmp(c, "state")) {
        cmd_state(fd);
    } else if (!strcmp(c, "log")) {
        static char buf[32768];
        size_t n = ps5xr_log_tail(buf, sizeof buf);
        send_all(fd, buf, n);
        sendf(fd, ".\n");
    } else if (!strcmp(c, "shot")) {
        cmd_shot(fd, argc > 1 ? atoi(argv[1]) : 4);
    } else if (!strcmp(c, "osdbar") && argc >= 2) {
        extern float g_osd_bar;
        g_osd_bar = (float)atof(argv[1]);
        sendf(fd, "ok\n");
    } else if (!strcmp(c, "mirrorcount")) { /* bright pixels (all three 10-bit channels > 700) in the TV mirror */
        size_t n = 0;
        const uint32_t *m = psvr2_mirror_buffer(&n);
        unsigned long bright = 0;
        for (size_t i = 0; m && i < n / 4; i++) {
            const uint32_t p = m[i];
            bright += (p & 0x3ffu) > 700 && ((p >> 10) & 0x3ffu) > 700 && ((p >> 20) & 0x3ffu) > 700;
        }
        sendf(fd, m ? "OK %lu\n" : "ERR no mirror\n", bright);
    } else if (!strcmp(c, "mirror")) { /* "OK <bytes>\n" then the TV mirror's display buffer as it is */
        size_t n = 0;
        const void *m = psvr2_mirror_buffer(&n);
        if (!m || !n) { sendf(fd, "ERR no mirror\n"); return; }
        sendf(fd, "OK %zu\n", n);
        send_all(fd, m, n);
    } else if (!strcmp(c, "press") && argc >= 3) {
        int h = hand_of(argv[1]);
        if (h < 0) { sendf(fd, "ERR hand\n"); return; }
        inj[h].input_on = 1;
        inj[h].input.buttons = buttons_of(argv[2]);
        inj[h].input.trigger = (inj[h].input.buttons & PSVR2_BTN_TRIGGER) ? 1.0f : 0.0f;
        inj[h].input.grip = (inj[h].input.buttons & PSVR2_BTN_GRIP) ? 1.0f : 0.0f;
        apply(h, argc > 3 ? (uint64_t)atoll(argv[3]) : 0);
        sendf(fd, "ok\n");
    } else if (!strcmp(c, "stick") && argc >= 4) {
        int h = hand_of(argv[1]);
        if (h < 0) { sendf(fd, "ERR hand\n"); return; }
        inj[h].input_on = 1;
        inj[h].input.stick[0] = (float)atof(argv[2]);
        inj[h].input.stick[1] = (float)atof(argv[3]);
        apply(h, argc > 4 ? (uint64_t)atoll(argv[4]) : 0);
        sendf(fd, "ok\n");
    } else if (!strcmp(c, "pose") && argc >= 3) {
        int h = hand_of(argv[1]);
        if (h < 0) { sendf(fd, "ERR hand\n"); return; }
        if (!strcmp(argv[2], "off")) {
            inj[h].pose_on = 0;
            apply(h, 0);
            sendf(fd, "ok\n");
            return;
        }
        if (argc < 5) { sendf(fd, "ERR args\n"); return; }
        xpose p = {{0, 0, 0, 1}, {(float)atof(argv[2]), (float)atof(argv[3]), (float)atof(argv[4])}};
        int next = 5;
        if (argc >= 9) {
            p.q[0] = (float)atof(argv[5]);
            p.q[1] = (float)atof(argv[6]);
            p.q[2] = (float)atof(argv[7]);
            p.q[3] = (float)atof(argv[8]);
            xq_norm(p.q);
            next = 9;
        }
        pthread_mutex_lock(&dlock);
        ps5xr_session *s = g_sess;
        xpose t = s ? xp_mul(sess_ref_origin(s, XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT, xr_now()), p) : p;
        pthread_mutex_unlock(&dlock);
        memcpy(inj[h].pose.pos, t.p, 12);
        memcpy(inj[h].pose.quat, t.q, 16);
        inj[h].pose_on = 1;
        apply_over(h, argc > next ? (uint64_t)atoll(argv[next]) : 0, argc > next + 1 ? travel_of(argv[next + 1]) : 0);
        sendf(fd, "ok\n");
    } else if (!strcmp(c, "release") && argc >= 2) {
        for (int h = 0; h < 2; h++)
            if (!strcmp(argv[1], "all") || hand_of(argv[1]) == h) {
                memset(&inj[h], 0, sizeof inj[h]);
                psvr2_inject(h, 0, NULL, 0, NULL, 0);
            }
        sendf(fd, "ok\n");
    } else if (!strcmp(c, "trigger") && argc >= 3) {
        /* trigger <hand|all> 1MABCD: a Sense adaptive trigger, as a negative
         * haptic frequency asks for (xr_input.c); 100000 is off. */
        const long code = atol(argv[2]);
        if (code < 100000 || code > 199999) {
            sendf(fd, "ERR code is 1MABCD (100000 off, 122330 weapon 2-3 strength 3)\n");
        } else {
            const uint8_t data[4] = {(uint8_t)(code / 1000 % 10), (uint8_t)(code / 100 % 10),
                                     (uint8_t)(code / 10 % 10), (uint8_t)(code % 10)};
            for (int h = 0; h < 2; h++)
                if (!strcmp(argv[1], "all") || hand_of(argv[1]) == h)
                    psvr2_set_trigger(h, (uint32_t)(code / 10000 % 10), data);
            sendf(fd, "ok\n");
        }
    } else if (!strcmp(c, "recenter")) {
        pthread_mutex_lock(&dlock);
        if (g_sess)
            sess_recenter(g_sess, true);
        pthread_mutex_unlock(&dlock);
        sendf(fd, "ok\n");
    } else if (!strcmp(c, "mode") && argc >= 2) {
        int hz = atoi(argv[1]);
        int mode = hz == 120 ? PSVR2_MODE_120 : hz == 60 ? PSVR2_MODE_120_HALF : PSVR2_MODE_90;
        pthread_mutex_lock(&dlock);
        if (g_sess)
            g_sess->mode = mode;
        pthread_mutex_unlock(&dlock);
        psvr2_output_set_mode(mode);
        sendf(fd, "ok\n");
    } else if (!strcmp(c, "head") && argc >= 2) {
        if (!strcmp(argv[1], "off")) {
            psvr2_inject(2, 0, NULL, -1, NULL, 0);
            head_turn[0] = head_turn[1] = head_turn[2] = 0, head_turn[3] = 1;
            sendf(fd, "ok\n");
        } else if (argc >= 3 && debug_standin()) {
            const double h = 3.14159265358979 / 360.0; /* degrees -> half radians */
            const double y = atof(argv[1]) * h, pi = atof(argv[2]) * h, r = argc > 3 ? atof(argv[3]) * h : 0;
            psvr2_pose p;
            memset(&p, 0, sizeof p);
            standin_head_quat((float)sin(y), (float)cos(y), (float)sin(pi), (float)cos(pi), (float)sin(r), (float)cos(r),
                              p.quat);
            const uint64_t ms = argc > 4 ? (uint64_t)atoll(argv[4]) : 0;
            memcpy(head_turn, p.quat, sizeof head_turn);
            psvr2_inject(2 | PSVR2_INJECT_OVER(HEAD_TURN_MS), 1, &p, -1, NULL, psvr2_now_us() + (ms ? ms : 3600000ull) * 1000ull);
            sendf(fd, "ok\n");
        } else {
            sendf(fd, argc >= 3 ? "ERR stand-in off\n" : "ERR head <yaw> <pitch> [roll] [ms] | head off\n");
        }
    } else if (!strcmp(c, "stand")) {
        if (argc < 4 || !debug_standin()) {
            sendf(fd, argc < 4 ? "ERR stand <x> <y> <z> [travel ms]\n" : "ERR stand-in off\n");
            return;
        }
        const xpose to = {{0, 0, 0, 1}, {(float)atof(argv[1]), (float)atof(argv[2]), (float)atof(argv[3])}};
        pthread_mutex_lock(&dlock);
        ps5xr_session *s = g_sess;
        const xpose t = s ? xp_mul(sess_ref_origin(s, XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT, xr_now()), to) : to;
        pthread_mutex_unlock(&dlock);
        psvr2_pose p;
        memset(&p, 0, sizeof p);
        memcpy(p.pos, t.p, 12);
        memcpy(p.quat, head_turn, 16);
        psvr2_inject(2 | PSVR2_INJECT_PLACE | PSVR2_INJECT_OVER(argc > 4 ? travel_of(argv[4]) : 1500), 1, &p, -1, NULL,
                     psvr2_now_us() + 3600000000ull);
        sendf(fd, "ok\n");
    } else if (!strcmp(c, "room")) {
        if (argc > 1 && !debug_standin()) {
            sendf(fd, "ERR stand-in off\n");
            return;
        }
        pthread_mutex_lock(&dlock);
        ps5xr_session *s = g_sess;
        if (argc > 2 && s) {
            const xpose o = sess_ref_origin(s, XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT, xr_now());
            const float w = (float)atof(argv[1]) / 2, d = (float)atof(argv[2]) / 2;
            const float yaw = argc > 3 ? (float)atof(argv[3]) * 0.017453293f : 0;
            float xz[8];
            for (int i = 0; i < 4; i++) {
                const float x = i == 0 || i == 3 ? -w : w, z = i < 2 ? -d : d;
                const xpose p = xp_mul(o, (xpose){{0, 0, 0, 1}, {x * cosf(yaw) + z * sinf(yaw), 0, z * cosf(yaw) - x * sinf(yaw)}});
                xz[2 * i] = p.p[0], xz[2 * i + 1] = p.p[2];
            }
            psvr2_inject_play_area(xz, 4);
        } else if (argc == 2)
            psvr2_inject_play_area(NULL, 0);
        sess_room_again();
        float w = 0, d = 0;
        const bool have = s && sess_room(s, &w, &d);
        pthread_mutex_unlock(&dlock);
        if (have)
            sendf(fd, "%.2f %.2f\n", (double)w, (double)d);
        else
            sendf(fd, "none\n");
    } else if (!strcmp(c, "gpustart")) { /* gpustart [0..4]: xr_gpustart.h's modes, and what it counted */
        gpustart_count n;
        if (argc >= 2)
            gpustart_mode(atoi(argv[1]));
        gpustart_counts(&n);
        sendf(fd, "ok mode %d asked %llu made %llu in %.1f ms worst %.1f ms, after xrEndFrame %.1f ms\n", n.mode, (unsigned long long)n.asked,
              (unsigned long long)n.made, n.in_us / 1000.0, n.worst_us / 1000.0, frames_cost_us() / 1000.0);
    } else if (!strcmp(c, "clock")) { /* clock [0|1]: the graphics' clock asked for (xr_clock.h) */
        clock_state k;
        if (argc > 1)
            clock_set(atoi(argv[1]) != 0);
        clock_get(&k);
        sendf(fd, "ok %s graphics %u MHz (were %u) slowest core %u, asked again %u\n", k.on ? "on" : "off", k.gpu, k.was, k.core, k.again);
    } else if (!strcmp(c, "pace")) { /* pace [auto|<fps>]: the last frames' cost, what would be late at each lock; holds one */
        pthread_mutex_lock(&dlock);
        ps5xr_session *s = g_sess;
        if (!s) {
            pthread_mutex_unlock(&dlock);
            sendf(fd, "ERR no session\n");
            return;
        }
        if (argc > 1)
            s->lock_fps = !strcmp(argv[1], "auto") ? -1.0f : (float)atof(argv[1]);
        const double P = s->refresh_us > 0.0 ? s->refresh_us : 8341.7;
        const uint32_t n = s->busy_n, have = n < CADENCE_FRAMES ? n : CADENCE_FRAMES;
        sendf(fd, "ok lock %d late %u miss %.2f gpu %.1f ms; of %u late at 2: %u at 3: %u, fits %d\nus", s->lock_n, s->lock_late,
              s->lock_miss, frames_cost_us() / 1000.0, have, cadence_late(s->busy_last, n, P, 2), cadence_late(s->busy_last, n, P, 3),
              cadence_fit(s->busy_last, n, frames_cost_us() * 1.1, P, 4));
        for (uint32_t i = 0; i < have; i++)
            sendf(fd, " %.0f", (double)s->busy_last[(n - have + i) % CADENCE_FRAMES]);
        sendf(fd, "\n");
        pthread_mutex_unlock(&dlock);
    } else if (!strcmp(c, "prof")) { /* prof <wait|end> <hz> <ms>: "OK <samples> <bytes each>\n", then the samples */
        size_t n = 0;
        const char *why = "";
        prof_sample *at = prof_run(argc > 1 && !strcmp(argv[1], "end") ? PROF_END : PROF_WAIT, argc > 2 ? (unsigned)atoi(argv[2]) : 500,
                                   argc > 3 ? (unsigned)atoi(argv[3]) : 4000, &n, &why);
        if (!at) { sendf(fd, "ERR %s\n", why); return; }
        sendf(fd, "OK %zu %zu\n", n, sizeof *at);
        send_all(fd, at, n * sizeof *at);
        free(at);
    } else if (!strcmp(c, "quit")) {
        psvr2_request_exit();
        sendf(fd, "ok\n");
    } else {
        sendf(fd, "ERR unknown command\n");
    }
}

/* The server lives with the instance, not the image. It used to be a detached thread that waited
 * in accept() for ever: when a Unity game or OpenComposite frees the runtime after its probe
 * instance, prospero-win unloads the PRX (gv_runtime_pin.h) and that thread stayed behind in
 * unmapped code, holding the port. The next image then logged "cannot listen" (no answer in
 * OpenComposite titles, LESSONS) and a connection would have woken the orphan into code that was
 * gone, the Quest RC1 crash (ntdll+0x3972). So it waits with a timeout, checks `stop`, and
 * x_DestroyInstance joins it (debug_stop). */
static struct {
    pthread_t thread;
    int running;
    volatile int stop;
} srv;

/* Waits up to 250 ms for fd to be readable: 1 ready, 0 not yet, -1 error. */
static int wait_readable(int fd)
{
    struct pollfd p = {.fd = fd, .events = POLLIN};
    const int r = poll(&p, 1, 250);
    return r < 0 ? -1 : r > 0 ? 1 : 0;
}

static int listen_on(int port)
{
    int ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) {
        XRLOG("debug: socket failed");
        return -1;
    }
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 2) != 0) {
        XRLOG("debug: cannot listen on %d", port);
        close(ls);
        return -1;
    }
    XRLOG("debug: listening on port %d", port);
    return ls;
}

/* arg: the port, + 0x10000 when only a console run's stand-in opens it */
static void *server(void *arg)
{
    const int port = (int)(intptr_t)arg & 0xffff, standby = ((intptr_t)arg & 0x10000) != 0;
    int ls = standby ? -1 : listen_on(port), one = 1, failed = 0;
    if (!standby && ls < 0)
        return NULL;
    while (!srv.stop) {
        if (standby) {
            const int live = debug_standin();
            if (live && ls < 0 && failed < 3) {
                ls = listen_on(port);
                failed = ls < 0 ? failed + 1 : 0;
            } else if (!live && ls >= 0) {
                close(ls);
                ls = -1;
                XRLOG("debug: the stand-in ended: port %d closed", port);
            }
            if (ls < 0) {
                usleep(250000);
                continue;
            }
        }
        const int ready = wait_readable(ls);
        if (ready <= 0)
            continue;
        int fd = accept(ls, NULL, NULL);
        if (fd < 0)
            continue;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        char buf[1024];
        size_t have = 0;
        while (!srv.stop) {
            const int in = wait_readable(fd);
            if (in < 0)
                break;
            if (in == 0) {
                if (standby && !debug_standin())
                    break; /* the run is over */
                continue;
            }
            ssize_t r = recv(fd, buf + have, sizeof buf - 1 - have, 0);
            if (r <= 0)
                break;
            have += (size_t)r;
            buf[have] = 0;
            char *nl;
            while ((nl = strchr(buf, '\n'))) {
                *nl = 0;
                char line[1024];
                snprintf(line, sizeof line, "%s", buf);
                handle(fd, line);
                size_t used = (size_t)(nl + 1 - buf);
                memmove(buf, nl + 1, have - used + 1);
                have -= used;
            }
            if (have == sizeof buf - 1)
                have = 0;
        }
        close(fd);
    }
    if (ls >= 0)
        close(ls);
    XRLOG("debug: stopped listening on port %d", port);
    return NULL;
}

void debug_start(void)
{
    if (srv.running)
        return;
    const int port = (int)cfg_float("debug_port", 9330);
    /* off: the port only opens while a console run stands in */
    const intptr_t arg = port > 0 ? port : 9330 | 0x10000;
    srv.stop = 0;
    if (pthread_create(&srv.thread, NULL, server, (void *)arg) == 0)
        srv.running = 1;
}

/* With the last instance (x_DestroyInstance): the runtime may be unloaded right after. */
void debug_stop(void)
{
    if (!srv.running)
        return;
    srv.stop = 1;
    if (pthread_equal(pthread_self(), srv.thread))
        pthread_detach(srv.thread); /* a command of its own ended the instance: it leaves by itself */
    else
        pthread_join(srv.thread, NULL);
    srv.running = 0;
}
