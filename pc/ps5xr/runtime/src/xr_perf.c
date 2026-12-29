/* The performance view (xr_perf.h, core/perf.h; TGOVR's side: ps4/agent/perf.c). Its panel goes to the headset as the
 * menu's does (xr_vulkan.c panel_jobs).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "xr_perf.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

#include "xr_internal.h"
#include "xr_set.h"

#define OSD_FILE "/data/ghostvr/osd" /* the app's switch for every game (Settings > Performance view) */
#define SENSE_EVERY_MS 2000
#define POWER_EVERY 3 /* every third look: the call takes longest */

static struct {
    perf_meter m;
    int level, everywhere;
    uint64_t looked_us, said_us;
    prf_turn turn;
    volatile int turned;
    char strip[64];
    bool fresh;
    /* the sensors are read on a thread of their own: the calls ask another processor and take their time */
    pthread_t th;
    bool running;
    volatile int quit, want;
    pthread_mutex_t lock;
    prf_sensors sense;
} P = {.lock = PTHREAD_MUTEX_INITIALIZER};

__attribute__((weak)) void perf_sensors(prf_sensors *out, bool power)
{
    (void)power;
    memset(out, 0, sizeof *out);
}

static void *sense_thread(void *arg)
{
    (void)arg;
    const struct timespec step = {0, 50 * 1000000};
    prf_sensors all = {0};
    for (unsigned ms = SENSE_EVERY_MS, n = 0; !P.quit; nanosleep(&step, NULL), ms += 50) {
        if (!P.want || ms < SENSE_EVERY_MS)
            continue;
        prf_sensors s;
        const bool power = n++ % POWER_EVERY == 0;
        ms = 0;
        perf_sensors(&s, power);
        if (!power)
            s.watts = all.watts;
        all = s;
        pthread_mutex_lock(&P.lock);
        P.sense = all;
        pthread_mutex_unlock(&P.lock);
    }
    return NULL;
}

/* -- where a frame's time goes (xr_cost.h) ------------------------------------------------------------------------- */
unsigned cost_first_s = 20, cost_every_s = 60;
static struct {
    fc_state c;
    pthread_mutex_t mu;
    bool on, said;
    uint64_t cpu_from;
} C = {.mu = PTHREAD_MUTEX_INITIALIZER};

static uint64_t my_cpu_us(void) /* this thread's time on a processor; 0: the system doesn't say */
{
    struct timespec t;
    return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) == 0 ? (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u : 0;
}

static uint64_t all_cpu_us(void) /* every thread's of the game and Ghost VR */
{
    struct rusage u;
    if (getrusage(RUSAGE_SELF, &u) != 0)
        return 0;
    return ((uint64_t)u.ru_utime.tv_sec + (uint64_t)u.ru_stime.tv_sec) * 1000000u + (uint64_t)u.ru_utime.tv_usec +
           (uint64_t)u.ru_stime.tv_usec;
}

static void cost_start(void)
{
    pthread_mutex_lock(&C.mu);
    fc_frame *at = C.c.at ? C.c.at : malloc(FC_FRAMES * sizeof *at);
    memset(&C.c, 0, sizeof C.c);
    C.c.at = at;
    fc_clear(&C.c, psvr2_now_us());
    C.on = at != NULL, C.said = false;
    C.cpu_from = all_cpu_us();
    pthread_mutex_unlock(&C.mu);
}

static void cost_stop(void)
{
    pthread_mutex_lock(&C.mu);
    C.on = false;
    free(C.c.at);
    C.c.at = NULL;
    pthread_mutex_unlock(&C.mu);
}

/* under C.mu */
static void cost_say(uint64_t now)
{
    const double s = (double)(now - C.c.from) / 1e6;
    const uint64_t cpu = all_cpu_us();
    char text[640], stops[64] = "", cores[40] = "";
    float m[FP_N];
    if (cpu > C.cpu_from && C.cpu_from)
        snprintf(cores, sizeof cores, ", %.1f cores at work", (double)(cpu - C.cpu_from) / 1e6 / s);
    if (C.c.stops)
        snprintf(stops, sizeof stops, ", stops of 0.25 s and more: %u (longest %.1f s)", C.c.stops, (double)C.c.longest_stop / 1e6);
    if (C.c.n >= 20) {
        const bool two = C.c.two > C.c.n / 2;
        const float slow = fc_slow(&C.c);
        fc_means(&C.c, 0.0f, m);
        fc_say(m, two, text, sizeof text);
        XRLOG("frame cost: %.0f s at %.1f a second%s%s; each %s", s, C.c.n / s, cores, stops, text);
        const uint32_t n = fc_means(&C.c, slow, m);
        fc_say(m, two, text, sizeof text);
        XRLOG("frame cost: the slowest %u (%.1f ms and more), each %s", n, (double)slow / 1000.0, text);
    } else {
        XRLOG("frame cost: %.0f s with %u whole frames%s%s", s, C.c.n, cores, stops);
    }
    fc_clear(&C.c, now);
    C.cpu_from = cpu;
    C.said = true;
}

void cost_at(int point)
{
    if (!C.on)
        return;
    const uint64_t now = psvr2_now_us(), cpu = my_cpu_us(), who = (uint64_t)(uintptr_t)pthread_self();
    pthread_mutex_lock(&C.mu);
    if (C.on) {
        fc_point(&C.c, point, now, cpu, who);
        if (point == FC_END_OUT && now - C.c.from >= (uint64_t)(C.said ? cost_every_s : cost_first_s) * 1000000u)
            cost_say(now);
    }
    pthread_mutex_unlock(&C.mu);
}

void cost_add(int what, uint64_t us)
{
    pthread_mutex_lock(&C.mu);
    fc_add(&C.c, what, us);
    pthread_mutex_unlock(&C.mu);
}

void cost_behind(float ms)
{
    pthread_mutex_lock(&C.mu);
    C.c.behind = ms > 0.0f ? ms * 1000.0f : 0.0f;
    pthread_mutex_unlock(&C.mu);
}

void perf_start(void)
{
    perf_stop();
    cost_start();
    prf_start(&P.m);
    P.level = P.everywhere = 0;
    P.looked_us = P.said_us = 0;
    memset(&P.turn, 0, sizeof P.turn);
    P.turned = 0;
    P.strip[0] = 0;
    P.fresh = false;
    memset(&P.sense, 0, sizeof P.sense);
}

void perf_stop(void)
{
    cost_stop();
    if (P.running) {
        P.quit = 1;
        pthread_join(P.th, NULL);
    }
    P.running = false;
    P.quit = P.want = 0;
}

void perf_controllers(const psvr2_controller c[2])
{
    const uint64_t now = psvr2_now_us();
    for (int side = 0; side < 2; side++)
        P.turned = prf_turned(&P.turn, side, c[side].connected, c[side].pose.quat, now);
}

void perf_made(unsigned pictures) { prf_made(&P.m, pictures); }
void perf_made_off(const char *what) { P.m.out.made_off = what; }
int perf_level(void) { return P.level; }
const char *perf_strip(void) { return P.strip; }
void perf_look(prf_numbers *out) { *out = P.m.out; }
bool perf_new(void) { return P.fresh; }

int perf_rows(void)
{
    prf_cell c[10];
    return prf_height(&P.m.out, P.level, prf_cells(&P.m.out, P.level, c));
}

int perf_draw(uint8_t *rgba, int pitch)
{
    P.fresh = false;
    return prf_draw(&P.m.out, P.level, rgba, pitch);
}

static const char *everywhere_from = OSD_FILE; /* where the every-game switch was read, for the log's why */
static int everywhere(void)
{
    char first = 0;
    FILE *f = fopen(OSD_FILE, "r");
    if (!f) {
        const int on = cfg_float("osd", 0.0f) > 0.0f;
        everywhere_from = on ? "osd in ps5xr.ini" : OSD_FILE;
        return on ? PRF_ALL : PRF_OFF;
    }
    everywhere_from = OSD_FILE;
    if (fread(&first, 1, 1, f) != 1)
        first = 0;
    fclose(f);
    return prf_everywhere(1, first);
}

void perf_frame(const perf_measured *m)
{
    prf_frame(&P.m, m->now_us);
    if (m->shown)
        prf_shown(&P.m, m->shown);
    if (m->game_gpu >= 0)
        prf_game_gpu(&P.m, m->game_gpu);
    if (m->our_gpu >= 0)
        prf_our_gpu(&P.m, m->our_gpu);
    if (m->game_cpu >= 0)
        prf_game_cpu(&P.m, m->game_cpu);
    if (!P.looked_us || m->now_us - P.looked_us > 2000000u)
        P.looked_us = m->now_us, P.everywhere = everywhere();
    const int was = P.level;
    P.level = prf_level(set_value(VRSET_PERF), P.everywhere, P.turned);
    P.want = P.level == PRF_ALL;
    if (P.want && !P.running)
        P.running = pthread_create(&P.th, NULL, sense_thread, NULL) == 0;
    if (P.level != was) {
        char why[160];
        prf_why(why, sizeof why, set_value(VRSET_PERF), P.everywhere, P.turned, everywhere_from);
        XRLOG("performance view: %s (%s)", P.level == PRF_ALL ? "everything" : P.level ? "frames a second" : "off", why);
        P.fresh = true;
    }
    if (prf_read(&P.m, m->now_us, m->hz)) {
        prf_numbers *o = &P.m.out;
        o->game_w = m->game_w, o->game_h = m->game_h, o->out_w = m->out_w, o->out_h = m->out_h;
        pthread_mutex_lock(&P.lock);
        o->sense = P.sense;
        pthread_mutex_unlock(&P.lock);
        P.fresh = true;
        if (P.level)
            prf_strip(o, P.strip);
        /* once a minute, with or without the view: a report says how it ran */
        if (!P.said_us)
            P.said_us = m->now_us;
        if (m->now_us - P.said_us >= 60000000u) {
            P.said_us = m->now_us;
            XRLOG("performance: %.0f fps, 1%% low %.0f, %.0f shown of %.0f Hz; GPU game %.1f ms, ours %.1f; game CPU %.1f ms",
                  (double)o->real, (double)o->low, (double)o->shown, (double)o->hz, (double)o->gpu_game, (double)o->gpu_ours,
                  (double)o->cpu_game);
        }
    }
    if (!P.level)
        P.strip[0] = 0;
}
