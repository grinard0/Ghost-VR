/* DRIVECLUB 1.28 (CUSA00003, CUSA00093 and the other discs) in PS VR2: a game module of the agent's. This part: the
 * cameras the game draws from, put where the player's head is.
 *
 * The PS4 game runs as it is. Where it is changed, and how, comes from DriveClub Recomp (OverkillLabs3/driveclub-recomp
 * 68ed163, GPL-2.0-or-later), which runs the same program on PC and found these places; the way AstroBotVR2 took Astro
 * Bot's from AstroQuest. The payload (payload/driveclub.c) checks every place's bytes and puts the jumps in while the
 * game is stopped at its first instruction (dc128_sites.h); dc128_tramp.s calls the functions here:
 *
 *   dc_head_hook    the driver's head camera (each car near by has one): fixed to the car's body, then turned and moved
 *                   by the player's head, then half the eye distance to the side of the eye this frame is for
 *   dc_base_hook    the bonnet, bumper, dash and chase cameras: where they are, so the next two know them
 *   dc_shake_hook   their shaking, as much of it as the player wants
 *   dc_cull_hook    Camera::Set, what the game leaves out: by the headset's view where the head faces
 *   dc_scene_hook   Scene::SetCamera, what it draws: the headset's field of view, and those cameras follow the head too
 *
 * Every camera set is noted with the head it came from. dc128_gpu.c finds a frame's camera in the frame's own
 * constants and by it the head and the eye it was drawn for.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "dc128.h"
#include "dc128_pad.h"
#include "hooks_decl.h"

/* written by the payload (driveclub.c, by this symbol's name) before the game starts */
__attribute__((used)) struct dc_cfg g_dc;

#define RECENT_US 300000u /* a camera not set for this long isn't in use */

static volatile u32 g_lock; /* what follows, to the empty line */
static struct dc_state g_state[DC_STATES];
static struct dc_call g_call[DC_CALLS];
static u32 g_ncall;
static struct dc_level g_level; /* the horizon of the cameras fixed to the car */
static struct {
  u64 t;
  u64 camera;
  float pos[3];
} g_base[8]; /* the bonnet, bumper, dash and chase cameras as last updated */
static struct {
  u64 t;
  float world[16];
  int eye;
} g_turns;   /* those cameras' last picture: the next one is the other eye's */
static struct {
  u64 t;
  struct dc_call call;
  float z22, z32;
} g_shown; /* the scene's camera as Scene::SetCamera was last given one of ours */

static volatile u64 g_head_us; /* a head camera was updated */
static volatile u32 g_delay_us = 30000; /* from reading the head to its picture on the panel */

/* ---------------------------------------------------------------- the headset */
/* A check that only looks (g_dc.record == DC_LOOK): the cameras as for a head that sits still in the seat, PS VR2 left
 * off, every frame left as the game made it. */
int dc_tracking(void) { return g_dc.record == DC_LOOK || vr2_tracking_live(); }

static float eye_distance(void) { return g_vr.ipd >= 0.05f && g_vr.ipd <= 0.08f ? g_vr.ipd : 0.063f; }

/* PS VR2's field of view and a little more each way: the head turns on until the picture is shown */
void dc_view_of(struct dc_view *v) {
  const struct hmd_fov *t = vr_title_fov();
  float x = t ? dc_max(t->tan_out, t->tan_in) : 0, y = t ? dc_max(t->tan_top, t->tan_bottom) : 0;
  if (!(x > 0.8f && x < 3) || !(y > 0.8f && y < 3))
    x = 1.8418f, y = 1.3290f; /* measured 10-31 */
  v->tx = x * 1.06f, v->ty = y * 1.09f;
}

static volatile u32 g_head_busy; /* one thread reads the head at a time */

/* The tracker counts as live only once its answers have changed several times in a row (vr2_head_pose), and the cameras
 * ask it only when it is live: so our frame thread asks until then. Without that nobody ever did, and the race stayed a
 * flat picture (console, 12-28: "0 tracker reads"). */
static void wake_the_tracker(u64 now) {
  static u64 next;
  if (dc_tracking() || now < next || __atomic_exchange_n(&g_head_busy, 1, __ATOMIC_ACQUIRE))
    return;
  next = now + 8000;
  struct tracked h;
  vr_get_pose(1, now + g_delay_us, &h);
  __atomic_store_n(&g_head_busy, 0, __ATOMIC_RELEASE);
}

/* The head for a frame the game sets up now, from the seat; 0 while PS VR2 doesn't track yet. Every camera of one
 * update gets the same. */
static int head_now(u64 now, struct pose *out) {
  static volatile u32 seq;
  static struct {
    u64 t;
    struct pose p;
  } kept;
  if (!dc_tracking())
    return 0;
  if (g_dc.record == DC_LOOK) {
    memset(out, 0, sizeof *out);
    out->pos[2] = DC_SEAT_Z, out->rot[3] = 1;
    return 1;
  }
  for (int tries = 0; tries < 2000; tries++) {
    const u32 s = __atomic_load_n(&seq, __ATOMIC_ACQUIRE);
    if (s & 1)
      continue;
    const u64 t = kept.t;
    *out = kept.p;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&seq, __ATOMIC_RELAXED) != s)
      continue;
    if (t && now >= t && now - t < 4000)
      return 1;
    if (__atomic_exchange_n(&g_head_busy, 1, __ATOMIC_ACQUIRE)) { /* another thread reads it now */
      if (t && now - t < 100000)
        return 1;
      continue;
    }
    struct tracked h;
    static struct dc_steady steady;
    static const float k_amount[3] = {0, 0.35f, 1};
    vr_get_pose(1, now + g_delay_us, &h);
    struct dc_quat q;
    struct pose p;
    dc_steady_step(&steady, now, h.pose.pos, h.pose.rot, k_amount[(u32)setting(VRSET_STEADY) % 3], p.pos, &q);
    p.rot[0] = q.x, p.rot[1] = q.y, p.rot[2] = q.z, p.rot[3] = q.w;
    __atomic_store_n(&seq, s + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    kept.t = now, kept.p = p;
    __atomic_store_n(&seq, s + 2, __ATOMIC_RELEASE);
    __atomic_store_n(&g_head_busy, 0, __ATOMIC_RELEASE);
    *out = p;
    return 1;
  }
  return 0;
}

/* how long a head takes from here to the panel: seen from the frames, and 12 ms for Hmd2 and the panel */
void dc_delay_seen(u64 pose_us, u64 handed_us) {
  if (handed_us <= pose_us || handed_us - pose_us > 200000)
    return;
  s32 want = (s32)(handed_us - pose_us) + 12000, is = (s32)g_delay_us;
  want = want < 20000 ? 20000 : want > 60000 ? 60000 : want;
  g_delay_us = (u32)(is + (want - is) / 16);
}

static void want_now(struct dc_want *w) {
  w->seat[0] = -0.01f * setting(VRSET_SEATSIDE), w->seat[1] = 0, w->seat[2] = 0.01f * setting(VRSET_SEATAHEAD);
  /* only looking, the TV gets the game's own frames: from between the eyes, but for the two that are recorded */
  w->ipd = setting_now(VRSET_EYEWAY) == 1 || (g_dc.record == DC_LOOK && !dc_recording()) ? 0 : eye_distance();
  w->horizon = setting(VRSET_HORIZON) >= 1;
}

static float aspect(void) {
  float a = *(const volatile float *)(g_dc.base + DC_ASPECT);
  return a > 0.5f && a < 4 ? a : 1.7778f;
}

static struct dc_call *note_call(const struct dc_call *c) {
  struct dc_call *to = &g_call[g_ncall++ % DC_CALLS];
  *to = *c;
  return to;
}

/* ---------------------------------------------------------------- the driver's head camera */
void dc_head_hook(struct dc_regs *r) {
  float *cam = (float *)r->r15;
  const u64 now = now_us();
  struct pose h;
  if (dc_race_part() == DC_AFTER || !head_now(now, &h))
    return;
  struct dc_want w;
  want_now(&w);
  struct dc_quat q;
  float d[3];
  dc_from_seat(&h, &q, d);
  struct dc_call c;
  memset(&c, 0, sizeof c);
  c.head = h;
  dc_lock(&g_lock);
  dc_drive_head(dc_state_of(g_state, cam), now, cam, q, d, &w, &c);
  note_call(&c);
  dc_unlock(&g_lock);
  g_head_us = now;
}

/* ---------------------------------------------------------------- the cameras fixed to the car, or behind it */
void dc_base_hook(struct dc_regs *r) {
  const u64 cam = r->r12, now = now_us(), is = *(const u64 *)cam - g_dc.base;
  if (is != DC_CAMERA_FIXED && is != DC_CAMERA_BEHIND)
    return; /* one beside the track, a menu's: what it sees goes on the still screen */
  if (dc_race_part() != DC_RACING)
    return; /* a film of the race: these change every few seconds */
  const float *m = (const float *)(cam + 0x10);
  dc_lock(&g_lock);
  u32 at = 0;
  for (u32 i = 0; i < 8; i++) {
    if (g_base[i].camera == cam) {
      at = i;
      break;
    }
    if (g_base[i].t < g_base[at].t)
      at = i;
  }
  g_base[at].camera = cam, g_base[at].t = now;
  memcpy(g_base[at].pos, m + 12, 12);
  dc_unlock(&g_lock);
}

/* one of them is here (they shake after they are noted) */
static int base_at(const float *pos, u64 now) {
  for (u32 i = 0; i < 8; i++) {
    const float d[3] = {pos[0] - g_base[i].pos[0], pos[1] - g_base[i].pos[1], pos[2] - g_base[i].pos[2]};
    if (g_base[i].t && now - g_base[i].t < RECENT_US && dc_dot(d, d) < 0.15f * 0.15f)
      return 1;
  }
  return 0;
}

/* the game's own call for one shake of a camera's, and how much of it stays */
void dc_shake_hook(struct dc_regs *r) {
  void **shake = (*(void ****)(r->r12 + 0x78))[r->rbx];
  float *m = (float *)r->r15, was[16];
  memcpy(was, m, sizeof was);
  ((void (*)(void *, float *))((void **)*shake)[2])(shake, m);
  const float k = dc_tracking() ? setting(VRSET_SHAKE) : 1;
  if (k >= 1)
    return;
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 3; j++)
      m[i * 4 + j] = was[i * 4 + j] + (m[i * 4 + j] - was[i * 4 + j]) * k;
  for (int i = 0; i < 3; i++) /* a little of a turn: between the two, made a turn again */
    dc_unit(m + i * 4);
}

/* ---------------------------------------------------------------- what is left out, what is drawn */
/* The head camera's update a camera at `pos` comes from. The game turns it on for a moment after the hook (1-4
 * degrees, seen on PC): its axes are put back from this. */
static int head_call_at(const float *pos, u64 now, struct dc_call *out) {
  int best = -1;
  float near = 0.0005f * 0.0005f;
  for (int i = 0; i < DC_CALLS; i++) {
    const struct dc_call *c = &g_call[i];
    if (!c->t || !c->camera || c->t > now || now - c->t > 80000)
      continue;
    const float d[3] = {pos[0] - c->pos[0], pos[1] - c->pos[1], pos[2] - c->pos[2]}, far = dc_dot(d, d);
    if (far < near || (far == near && best >= 0 && c->t > g_call[best].t))
      best = i, near = far;
  }
  if (best < 0)
    return 0;
  *out = g_call[best];
  return 1;
}
static void put_axes(float *world, const struct dc_call *c) { /* left, up, forward into right, up, back */
  for (int i = 0; i < 3; i++)
    for (int k = 0; k < 3; k++)
      world[i * 4 + k] = (i == 1 ? 1.0f : -1.0f) * c->axes[i * 3 + k];
}
/* a camera fixed to the car with its horizon levelled, when the player wants that in every view */
static void level(float *world, u64 now) {
  float car[12], flat[3][3];
  if (setting(VRSET_HORIZON) < 2)
    return;
  for (int k = 0; k < 4; k++)
    car[k] = -world[k], car[4 + k] = world[4 + k], car[8 + k] = -world[8 + k];
  if (!dc_level_car(&g_level, now, car, flat))
    return;
  for (int k = 0; k < 3; k++)
    world[k] = -flat[0][k], world[4 + k] = flat[1][k], world[8 + k] = -flat[2][k];
}

/* Camera::Set: rsi the camera's world, rdx its projection and planes. The game's own are left as they are, it gets
 * copies (it reads them before it returns). */
void dc_cull_hook(struct dc_regs *r) {
  static struct cull {
    float world[16], block[0x110 / 4];
  } __attribute__((aligned(16))) copies[32];
  static u32 next;
  const float *world = (const float *)r->rsi, *block = (const float *)r->rdx;
  if (!world || !block || !dc_tracking() || !dc_main_shape(block, aspect()))
    return;
  const u64 now = now_us();
  struct cull *o = &copies[__atomic_fetch_add(&next, 1, __ATOMIC_RELAXED) % 32];
  float turn[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  struct dc_call c;
  struct pose h;
  memcpy(o->world, world, sizeof o->world);
  dc_lock(&g_lock);
  const int head = head_call_at(world + 12, now, &c), fixed = !head && base_at(world + 12, now);
  if (fixed)
    level(o->world, now);
  dc_unlock(&g_lock);
  if (head) {
    put_axes(o->world, &c);
  } else if (fixed && head_now(now, &h)) {
    struct dc_quat q;
    float d[3];
    dc_from_seat(&h, &q, d);
    dc_rows(q, turn); /* the scene hook turns this camera after its planes are made */
  } else {
    return;
  }
  struct dc_view v;
  dc_view_of(&v);
  memcpy(o->block, block, sizeof o->block);
  dc_cull_planes(o->block, turn, &v);
  r->rsi = (u64)o->world, r->rdx = (u64)o->block;
}

/* Checks: the rain of a test race (tools/console/dc_race.py). The race's settings are the program's own, which its test
 * scripts only have a copy of: the name of the rain is put there with the game's own string function (the places are
 * DriveClub Recomp's, src/runtime_benchmark.c). */
static void test_rain(void) {
  const u64 g = *(const u64 *)(g_dc.base + 0x1911100), p = g ? *(const u64 *)(g + 0x970) : 0, b = p ? *(const u64 *)(p + 0xf8) : 0;
  if (!b)
    return;
  const u64 name = (*(const u8 *)(b + 0x780) ? b + 8 : b + 0x3b8) + 0x230;
  const char *now = *(const u64 *)(name + 0x20) > 15 ? *(const char *const *)(name + 8) : (const char *)(name + 8);
  u32 i = 0;
  while (now[i] && now[i] == g_dc.rain[i])
    i++;
  if (now[i] == g_dc.rain[i])
    return;
  static u32 n;
  LOG_FIRST(n, 8, "dc128: a test race: the rain was \"%s\", now \"%s\"", now, g_dc.rain);
  ((void (*)(u64, const char *))(g_dc.base + 0xe978b0))(name, g_dc.rain);
}

/* Scene::SetCamera: rsi the camera (Camera::Set made it), of which it reads 0x3f0 bytes and keeps none. */
#define CAMERA_BYTES 0x3f0
void dc_scene_hook(struct dc_regs *r) {
  static struct scene {
    float f[(CAMERA_BYTES + 15) / 16 * 4];
  } __attribute__((aligned(16))) copies[32];
  static u32 next;
  const float *in = (const float *)r->rsi;
  if (g_dc.rain[0])
    test_rain();
  if (!in || !dc_tracking() || !dc_main_shape(in + 16, aspect()))
    return;
  const u64 now = now_us();
  struct dc_call c;
  struct pose h;
  dc_lock(&g_lock);
  const int head = head_call_at(in + 12, now, &c), fixed = !head && base_at(in + 12, now);
  dc_unlock(&g_lock);
  if (!head && (!fixed || !head_now(now, &h)))
    return; /* a menu's, a replay's */
  struct scene *o = &copies[__atomic_fetch_add(&next, 1, __ATOMIC_RELAXED) % 32];
  memcpy(o->f, in, CAMERA_BYTES);
  struct dc_view v;
  dc_view_of(&v);
  dc_set_projection(o->f + 16, &v);
  if (head)
    put_axes(o->f, &c);
  dc_lock(&g_lock);
  if (!head) {
    memset(&c, 0, sizeof c);
    c.head = h;
    /* the scene can take the same camera twice in a frame: the same eye then. A car standing still keeps its camera
     * from frame to frame, so the time tells too. */
    struct dc_want w;
    struct dc_quat q;
    float d[3];
    want_now(&w);
    dc_from_seat(&h, &q, d);
    if (now - g_turns.t >= 3000 || memcmp(g_turns.world, in, sizeof g_turns.world) != 0)
      g_turns.eye ^= 1;
    memcpy(g_turns.world, in, sizeof g_turns.world);
    g_turns.t = now;
    level(o->f, now);
    dc_vehicle_view(o->f, q, d, &w, w.ipd > 0 ? g_turns.eye : -1, now, &c);
    note_call(&c);
  }
  g_shown.t = now, g_shown.call = c, g_shown.z22 = o->f[16 + 10], g_shown.z32 = o->f[16 + 14];
  dc_unlock(&g_lock);
  r->rsi = (u64)o->f;
}

int dc_calls(struct dc_call out[DC_CALLS]) {
  const u64 now = now_us();
  int n = 0;
  dc_lock(&g_lock);
  memcpy(out, g_call, sizeof g_call);
  dc_unlock(&g_lock);
  for (int i = 0; i < DC_CALLS; i++)
    n += out[i].t && now - out[i].t < 500000;
  return n;
}

int dc_in_car(u64 now) {
  const u64 t = *(volatile u64 *)&g_shown.t;
  return t && (now < t || now - t < RECENT_US);
}

/* ---------------------------------------------------------------- the field of view the game asks for */
/* Every camera of the game's is as wide as its angle times one number. While the player drives it covers the headset
 * (what the game sizes by it, detail and lights among them, is right then; each eye's own extents are put in by the
 * scene hook); in the menus it is the game's own again. The number is in the program's read-only part, so the payload
 * writes it, and it may take its time: a thread of its own. */
#define COCKPIT_VFOV 60.18f /* the head camera's own angle, degrees */
static volatile float g_fov_want;
static void *fov_thread(void *arg) {
  (void)arg;
  while (g_shared.cmd != CMD_QUIT) {
    sceKernelUsleep(20000);
    const float want = g_fov_want, is = *(const volatile float *)(g_dc.base + DC_FOV);
    if (!(want > 0) || dc_abs(want - is) < 1e-4f || !(is > 0.1f && is < 2))
      continue;
    const int rc = agent_patch(g_dc.base + DC_FOV, (const void *)&want, (const void *)&is, 4);
    static u32 n;
    LOG_FIRST(n, 8, "dc128: field of view: every camera's angle times %f (was %f) -> %d", (double)want, (double)is, rc);
    if (rc)
      sceKernelUsleep(1000000);
  }
  return 0;
}

void dc_game_tick(u64 now) {
  static u64 last;
  static u32 centred;
  wake_the_tracker(now);
  if (dc_in_car(now) || (g_head_us && now - g_head_us < RECENT_US && dc_tracking())) {
    struct dc_view v;
    dc_view_of(&v);
    last = now;
    g_fov_want = 0.5f * (2 * dc_atan(v.ty) * DC_DEG + 4) / COCKPIT_VFOV;
    if (!centred && dc_in_car(now)) { /* the first time in the car: where the player sits now is the driver's seat */
      centred = 1;
      vr_request_recenter("in the car for the first time");
    }
  } else if (last && now - last > 1000000) {
    g_fov_want = 0.5f;
  }
}

/* ---------------------------------------------------------------- the pad, the start */
/* each scePadRead sample of the player's pad (vr.c) */
void dc128_pad(u8 *sample) {
  static struct dc_touch touch;
  static struct dc_view_button view;
  if (!dc_on())
    return;
  const u64 now = now_us();
  dc_view_button_step(&view, (u32 *)sample, menu_open(), now);
  dc_steer(sample, now);
  if (!dc_touch_step(&touch, sample, now))
    return;
  vr_request_recenter("the touch pad held");
  if (g_dc.record && g_dc.record != DC_TIMES)
    dc_record_next();
}

#ifndef DC_NO_SCREEN_OVER
#define DC_NO_SCREEN_OVER 0 /* (the tests come back from it) */
#endif
static int dc_no_screen_over(void) { return DC_NO_SCREEN_OVER; }

int dc_thread(void *(*fn)(void *), size_t stack, const char *name) {
  u8 attr[64], thr[16];
  scePthreadAttrInit(attr);
  scePthreadAttrSetstacksize(attr, stack);
  const int rc = scePthreadCreate(thr, attr, fn, 0, name);
  scePthreadAttrDestroy(attr);
  if (rc)
    LOG("dc128: thread %s -> 0x%x", name, rc);
  return rc;
}

void dc128_boot(void) {
  g_dc.neo = !sceKernelIsNeoMode ? 0 : sceKernelIsNeoMode() == 1 ? DC_NEO_PRO : DC_NEO_BASE; /* the payload goes by this (driveclub.c) */
  if (!g_dc.on) { /* the payload has told the player */
    LOG("dc128: this DRIVECLUB isn't the 1.28 known here: it plays as it is");
    return;
  }
  LOG("dc128: DRIVECLUB 1.28, image at 0x%lx, 60 fps %s, reset timer %s", g_dc.base,
      g_dc.fps60 == 2 ? "already in the game" : g_dc.fps60 ? "on" : "off", g_dc.noreset ? "off" : "as it is");
  dc_gpu_memory();
}

/* A graphics chip that waits for what can't come takes the whole console down a minute later (12-28, a Pro start without its
 * changes: 70 s from the first "GPU Timeout" in the console's log to the end). So the game closes before that, the way a PS4
 * game closes itself. */
void dc_close(const char *why) {
  LOG("dc128: %s (%s): the game closes instead of hanging the console", why,
      g_dc.neo == DC_NEO_PRO ? g_dc.pro ? "as on a PS4 Pro" : "as on a PS4 Pro, without what it needs there" : "as on a PS4");
  sceKernelUsleep(200000); /* (the log's own thread writes it) */
  if (sceSystemServiceLoadExec)
    sceSystemServiceLoadExec("exit", 0);
  while (!dc_no_screen_over())
    sceKernelUsleep(1000000);
}

/* The game never looks at this answer: it would hand its frames over all the same. */
void dc128_no_screen(s32 rc) {
  if (tgovr_hdr.module != MODULE_DC128)
    return;
  LOG("dc128: RegisterBuffers -> 0x%x", rc);
  dc_close("the console refused the display buffers");
}

/* Our threads, from the game's first frame on. Not at the start: the payload runs dc128_boot on the game's halted thread
 * and holds the game by its stops, and a second thread's stop there was taken for the end of it (12-28, a crash at the
 * game's entry point). */
void dc_threads(void) {
  static volatile u32 started;
  if (!dc_on() || __atomic_exchange_n(&started, 1, __ATOMIC_ACQ_REL))
    return;
  dc_thread(fov_thread, 64 * 1024, "TGOVR dc fov");
  dc_gpu_start();
}
