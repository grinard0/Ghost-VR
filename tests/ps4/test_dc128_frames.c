// SPDX-License-Identifier: GPL-3.0-or-later
// DRIVECLUB's frames on the host (ps4/agent/dc128_gpu.c with dc128.c's cameras and ps4/gpu/dc128.c's passes): frames made
// up as the game makes them, its scene ray traced, handed to the module's submit hook, and what the hook sends on run on
// a small stand-in for the GPU: registers, draws with their targets and blending, compute passes, labels, clocks. Then
//   - the TV's picture is the one the game's own commands give; with the eyes drawn in turn, always the left one's,
//   - the headset's slot holds the scene without its HUD, the HUD is whole in a picture of its own,
//   - the other eye is compared with the scene traced from there,
//   - frames it can't follow, a GPU behind by three frames, a console that says no: the game's frame goes out as it is.
// DC128_PICTURES=<folder>: the pictures are left there (PPM).
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int4 __attribute__((ext_vector_type(4)));
typedef int int8 __attribute__((ext_vector_type(8)));
struct dk;
void dc128_host(int pass, const struct dk *k, int x, int y);

static const void *recorded_at(unsigned long a);
#define DC_AT(a) recorded_at(a)
#define g_lock g_cam_lock
#define DC_NO_SCREEN_OVER 1 /* dc_close comes back */
#include "../../ps4/agent/dc128.c"
void dc_steer(u8 *d, u64 now) { (void)d, (void)now; }
int dc_race_part(void) { return DC_RACING; }
int menu_open(void) { return 0; }
#undef g_lock
#include "../../ps4/agent/dc128_look.c"
#include "../../ps4/agent/dc128_gpu.c"
#include "../../ps4/agent/dc128_pro.c"

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* ---------------------------------------------------------------- the agent around it */
static int g_say;
static char g_last_log[512];
void agent_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_last_log, sizeof g_last_log, fmt, ap);
  va_end(ap);
  if (g_say)
    printf("  log: %s\n", g_last_log);
}
struct vr_state g_vr;
struct agent_shared g_shared;
struct agent_header tgovr_hdr;
vrset_live g_vrset;
static u64 g_now = 10000000;
static u64 clock_now(void) { return g_now; }
static void gpu_on(void);
static int usleep_stub(u32 us) { g_now += us; return 0; }
u64 (*sceKernelGetProcessTime)(void) = clock_now;
int (*sceKernelUsleep)(u32) = usleep_stub;
static int neo_mode(void) { return 1; }
int (*sceKernelIsNeoMode)(void) = neo_mode;
static int g_exits; /* the game closed itself */
static s32 load_exec(const char *path, char *const argv[]) { return g_exits += !strcmp(path, "exit") && !argv, 0; }
s32 (*sceSystemServiceLoadExec)(const char *path, char *const argv[]) = load_exec;
void vr2_nap(u32 us) { g_now += us; }
static int no_thread(void *t, const void *a, void *(*fn)(void *), void *arg, const char *name) { (void)t, (void)a, (void)fn, (void)arg, (void)name; return 0; }
static int attr1(void *a) { (void)a; return 0; }
static int attr2(void *a, size_t n) { (void)a, (void)n; return 0; }
int (*scePthreadCreate)(void *, const void *, void *(*)(void *), void *, const char *) = no_thread; /* its steps are taken here */
int (*scePthreadAttrInit)(void *) = attr1;
int (*scePthreadAttrSetstacksize)(void *, size_t) = attr2;
int (*scePthreadAttrDestroy)(void *) = attr1;
int (*sceKernelMapFlexibleMemory)(void **, size_t, int, int);
int agent_patch(u64 at, const void *b, const void *e, u32 n) { (void)at, (void)b, (void)e, (void)n; return 0; }
static struct pose g_head = {{0, 0, DC_SEAT_Z}, {0, 0, 0, 1}};
int vr2_tracking_live(void) { return 1; }
void vr_get_pose(int hmd, u64 t, struct tracked *out) { (void)hmd, (void)t; memset(out, 0, sizeof *out); out->pose = g_head; }
void vr_request_recenter(const char *why) { (void)why; }
static struct hmd_fov g_fov = {1.8418f, 0.9472f, 1.3290f, 1.3290f};
const struct hmd_fov *vr_title_fov(void) { return &g_fov; }
void vr2_notify(const char *msg) { (void)msg; }
static int g_ticks;
void agent_tick(void) { g_ticks++; }
void perf_ours(u32 us) { (void)us; }
static struct vr_frame g_sub;
static int g_subs;
void vr_submit_frame(const struct vr_frame *f) { g_sub = *f, g_subs++; }

/* ---- memory: everything the module may read is a block it was given ---- */
static struct { u64 at, end; } g_blocks[256];
static int g_nblocks;
static u64 g_taken, g_room = 1u << 30;
static void *block(size_t n) {
  void *p = 0;
  n = (n + 0xffff) & ~(size_t)0xffff;
  if (posix_memalign(&p, 0x10000, n) || g_nblocks == 256)
    exit(2);
  memset(p, 0, n);
  g_blocks[g_nblocks].at = (u64)p, g_blocks[g_nblocks++].end = (u64)p + n;
  return p;
}
void *vr2_dalloc(size_t size, size_t align) {
  (void)align;
  if (g_taken + size > g_room)
    return 0;
  g_taken += size;
  return block(size);
}
void *vr2_dalloc_type(size_t size, size_t align, int type) { (void)type; return vr2_dalloc(size, align); }
static int query(const void *at, int flags, void *info, size_t n) {
  (void)flags, (void)n;
  for (int i = 0; i < g_nblocks; i++)
    if ((u64)at >= g_blocks[i].at && (u64)at < g_blocks[i].end) {
      struct vq q = {g_blocks[i].at, g_blocks[i].end, 0, 3, 0, 0, ""};
      memcpy(info, &q, sizeof q);
      return 0;
    }
  return -1;
}
int (*sceKernelVirtualQuery)(const void *, int, void *, size_t) = query;
static const char *g_where = "";
static void *mine(u64 at, u64 n) { /* the GPU touches only that too */
  for (int i = 0; i < g_nblocks; i++)
    if (at >= g_blocks[i].at && at + n <= g_blocks[i].end)
      return (void *)at;
  printf("FAIL the GPU reads or writes 0x%lx (%lu bytes), nobody's memory: %s\n", (unsigned long)at, (unsigned long)n, g_where);
  exit(1);
}

/* ---------------------------------------------------------------- textures */
#define HIGH ((H + 127) & ~127u) /* a picture's rows, padded: more than any needs but a PS4 Pro's display */
/* A PS4 Pro's display has a tiling of its own: is this one of the pictures drawn in it? */
static u8 *g_display[2], *g_depth, *g_packed, *g_gbuffer, *g_mini, *g_small;
static int is_display(u64 at) { return at == (u64)g_display[0] || at == (u64)g_display[1]; }
static int known_alt(u64 at);
typedef _Float16 f16;
struct tex {
  u8 *at;
  int w, h, pitch, dfmt, nfmt, bytes;
  u32 sel;
};
#define QUICK __attribute__((no_sanitize("address", "undefined"))) /* once a pixel, and what it reads is looked at by mine() */
QUICK static struct tex tex_of(int8 t) {
  static struct { u32 v[8]; struct tex x; } kept[16];
  u32 v[8];
  memcpy(v, &t, 32);
  const u32 k = (v[0] ^ v[1] >> 20 ^ v[0] >> 8) & 15;
  if (!memcmp(kept[k].v, v, 32))
    return kept[k].x;
  struct tex x;
  x.dfmt = v[1] >> 20 & 0x3f, x.nfmt = v[1] >> 26 & 15, x.w = (int)(v[2] & 0x3fff) + 1, x.h = (int)(v[2] >> 14 & 0x3fff) + 1;
  x.pitch = (int)(v[4] >> 13 & 0x3fff) + 1, x.sel = v[3] & 0xfff;
  x.bytes = x.dfmt == 2 ? 2 : 4;
  x.at = mine((((u64)(v[1] & 0xff) << 32) | v[0]) << 8, (u64)x.pitch * (u64)x.h * (u64)x.bytes);
  if (g_dc.pro && x.dfmt == 10 && x.w != 2048) /* (2048: the HUD's picture emptied, every byte of it) */
    CHECK((v[6] >> 24 & 1) == (u32)known_alt((u64)x.at), "%s: %dx%d is read or written in another tiling than it has", g_where, x.w, x.h);
  memcpy(kept[k].v, v, 32), kept[k].x = x;
  return x;
}
QUICK static float4 texel(const struct tex *t, int x, int y) {
  float raw[8] = {0, 1, 0, 0, 0, 0, 0, 1}, o[4];
  if (x < 0 || y < 0 || x >= t->w || y >= t->h)
    return (float4)(0.0f);
  const u8 *p = t->at + ((size_t)y * (size_t)t->pitch + (size_t)x) * (size_t)t->bytes;
  if (t->dfmt == 10)
    for (int i = 0; i < 4; i++)
      raw[4 + i] = (float)p[i] / 255;
  else if (t->dfmt == 2)
    raw[4] = (float)*(const f16 *)p;
  else if (t->dfmt == 4 && t->nfmt == 7)
    raw[4] = *(const float *)p;
  else
    printf("FAIL format %d/%d\n", t->dfmt, t->nfmt), exit(1);
  for (int i = 0; i < 4; i++)
    o[i] = raw[t->sel >> 3 * i & 7];
  return (float4){o[0], o[1], o[2], o[3]};
}
QUICK float4 LOAD_host(int8 t, int x, int y) { struct tex a = tex_of(t); return texel(&a, x, y); }
QUICK int LOADI_host(int8 t, int x, int y) {
  struct tex a = tex_of(t);
  return x < 0 || y < 0 || x >= a.w || y >= a.h ? 0 : *(int *)(a.at + ((size_t)y * (size_t)a.pitch + (size_t)x) * 4);
}
QUICK float4 SAMPLE_host(int8 t, int4 s, float u, float v) {
  (void)s;
  struct tex a = tex_of(t);
  float x = u * (float)a.w - 0.5f, y = v * (float)a.h - 0.5f;
  x = fminf(fmaxf(x, 0), (float)a.w - 1), y = fminf(fmaxf(y, 0), (float)a.h - 1);
  const int x0 = (int)x, y0 = (int)y, x1 = x0 + 1 < a.w ? x0 + 1 : x0, y1 = y0 + 1 < a.h ? y0 + 1 : y0;
  const float fx = x - (float)x0, fy = y - (float)y0;
  return (texel(&a, x0, y0) * (1 - fx) + texel(&a, x1, y0) * fx) * (1 - fy) + (texel(&a, x0, y1) * (1 - fx) + texel(&a, x1, y1) * fx) * fy;
}
/* the scene's small copy, with its smaller ones one after another behind it: 11, 11 and 10 bit floats, no sign */
QUICK static float small_float(u32 v, int mantissa) {
  const u32 m = v & ((1u << mantissa) - 1), e = v >> mantissa & 31;
  return e ? ldexpf(1 + (float)m / (float)(1u << mantissa), (int)e - 15) : ldexpf((float)m / (float)(1u << mantissa), -14);
}
QUICK float4 SAMPLEL_host(int8 t, int4 s, float u, float v, float lod) {
  (void)s;
  u32 d[8];
  memcpy(d, &t, 32);
  int w = (int)(d[2] & 0x3fff) + 1, h = (int)(d[2] >> 14 & 0x3fff) + 1;
  u64 at = (((u64)(d[1] & 0xff) << 32) | d[0]) << 8;
  if ((d[1] >> 20 & 0x3ff) != 0x1c7 || (d[3] >> 16 & 15) < (u32)lod || lod != floorf(lod))
    printf("FAIL the small copy's T#\n"), exit(1);
  for (int i = 0; i < (int)lod; i++)
    at += (u64)w * (u64)h * 4, w /= 2, h /= 2;
  const u32 *p = mine(at, (u64)w * (u64)h * 4);
  const float x = fminf(fmaxf(u * (float)w - 0.5f, 0), (float)w - 1), y = fminf(fmaxf(v * (float)h - 0.5f, 0), (float)h - 1);
  const int x0 = (int)x, y0 = (int)y;
  float4 sum = (float4)(0.0f);
  for (int i = 0; i < 4; i++) {
    const int xi = x0 + (i & 1) < w ? x0 + (i & 1) : x0, yi = y0 + (i >> 1) < h ? y0 + (i >> 1) : y0;
    const float share = (i & 1 ? x - (float)x0 : 1 - x + (float)x0) * (i >> 1 ? y - (float)y0 : 1 - y + (float)y0);
    const u32 c = p[yi * w + xi];
    sum += (float4){small_float(c, 6), small_float(c >> 11, 6), small_float(c >> 22, 5), 1} * share;
  }
  return sum;
}
QUICK void STORE_host(float4 c, int8 t, int x, int y) {
  struct tex a = tex_of(t);
  if (x < 0 || y < 0 || x >= a.w || y >= a.h)
    return;
  u8 *p = a.at + ((size_t)y * (size_t)a.pitch + (size_t)x) * (size_t)a.bytes;
  if (a.dfmt == 10)
    for (int i = 0; i < 4; i++)
      p[i] = (u8)(fminf(fmaxf(c[i], 0), 1) * 255 + 0.5f);
  else if (a.dfmt == 2)
    *(f16 *)p = (f16)c.x;
  else if (a.dfmt == 4 && a.nfmt == 7)
    *(float *)p = c.x;
  else
    memset(p, 0, 4); /* R32_UINT: CLEAR's zeroes */
}
QUICK void UMAX_host(int v, int8 t, int x, int y) {
  struct tex a = tex_of(t);
  u32 *p = (u32 *)(a.at + ((size_t)y * (size_t)a.pitch + (size_t)x) * 4);
  if (x >= 0 && y >= 0 && x < a.w && y < a.h && (u32)v > *p)
    *p = (u32)v;
}

/* ---------------------------------------------------------------- the world: ground, pillars, and the car round the player */
struct eye_cam {
  float pos[3], right[3], up[3], fwd[3], tx, ty, car[12]; /* the car: left, up, forward, place */
};
static float g_time;
static int g_shadow; /* 1: a view from behind the car: its body and the shadow round it go along with the player, the road doesn't */
static int g_glass; /* 1: the windscreen's dotted edge and raindrops on it, and a car driving along ahead: neither is where the depth says */
QUICK static void shade(const float p[3], int what, float out[3]) { /* smooth, so half a pixel's shift is a small difference */
  const float a = what == 1 ? 2.0f : what == 2 || what == 6 ? 6.0f : 25.0f;
  out[0] = 0.45f + 0.25f * sinf(p[0] * a) + 0.1f * sinf(p[2] * a * 0.5f);
  out[1] = 0.45f + 0.25f * sinf(p[2] * a + 1) + 0.1f * sinf(p[1] * a);
  out[2] = 0.35f + 0.2f * sinf((p[0] + p[1] + p[2]) * a * 0.7f) + 0.1f * (float)what;
}
QUICK static int box(const float o[3], const float d[3], const float lo[3], const float hi[3], float *t) {
  float a = 0.02f, b = *t;
  for (int k = 0; k < 3; k++) {
    if (fabsf(d[k]) < 1e-9f) {
      if (o[k] < lo[k] || o[k] > hi[k])
        return 0;
      continue;
    }
    float t0 = (lo[k] - o[k]) / d[k], t1 = (hi[k] - o[k]) / d[k];
    if (t0 > t1) { const float s = t0; t0 = t1, t1 = s; }
    a = fmaxf(a, t0), b = fminf(b, t1);
  }
  if (a > b || a <= 0.021f)
    return 0;
  *t = a;
  return 1;
}
/* the colour (light, 0..1) and distance along the view axis (0: the sky) at view tangents x right, y up */
QUICK static float trace(const struct eye_cam *c, float x, float y, float out[3]) {
  float d[3], best = 1e9f, p[3];
  int what = 0;
  for (int k = 0; k < 3; k++)
    d[k] = c->fwd[k] + x * c->right[k] + y * c->up[k];
  if (d[1] < -1e-6f && -c->pos[1] / d[1] < 400)
    best = -c->pos[1] / d[1], what = 1;
  const float z0 = floorf(c->pos[2] / 12) * 12;
  for (int i = -1; i < 5; i++)
    for (int s = -1; s <= 1; s += 2) {
      const float cx = (float)s * (4.5f + (float)((i + 9) % 3)), cz = z0 + (float)i * 12 + 6;
      const float lo[3] = {cx - 0.4f, 0, cz - 0.4f}, hi[3] = {cx + 0.4f, 5, cz + 0.4f};
      if (box(c->pos, d, lo, hi, &best))
        what = 2;
    }
  /* the car: dashboard, wheel, the pillar beside the windscreen */
  float o2[3], d2[3], r[3] = {c->pos[0] - c->car[9], c->pos[1] - c->car[10], c->pos[2] - c->car[11]};
  for (int k = 0; k < 3; k++)
    o2[k] = dc_dot(r, c->car + 3 * k), d2[k] = dc_dot(d, c->car + 3 * k);
  static const float parts[3][6] = {{-0.9f, 0.5f, 0.75f, 0.9f, 0.82f, 1.3f}, {0.12f, 0.72f, 0.60f, 0.48f, 0.92f, 0.64f}, {0.78f, 0.8f, 0.8f, 0.86f, 1.6f, 0.95f}};
  for (int i = 0; i < 3 && !g_shadow; i++)
    if (box(o2, d2, parts[i], parts[i] + 3, &best))
      what = 3 + i;
  if (g_shadow) {
    const float lo[3] = {-0.9f, 0.3f, 5}, hi[3] = {0.9f, 1.05f, 9}, top_lo[3] = {-0.7f, 1.05f, 6}, top_hi[3] = {0.7f, 1.4f, 8};
    if (box(o2, d2, lo, hi, &best) | box(o2, d2, top_lo, top_hi, &best))
      what = 6;
  }
  if (g_glass) {
    const float lo[3] = {1.6f, 0.3f, 12}, hi[3] = {3.4f, 1.6f, 16}; /* it drives beside us: the same place for the car's own axes */
    if (box(o2, d2, lo, hi, &best))
      what = 6;
    /* a fence's posts beside the road, one a metre: many depths behind the windscreen's pillar */
    const float t = (4 - c->pos[0]) / d[0], pz = c->pos[2] + t * d[2], py = c->pos[1] + t * d[1];
    if (fabsf(d[0]) > 1e-6f && t > 0.02f && t < best && t < 60 && py > 0 && py < 2.4f && pz - floorf(pz) < 0.3f)
      best = t, what = 2;
  }
  if (!what)
    out[0] = 0.35f + 0.1f * y, out[1] = 0.5f + 0.1f * y, out[2] = 0.8f;
  else {
    const float *from = what >= 3 ? o2 : c->pos, *along = what >= 3 ? d2 : d;
    for (int k = 0; k < 3; k++)
      p[k] = from[k] + best * along[k];
    shade(p, what, out);
    if (what == 1) /* the road's pattern fades with the distance, as a game's smaller textures do */
      for (int k = 0; k < 3; k++)
        out[k] = 0.42f + (out[k] - 0.42f) / (1 + best * best * (1 / 100.0f));
    if (what == 1 && g_shadow) {
      float at[3];
      for (int k = 0; k < 3; k++)
        at[k] = o2[k] + best * d2[k];
      const float tooth = at[0] * 3 - floorf(at[0] * 3) < 0.5f ? 0.25f : 0; /* its edge has teeth, as a bumper's */
      if (fabsf(at[0]) < 1.1f && at[2] > 4.4f - tooth && at[2] < 9.5f)
        for (int k = 0; k < 3; k++)
          out[k] *= 0.35f;
    }
  }
  const float t = (1.0f - o2[2]) / d2[2]; /* the glass, 1 m ahead of the car's middle: it writes no depth */
  if (g_glass && d2[2] > 0.05f && t < (what ? best : 1e9f)) {
    const float gx = o2[0] + t * d2[0], gy = o2[1] + t * d2[1];
    if (fabsf(gx) < 0.75f && gy > 0.82f && gy < 1.6f) {
      const float pitch = gy > 1.45f ? 0.04f : 0.09f, cx = (floorf(gx / pitch) + 0.5f) * pitch, cy = (floorf(gy / pitch) + 0.5f) * pitch;
      const float r = hypotf(gx - cx, gy - cy) / pitch;
      if (gy > 1.45f && r < 0.36f)
        out[0] = out[1] = out[2] = 0.02f; /* the dots */
      else if (gy <= 1.45f && r < 0.14f)
        for (int k = 0; k < 3; k++)
          out[k] = 0.4f * out[k] + 0.55f; /* the drops */
    }
  }
  return what ? best : 0;
}

/* ---------------------------------------------------------------- the console's GPU */
/* what the game's draws do is said in their pixel shader's user data */
enum { DRAW_SCENE = 0x5c1, DRAW_COMPOSITE, DRAW_RECT, DRAW_UNPACK };
static struct eye_cam g_scene_cam; /* what the frame being drawn shows */
static float *g_scene;             /* its colours, encoded */
#define SHADOWS 0x5004180000ull /* the shadows' picture, unpacked the same way */
static float *g_scene_z;           /* its depth, before the game has it unpacked */
static u32 g_cx[0x400], g_sh[0x400];
static u64 g_gpu_clock = 5000000;
static int g_draws_run, g_passes_run;
QUICK static float enc(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * powf(v, 1 / 2.4f) - 0.055f; }
QUICK static float dec(float v) { return v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f); }
QUICK static float factor(u32 f, float sa, float da) {
  switch (f) {
  case 0: return 0;
  case 1: return 1;
  case 4: return sa;
  case 5: return 1 - sa;
  case 6: return da;
  case 7: return 1 - da;
  default: printf("FAIL blend factor %u\n", f), exit(1);
  }
}
static int known_alt(u64 at) {
  for (u32 i = 0; i < SLOTS; i++)
    if (at == (u64)g.slot[i].hudpic)
      return 1;
  return is_display(at);
}
QUICK static void put_pixel(u64 base, int x, int y, const float rgba[4]) { /* CB_COLOR0 with its blending, 8-bit targets */
  const u32 info = g_cx[CX_CB_COLOR(0) + CB_INFO], b = g_cx[CX_CB_BLEND0], mask = g_cx[CX_CB_TARGET_MASK] & 15;
  const int light = (info >> 8 & 7) == 6, swap = info >> 11 & 3;
  u8 *p = (u8 *)base + ((size_t)y * W + (size_t)x) * 4;
  float was[4], now[4];
  static const int k_swap[4] = {2, 1, 0, 3};
  for (int i = 0; i < 4; i++) {
    was[i] = (float)p[swap ? k_swap[i] : i] / 255;
    if (light && i < 3)
      was[i] = dec(was[i]);
  }
  for (int i = 0; i < 4; i++) {
    now[i] = rgba[i];
    if (b >> 30 & 1) {
      const int alpha = i == 3 && (b >> 29 & 1);
      const u32 fs = alpha ? b >> 16 & 31 : b & 31, fd = alpha ? b >> 24 & 31 : b >> 8 & 31;
      if ((alpha ? b >> 21 & 7 : b >> 5 & 7) != 0)
        printf("FAIL blend op\n"), exit(1);
      now[i] = rgba[i] * factor(fs, rgba[3], was[3]) + was[i] * factor(fd, rgba[3], was[3]);
    }
    now[i] = fminf(fmaxf(now[i], 0), 1);
    if (light && i < 3)
      now[i] = enc(now[i]);
    if (mask >> i & 1)
      p[swap ? k_swap[i] : i] = (u8)(now[i] * 255 + 0.5f);
  }
}
/* the GPU's own time: what each step takes, the wait for the screen, a whole frame's work (0: as the steps come) */
static u64 g_tick = 100000, g_screen_wait, g_scene_ticks;
static u32 *g_screen_label;
static int g_no_pictures; /* only its time counts */
/* a frame's wait for the screen: once, and before anything is drawn into the display buffer */
static struct { u32 n, draws, scene, touched; } g_waits; /* draws, scene: those done before it */
QUICK static void draw(void) {
  g_waits.draws += !g_waits.n, g_waits.scene += !g_waits.n && g_sh[SH_PS + 4 + 8] == DRAW_SCENE;
  if (is_display((u64)g_cx[CX_CB_COLOR(0)] << 8) && CB_MODE(g_cx[CX_CB_CONTROL]) != 0)
    g_waits.touched += !g_waits.n;
  if (g_no_pictures) {
    if (g_sh[SH_PS + 4 + 8] == DRAW_COMPOSITE)
      g_gpu_clock += g_scene_ticks;
    return;
  }
  const u32 *u = g_sh + SH_PS + 4 + 8;
  const u64 target = (u64)g_cx[CX_CB_COLOR(0)] << 8;
  g_draws_run++;
  if (g_dc.pro && target && u[0] != DRAW_SCENE && u[0] != DRAW_UNPACK)
    CHECK(g_cx[CX_CB_COLOR(0) + CB_INFO] >> 31 == (u32)known_alt(target), "a picture is drawn in another tiling than it has");
  if (g_cx[CX_CB_COLOR(0) + CB_INFO] & CB_FAST)
    CHECK(is_display(target), "a note of cleared tiles for a picture that has none");
  if (u[0] == DRAW_SCENE) {
    float *z = g_scene_z;
    if (!g_dc.pro)
      memset(mine((u64)g_cx[CX_DB_Z_READ_BASE] << 8, W * H * 4), 0x7f, W * H * 4); /* packed: no use to a shader */
    const float near = 0.05f;
    for (u32 y = 0; y < H; y++)
      for (u32 x = 0; x < W; x++) {
        float c[3], d = trace(&g_scene_cam, (((float)x + 0.5f) / W * 2 - 1) * g_scene_cam.tx, (1 - ((float)y + 0.5f) / H * 2) * g_scene_cam.ty, c);
        z[y * W + x] = d > 0 ? near / d : 0;
        for (int k = 0; k < 3; k++)
          g_scene[(y * W + x) * 3 + (u32)k] = c[k];
      }
    if (g_dc.pro) /* nothing is ever packed: the game's copy is as good as it */
      memcpy(mine((u64)g_depth, W * H * 4), z, W * H * 4);
  } else if (u[0] == DRAW_UNPACK) {
    CHECK(g_cx[CX_DB_RENDER_CONTROL] & DB_UNPACK, "the depth is unpacked");
    if ((u64)g_cx[CX_DB_Z_READ_BASE] << 8 == SHADOWS)
      return;
    memcpy(mine((u64)g_cx[CX_DB_Z_READ_BASE] << 8, W * H * 4), g_scene_z, W * H * 4);
  } else if (CB_MODE(g_cx[CX_CB_CONTROL]) == 2) { /* cleared tiles written out: only where such a note is kept */
    CHECK(is_display(target), "the clears of a picture that keeps none");
  } else if (u[0] == DRAW_COMPOSITE) {
    mine(target, W * H * 4);
    for (u32 y = 0; y < H; y++)
      for (u32 x = 0; x < W; x++) {
        const float *c = g_scene + (y * W + x) * 3, rgba[4] = {dec(c[0]), dec(c[1]), dec(c[2]), 0.3f};
        const float plain[4] = {c[0], c[1], c[2], 0.3f};
        put_pixel(target, (int)x, (int)y, (g_cx[CX_CB_COLOR(0) + CB_INFO] >> 8 & 7) == 6 ? rgba : plain);
      }
  } else if (u[0] == DRAW_RECT) {
    float c[4];
    memcpy(c, u + 3, 16);
    mine(target, W * H * 4);
    for (u32 y = u[1] >> 16; y < u[2] >> 16; y++)
      for (u32 x = u[1] & 0xffff; x < (u[2] & 0xffff); x++)
        put_pixel(target, (int)x, (int)y, c);
  }
}
static void dispatch(u32 gx, u32 gy) {
  const u64 code = ((u64)(g_sh[SH_CS_PGM + 1] & 0xff) << 40) | (u64)g_sh[SH_CS_PGM] << 8;
  int which = -1;
  for (int i = 0; i < PASSES; i++)
    if (g.code && code == (u64)g.code + g.code_at[i])
      which = i;
  if (which < 0)
    return; /* the game's own */
  const struct dk *k = mine(g_sh[SH_CS_USER] | (u64)g_sh[SH_CS_USER + 1] << 32, 448);
  g_passes_run++;
  if (g_no_pictures)
    return;
  static const char *const names[PASSES] = {"GRAB", "TV", "CLEAR", "SCATTER", "GATHER", "METER"};
  g_where = names[which];
  CHECK(g_sh[SH_CS_THREADS] == 8 && g_sh[SH_CS_THREADS + 1] == 8 && g_sh[SH_CS_THREADS + 2] == 1 && !g_sh[SH_CS_START], "%s: 8x8 groups", g_where);
  CHECK((g_sh[SH_CS_RSRC] & 63) * 4 + 4 >= g.vgprs[which] && (g_sh[SH_CS_RSRC] >> 6 & 15) * 8 + 8 >= g.sgprs[which], "%s: its registers", g_where);
  for (int y = 0; y < (int)gy * 8; y++)
    for (int x = 0; x < (int)gx * 8; x++)
      dc128_host(which, k, x, y);
}
static void run_packets(const u32 *p, u32 n, int gfx) {
  for (u32 i = 0; i < n;) {
    if (PM4_TYPE(p[i]) == 2) {
      i++;
      continue;
    }
    if (PM4_TYPE(p[i]) != 3 || i + PM4_BODY(p[i]) + 1 > n)
      printf("FAIL the GPU hangs on 0x%08x at %u of %u\n", p[i], i, n), exit(1);
    const u32 op = PM4_OP(p[i]), len = PM4_BODY(p[i]) + 1, *b = p + i + 1;
    if (op == OP_SET_CONTEXT_REG || op == OP_SET_SH_REG) {
      u32 *to = op == OP_SET_SH_REG ? g_sh : g_cx;
      if (!gfx && op == OP_SET_CONTEXT_REG)
        printf("FAIL a context register on a compute queue\n"), exit(1);
      for (u32 k = 0; k + 2 < len; k++)
        to[(b[0] & 0x3ff) + k] = b[1 + k];
    } else if (dc_is_draw(op)) {
      if (!gfx)
        printf("FAIL a draw on a compute queue\n"), exit(1);
      draw();
    } else if (op == OP_DISPATCH_DIRECT) {
      dispatch(b[0], b[1]);
    } else if (op == OP_EVENT_WRITE_EOP) { /* gfx only */
      if (!gfx)
        printf("FAIL EVENT_WRITE_EOP on a compute queue\n"), exit(1);
      const u64 at = b[1] | (u64)(b[2] & 0xffff) << 32;
      g_gpu_clock += g_tick;
      if (b[2] >> 29 == 3)
        *(u64 *)mine(at, 8) = g_gpu_clock;
      else
        *(u32 *)mine(at, 4) = b[3];
    } else if (op == OP_RELEASE_MEM) {
      const u64 at = b[2] | (u64)b[3] << 32;
      g_gpu_clock += g_tick;
      if (b[1] >> 29 == 3)
        *(u64 *)mine(at, 8) = g_gpu_clock;
      else
        *(u32 *)mine(at, 4) = b[4];
    } else if (op == OP_WAIT_REG_MEM) {
      const u64 at = b[1] | (u64)b[2] << 32;
      if ((*(u32 *)mine(at, 4) & b[4]) != b[3])
        printf("FAIL the GPU waits for ever: 0x%x, not 0x%x\n", *(u32 *)at, b[3]), exit(1);
      if (at == (u64)g_screen_label || at == (u64)(g_screen_label + 1))
        g_gpu_clock += g_screen_wait, g_waits.n++;
    } else if (op != OP_NOP && op != OP_ACQUIRE_MEM && op != OP_EVENT_WRITE && op != OP_COND_EXEC && op != OP_INDIRECT_BUFFER && op != 0x12 && op != 0x28 && op != 0x2f) {
      printf("FAIL packet 0x%02x\n", op), exit(1);
    }
    i += len;
  }
}
static int g_queue_ready = 1, g_queue_dead;
int gen1_queue_ready(void) { return g_queue_ready; }
int gen1_submit_acb(const u32 *cb, u32 n) {
  g_where = "the other eye";
  mine((u64)cb, n * 4);
  if (!g_queue_dead)
    run_packets(cb, n, 0);
  return 0;
}

/* ---- the console's two submits ---- */
static struct {
  u32 count;
  u32 *dcb[MAX_OUT], n[MAX_OUT], ccb_bytes[MAX_OUT];
  void *ccb[MAX_OUT];
} g_sent[8];
static int g_nsent, g_hold, g_refuse, g_calls;
static u32 g_flip_args[3];
static s32 orig_flip(u32 count, void **dcb, u32 *bytes, void **ccb, u32 *cbytes, u32 vo, u32 index, u32 mode, s64 arg) {
  g_calls++;
  g_flip_args[0] = vo, g_flip_args[1] = index, g_flip_args[2] = (u32)arg, (void)mode;
  /* what the driver checks before it takes a frame, and where it writes the flip */
  for (u32 i = 0; i < count; i++)
    if (!dcb[i] || ((u64)dcb[i] & 3) || !bytes[i] || bytes[i] > 0x3ffffc || (bytes[i] & 3))
      printf("FAIL a buffer the driver refuses: %u: %p, %u bytes\n", i, dcb[i], bytes[i]), exit(1);
  const u32 *tail = (const u32 *)((u8 *)dcb[count - 1] + bytes[count - 1]) - DC_TAIL;
  CHECK(dc_is_tail(tail), "the last buffer ends with the flip's place");
  if (g_refuse)
    return (s32)0x80d11000;
  g_sent[g_nsent].count = count;
  for (u32 i = 0; i < count; i++)
    g_sent[g_nsent].dcb[i] = dcb[i], g_sent[g_nsent].n[i] = bytes[i] / 4, g_sent[g_nsent].ccb[i] = ccb ? ccb[i] : 0, g_sent[g_nsent].ccb_bytes[i] = cbytes ? cbytes[i] : 0;
  g_nsent++;
  if (!g_hold)
    gpu_on();
  return 0;
}
static s32 orig_submit(u32 count, void **dcb, u32 *bytes, void **ccb, u32 *cbytes) { (void)count, (void)dcb, (void)bytes, (void)ccb, (void)cbytes; return 0; }
void *orig_sceGnmSubmitAndFlipCommandBuffers = (void *)orig_flip;
void *orig_sceGnmSubmitCommandBuffers = (void *)orig_submit;
static void gpu_on(void) { /* the oldest frame waiting is drawn */
  if (!g_nsent)
    return;
  g_where = "the game's queue";
  memset(&g_waits, 0, sizeof g_waits);
  for (u32 i = 0; i < g_sent[0].count; i++)
    mine((u64)g_sent[0].dcb[i], g_sent[0].n[i] * 4ull), run_packets(g_sent[0].dcb[i], g_sent[0].n[i], 1);
  CHECK(g_waits.n <= 1 && (!g_waits.n || !g_waits.touched), "%u waits for the screen, %u draws into it before", g_waits.n, g_waits.touched);
  memmove(g_sent, g_sent + 1, sizeof g_sent[0] * (size_t)--g_nsent);
}

/* ---------------------------------------------------------------- the game */
static u32 g_attr[10];
s32 main_port_info(const u32 **attr) { *attr = g_attr; return 0x77; }
static float g_cam_obj[256] __attribute__((aligned(32)));
static u8 *g_cmd; /* its commands, constants, tables, shaders */
static u64 g_shader[5];
#define PARTS 80
struct made_up {
  u32 *dcb[PARTS], *ccb[PARTS];
  void *d[PARTS], *c[PARTS];
  u32 bytes[PARTS], cbytes[PARTS], n;
};
static u32 *g_o;
static void next_part(struct made_up *f) { /* the buffer ends here, the next one begins */
  f->bytes[f->n - 1] = (u32)((u8 *)g_o - (u8 *)f->dcb[f->n - 1]);
  if (f->n == PARTS)
    exit(2);
  g_o = (u32 *)(((u64)g_o + 255) & ~255ull);
  f->dcb[f->n++] = g_o;
}
static void pk(u32 op, u32 n, const u32 *b) {
  *g_o++ = PM4_3(op, n);
  memcpy(g_o, b, n * 4), g_o += n;
}
static void cx(u32 reg, u32 n, const u32 *v) { u32 b[20] = {reg}; memcpy(b + 1, v, n * 4); pk(OP_SET_CONTEXT_REG, n + 1, b); }
static void sh(u32 reg, u32 n, const u32 *v) { u32 b[20] = {reg}; memcpy(b + 1, v, n * 4); pk(OP_SET_SH_REG, n + 1, b); }
static void target(int i, const void *at, u32 info) {
  const int shown = is_display((u64)at) && g_dc.pro; /* (dc_screen_hook) */
  const u32 v[6] = {(u32)((u64)at >> 8), W / 8 - 1, W * (shown ? HIGH : H) / 64 - 1, 0, info | (shown ? 1u << 31 : 0), 10};
  cx(CX_CB_COLOR(i), 6, v);
}
static void vs(int which) { const u32 v[2] = {(u32)(g_shader[which] >> 8), (u32)(g_shader[which] >> 40)}; sh(SH_VS, 2, v); }
static void draw_call(void) { const u32 v[2] = {3, 2}; pk(OP_DRAW_INDEX_AUTO, 2, v); }
static void paint(u32 what, u32 x0, u32 y0, u32 x1, u32 y1, float r, float gr, float b, float a) {
  x0 = x0 * W / 1920, x1 = x1 * W / 1920, y0 = y0 * H / 1080, y1 = y1 * H / 1080; /* said for 1920 x 1080 */
  u32 v[8] = {what, x0 | y0 << 16, x1 | y1 << 16};
  const float c[4] = {r, gr, b, a};
  memcpy(v + 3, c, 16);
  sh(SH_PS + 4 + 8, 8, v);
  draw_call();
}
#define INFO_SRGB (10u << 2 | 6u << 8 | 1u << 11)
#define INFO_PLAIN (10u << 2 | 0u << 8 | 1u << 11)
#define BLEND(s, d) (1u << 30 | (d) << 8 | (s))
static u32 g_info = INFO_SRGB;

/* what the game makes its glow from: the scene in a quarter of its size, in the middle of a texture that is black round it
 * (the game's own: 480x270 in 512x384). Light in the middle that a TV shows, a quarter of it round that; the ones the
 * meter doesn't take are full of something else. */
#define SMALL_W (W / 4 + 32)
#define SMALL_H (H / 4 + 114)
#define SMALL_LEVEL (H / 96 >= 16 ? 3 : H / 96 >= 8 ? 2 : H / 96 >= 4 ? 1 : 0)
static void small_copies(void) {
  u32 *p = (u32 *)g_small;
  int w = SMALL_W, h = SMALL_H;
  for (int i = 0; i < 6; i++, w /= 2, h /= 2)
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        /* which of the 32 x 24 places this is, all of a place alike */
        const float px = (((float)x + 0.5f) / (float)w - 0.5f) * SMALL_W / (W / 4) * 32 + 16, py = (((float)y + 0.5f) / (float)h - 0.5f) * SMALL_H / (H / 4) * 24 + 12;
        const float tx = ((floorf(px) + 0.5f) / 16 - 1) / 0.5f, ty = ((floorf(py) + 0.5f) / 12 - 1) / 0.4f; /* the round area the game measures */
        const u32 e = i != SMALL_LEVEL ? 18 : px < -0.1f || px > 32.1f || py < -0.1f || py > 24.1f ? 0 : hypotf(tx, ty) > 1 ? 17 : hypotf(tx * 1.9523f / (0.5795f * 16 / 9), ty * 1.4486f / 0.5795f) <= 1 ? 15 : 14;
        *p++ = e << 6 | e << 17 | e << 27;
      }
}
#define SMALL_HERE (log2f(1 + 28.0f / 124) - 1) /* 28 of the 124 places the game measures are twice as light */
static float *g_post; /* the last frame's numbers for its glow */

enum { AS_IT_IS, NO_TAIL = 1, COUNTED = 2, UNKNOWN = 4, FAST = 8, NO_CAMERA = 16, MENU = 32, SPLIT = 64, WITH_CCB = 128, LONG = 256, GOES_ON = 512, NO_WAIT = 1024, GLASS = 2048, PLAIN = 4096, CUT_LATE = 8192, SHADOW = 16384, HAIRPIN = 32768, DEEP = 65536 };
/* 2048x4096 on the console, where the scene's depth is 2048x1152 */
static void shadows(void) {
  const u32 three = 0xfff, zinfo = 3 | 1u << 29, size = (W / 8 - 1) | (HIGH * 3 / 8 - 1) << 11, unpack = 0x60, gone = 0;
  const u32 at[4] = {(u32)(SHADOWS >> 8), 0, (u32)(SHADOWS >> 8), 0};
  cx(CX_CB_TARGET_MASK, 1, &three), target(0, 0, 0);
  cx(CX_DB_Z_INFO, 1, &zinfo), cx(CX_DB_Z_READ_BASE, 4, at), cx(CX_DB_DEPTH_SIZE, 1, &size), cx(CX_DB_RENDER_CONTROL, 1, &unpack);
  paint(DRAW_UNPACK, 0, 0, 0, 0, 0, 0, 0, 0);
  cx(CX_DB_RENDER_CONTROL, 1, &gone), cx(CX_DB_Z_INFO, 1, &gone);
}
/* a frame as the game makes it: the camera the block says, into display buffer b. Its parts are those of the recorded
 * ones (12-28, tools/re/dc128_frame.py): the G-buffer, the depth copied and unpacked, light, 20 small ones, the picture's
 * own work and the composite, the HUD. LONG: a race's 60, most of them from before. */
static void make_frame(struct made_up *f, int b, const float *block, int how) {
  memset(f, 0, sizeof *f);
  static int turn;
  u8 *mem = g_cmd + (size_t)(turn++ % 8) * 0x40000;
  float *constants = (float *)(mem + 0x30000);
  u32 *table = (u32 *)(mem + 0x31000);
  const u32 all = 0xf, none = 0, draws = 1u << 4 | 0xccu << 16, writes_out = 2u << 4 | 0xccu << 16;
  const u32 fast = how & FAST ? 1u << 13 : 0;
  f->n = 1, f->dcb[0] = g_o = (u32 *)mem;
  if (block) { /* column major: clip = these times the point */
    const float *w = block, *p = block + 16;
    float m[4][4];
    for (int k = 0; k < 3; k++) {
      m[0][k] = p[0] * w[k] + p[8] * w[8 + k], m[1][k] = p[5] * w[4 + k] + p[9] * w[8 + k];
      m[2][k] = p[10] * w[8 + k], m[3][k] = -w[8 + k];
    }
    for (int r = 0; r < 4; r++)
      m[r][3] = -(m[r][0] * w[12] + m[r][1] * w[13] + m[r][2] * w[14]) + (r == 2 ? p[14] : 0);
    for (int r = 0; r < 4; r++)
      for (int c = 0; c < 4; c++)
        constants[c * 4 + r] = m[r][c];
    memcpy(constants + 108, w + 12, 12);
    /* the last frame's camera, which some draws are given too, a little elsewhere */
    memcpy(constants + 128, constants, 512), constants[128 + 108] += 0.4f;
  }
  /* the camera's constants as the shaders are given them: a buffer of 32 x 16 bytes, fifth to eighth argument */
  const u32 vsharp[4] = {(u32)(u64)constants, (u32)((u64)constants >> 32) | 16u << 16, 32, 0x24fac};
  const u32 before[4] = {(u32)(u64)(constants + 128), vsharp[1], 32, 0x24fac};
  memcpy(table + 8, before, 16);
  u32 user[8] = {(u32)(u64)table, (u32)((u64)table >> 32), 0, 0};
  if (!(how & NO_CAMERA))
    memcpy(user + 4, vsharp, 16);
  const u32 init[2] = {0x68750013, 0};
  pk(OP_NOP, 2, init);
  if (!(how & NO_WAIT)) { /* until this display buffer is off the screen (sceGnmInsertWaitFlipDone) */
    const u64 label = (u64)(g_screen_label + b);
    const u32 wait[6] = {0x13, (u32)label, (u32)(label >> 32), 0, 0xffffffffu, 10};
    pk(OP_WAIT_REG_MEM, 6, wait);
  }
  /* the game's own compute: its registers must come back */
  const u32 cs_start[3] = {0, 0, 0}, cs_threads[3] = {16, 4, 1}, cs_pgm[2] = {0x1234, 0}, cs_rsrc[2] = {0x55, 0x77}, cs_user[4] = {11, 12, 13, 14};
  const u32 groups[4] = {1, 1, 1, 0x41};
  if (!(how & MENU)) {
    for (int i = 0; how & LONG && i < 30; i++) { /* reflections, the mirror */
      const u32 three = 0xfff;
      cx(CX_CB_TARGET_MASK, 1, &three), target(0, g_gbuffer, 12u << 2), vs(0);
      for (int k = 0; k < 60; k++)
        paint(0x999, 0, 0, 0, 0, 0, 0, 0, 0);
      if (i == 29)
        shadows();
      next_part(f);
    }
    const u32 three = 0xfff, zinfo = 3 | 1u << 29, size = (W / 8 - 1) | (HIGH / 8 - 1) << 11;
    const u32 zbase[4] = {(u32)((u64)g_packed >> 8), 0, (u32)((u64)g_packed >> 8), 0}, zcopy[4] = {(u32)((u64)g_depth >> 8), 0, (u32)((u64)g_depth >> 8), 0};
    for (int i = 0; i < 3; i++)
      target(i, g_gbuffer, 12u << 2);
    cx(CX_CB_TARGET_MASK, 1, &three);
    cx(CX_DB_Z_INFO, 1, &zinfo), cx(CX_DB_Z_READ_BASE, 4, zbase), cx(CX_DB_DEPTH_SIZE, 1, &size);
    sh(SH_VS + 4, 8, user), vs(0);
    paint(DRAW_SCENE, 0, 0, 0, 0, 0, 0, 0, 0);
    next_part(f);
    /* the depth copied (a dispatch of the game's) and the copy unpacked */
    const u32 unpack = 0x60, gone = 0, pad[600] = {0x68754000};
    for (int i = 0; i < (how & DEEP ? 5 : 2); i++) /* DEEP: 12 KB into its buffer */
      pk(OP_NOP, 600, pad);
    sh(SH_CS_START, 3, cs_start), sh(SH_CS_THREADS, 3, cs_threads), sh(SH_CS_PGM, 2, cs_pgm), sh(SH_CS_RSRC, 2, cs_rsrc), sh(SH_CS_USER, 4, cs_user);
    pk(OP_DISPATCH_DIRECT, 4, groups);
    cx(CX_CB_TARGET_MASK, 1, &three), target(0, 0, 0);
    cx(CX_DB_Z_INFO, 1, &zinfo), cx(CX_DB_Z_READ_BASE, 4, zcopy), cx(CX_DB_DEPTH_SIZE, 1, &size), cx(CX_DB_RENDER_CONTROL, 1, &unpack);
    if (!g_dc.pro)
      paint(DRAW_UNPACK, 0, 0, 0, 0, 0, 0, 0, 0);
    else /* its function is dc_unpack_hook's (test_dc128.c), called as these commands are made */
      g_pro_depth = (struct dc_depth){(u64)g_depth, zinfo, W, HIGH};
    cx(CX_DB_RENDER_CONTROL, 1, &gone), cx(CX_DB_Z_INFO, 1, &gone);
    next_part(f);
    for (int i = 0; how & LONG && i < 20; i++) {
      pk(OP_NOP, 90, pad), pk(OP_NOP, 600, pad);
      if (i < 12 && i % 3 == 0)
        shadows();
      next_part(f);
    }
    target(1, 0, 0), target(2, 0, 0);
    cx(CX_CB_TARGET_MASK, 1, &all);
    sh(SH_VS + 4, 8, user), vs(0);
    target(0, g_gbuffer, 12u << 2);
    paint(0x999, 0, 0, 0, 0, 0, 0, 0, 0);
  }
  sh(SH_CS_START, 3, cs_start), sh(SH_CS_THREADS, 3, cs_threads), sh(SH_CS_PGM, 2, cs_pgm), sh(SH_CS_RSRC, 2, cs_rsrc), sh(SH_CS_USER, 4, cs_user);
  pk(OP_DISPATCH_DIRECT, 4, groups);
  if (!(how & MENU)) { /* the glow put together, into a picture of its own */
    const u32 three = 0xfff;
    g_post = (float *)(mem + 0x32000);
    for (int i = 0; i < DC_POST_BYTES / 4; i++)
      g_post[i] = i >= DC_POST_GLOW / 4 && i < DC_POST_GLOW / 4 + 24 ? 0.005f + 0.0001f * (float)(i % 24) : 1;
    const u64 small = (u64)g_small, post = (u64)g_post;
    const u32 args[16] = {(u32)(small >> 8), (u32)(small >> 40) | 0x1c7u << 20, (SMALL_W - 1) | (SMALL_H - 1) << 14, 0xfac | 5u << 16 | 9u << 28, 0, 0, 0, 0,
                          0x999, 0, 0, 0, (u32)post, (u32)(post >> 32) | 16u << 16, DC_POST_BYTES / 16, 0x24fac};
    cx(CX_CB_TARGET_MASK, 1, &three), cx(CX_CB_BLEND0, 1, &none), target(0, g_mini, 12u << 2);
    vs(4), sh(SH_PS + 4, 16, args), draw_call();
  }
  /* the composite, and an overlay that belongs to the scene */
  const u32 over = BLEND(4, 5), add = BLEND(4, 1), premul = BLEND(1, 5);
  cx(CX_CB_TARGET_MASK, 1, &all);
  cx(CX_CB_CONTROL, 1, &draws);
  cx(CX_CB_BLEND0, 1, &none);
  target(0, g_display[b], g_info | fast);
  if (how & GOES_ON) /* past its 64 KB: the target is set in the buffer before */
    next_part(f);
  if (!(how & MENU)) {
    sh(SH_VS + 4, 8, user);
    vs(1);
    if (how & CUT_LATE) /* or its shader too, with only the draw in the next */
      next_part(f);
    if (how & COUNTED) {
      const u32 c[4] = {(u32)(u64)constants, (u32)((u64)constants >> 32), 1, 200};
      pk(OP_COND_EXEC, 4, c);
    }
    paint(DRAW_COMPOSITE, 0, 0, 0, 0, 0, 0, 0, 0);
    cx(CX_CB_BLEND0, 1, &over);
    vs(2);
    paint(DRAW_RECT, 300, 200, 420, 260, 0.9f, 0.8f, 0.2f, 0.4f); /* a flare */
  } else { /* a menu's background */
    vs(3);
    paint(DRAW_RECT, 0, 0, 1920, 1080, 0.2f, 0.25f, 0.3f, 1);
    cx(CX_CB_BLEND0, 1, &over);
  }
  if (how & (SPLIT | LONG)) { /* a buffer of its own, which sets all it needs */
    next_part(f);
    cx(CX_CB_TARGET_MASK, 1, &all), cx(CX_CB_CONTROL, 1, &draws), cx(CX_CB_BLEND0, 1, &over);
    target(0, g_display[b], g_info | fast);
  }
  if (how & UNKNOWN) {
    const u32 called[3] = {0x1000, 0, 16};
    pk(OP_INDIRECT_BUFFER, 3, called);
  }
  /* the HUD: a glass panel, text over it, the minimap drawn into a picture of its own, a light added, a bar without blending */
  vs(3);
  paint(DRAW_RECT, 100, 800, 700, 1000, 0.1f, 0.1f, 0.15f, 0.6f);
  paint(DRAW_RECT, 150, 850, 400, 900, 1, 1, 1, 1);
  cx(CX_CB_BLEND0, 1, &none);
  target(0, g_mini, 10u << 2);
  paint(DRAW_RECT, 0, 0, 64, 64, 0, 1, 0, 1);
  target(0, g_display[b], g_info | fast);
  cx(CX_CB_BLEND0, 1, &premul);
  paint(DRAW_RECT, 1500, 100, 1800, 400, 0.05f, 0.3f, 0.05f, 0.5f);
  next_part(f);
  cx(CX_CB_BLEND0, 1, &add);
  paint(DRAW_RECT, 160, 860, 900, 880, 0.5f, 0.1f, 0, 0.5f);
  cx(CX_CB_BLEND0, 1, &none);
  paint(DRAW_RECT, 1000, 1000, 1200, 1010, 0.9f, 0.1f, 0.1f, 1);
  if (fast) { /* what is still marked as cleared is written out, for the TV */
    cx(CX_CB_CONTROL, 1, &writes_out);
    paint(0x999, 0, 0, 0, 0, 0, 0, 0, 0);
    cx(CX_CB_CONTROL, 1, &draws);
  }
  if (!(how & NO_TAIL)) {
    g_o[0] = 0xc03e1000u, g_o[1] = 0x68750777u;
    memset(g_o + 2, 0, (DC_TAIL - 2) * 4);
    g_o += DC_TAIL;
  }
  f->bytes[f->n - 1] = (u32)((u8 *)g_o - (u8 *)f->dcb[f->n - 1]);
  if ((u8 *)g_o > (u8 *)constants)
    printf("the made-up frame is too long\n"), exit(2);
  for (u32 i = 0; i < f->n; i++) {
    f->d[i] = f->dcb[i];
    if (how & WITH_CCB)
      f->ccb[i] = (u32 *)(mem + 0x38000 + i * 0x100), f->c[i] = f->ccb[i], f->cbytes[i] = 64 + i * 4;
  }
}

/* one frame of the race: the car goes on, the head moves, the game sets its cameras and hands its commands over */
static float g_car_z = 100, g_car_x = 0.3f, g_yaw, g_turn; /* where the car is, which way it points and by how many degrees a frame it turns to the right */
static float g_block[0x3f0 / 4] __attribute__((aligned(32)));
static struct dc_call g_call_now;
static void drive(float head_yaw, float head_x, float speed) {
  g_now += 16667;
  g_yaw += g_turn;
  const float sy = sinf(g_yaw / DC_DEG), cy = cosf(g_yaw / DC_DEG);
  g_car_z += speed / 60 * cy, g_car_x += speed / 60 * sy;
  float *car = g_cam_obj + 0x2d0 / 4, *m = g_cam_obj + 0x270 / 4;
  memset(g_cam_obj, 0, sizeof g_cam_obj);
  const float axes[3][3] = {{cy, 0, -sy}, {0, 1, 0}, {sy, 0, cy}};
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++)
      car[i * 4 + j] = m[i * 4 + j] = axes[i][j];
  car[12] = g_car_x, car[13] = 0.1f, car[14] = g_car_z;
  m[12] = g_car_x + 0.35f * cy + 0.1f * sy, m[13] = 0.1f + 1.05f, m[14] = g_car_z - 0.35f * sy + 0.1f * cy;
  g_head.pos[0] = head_x;
  g_head.rot[1] = sinf(head_yaw / DC_DEG / 2), g_head.rot[3] = cosf(head_yaw / DC_DEG / 2);
  struct dc_regs r = {0};
  r.r15 = (u64)g_cam_obj;
  dc_head_hook(&r);
  g_call_now = g_call[(g_ncall - 1) % DC_CALLS];
  memset(g_block, 0, sizeof g_block);
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++)
      g_block[i * 4 + j] = (i == 1 ? 1 : -1) * m[i * 4 + j];
  memcpy(g_block + 12, m + 12, 16);
  float *p = g_block + 16;
  p[5] = 1 / tanf(36 / DC_DEG), p[0] = p[5] / 1.7778f, p[10] = 0, p[11] = -1, p[14] = 0.05f;
  r.rsi = (u64)g_block;
  dc_scene_hook(&r);
  memcpy(g_block, (void *)r.rsi, sizeof g_block);
  if (g_shadow) /* a view from outside the car: no driver's camera */
    g_call[(g_ncall - 1) % DC_CALLS].camera = 0, g_shown.call.camera = 0;
}
static void cam_of(struct eye_cam *c, const float *block, const float car[12]) {
  for (int k = 0; k < 3; k++)
    c->right[k] = block[k], c->up[k] = block[4 + k], c->fwd[k] = -block[8 + k], c->pos[k] = block[12 + k];
  c->tx = 1 / block[16], c->ty = 1 / block[21];
  memcpy(c->car, car, 48);
}
static s32 submit(struct made_up *f, int b, s64 arg) {
  return h_sceGnmSubmitAndFlipCommandBuffers(f->n, f->d, f->bytes, f->cbytes[0] ? f->c : 0, f->cbytes[0] ? f->cbytes : 0, 0x77, (u32)b, 1, arg);
}

/* ---------------------------------------------------------------- pictures looked at */
static void picture(const char *name, const u8 *p, int bgr, int pitch) {
  const char *dir = getenv("DC128_PICTURES");
  char path[512];
  if (!dir)
    return;
  snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
  FILE *f = fopen(path, "wb");
  if (!f)
    return;
  fprintf(f, "P6\n%d %d\n255\n", W, H);
  for (u32 y = 0; y < H; y++)
    for (u32 x = 0; x < W; x++) {
      const u8 *q = p + ((size_t)y * (size_t)pitch + x) * 4;
      fputc(q[bgr ? 2 : 0], f), fputc(q[1], f), fputc(q[bgr ? 0 : 2], f);
    }
  fclose(f);
}
/* how much of picture p is further than `far` (of 255) from the scene seen by c; its mean error */
QUICK static float unlike(const u8 *p, const struct eye_cam *c, int far, float *mean) {
  u32 bad = 0, n = 0;
  double sum = 0;
  for (u32 y = 4; y < H; y += 3)
    for (u32 x = 4; x < W; x += 3) {
      float w[3];
      trace(c, (((float)x + 0.5f) / W * 2 - 1) * c->tx, (1 - ((float)y + 0.5f) / H * 2) * c->ty, w);
      float worst = 0;
      for (int k = 0; k < 3; k++)
        worst = fmaxf(worst, fabsf(w[k] * 255 - (float)p[(y * W + x) * 4 + (u32)k]));
      bad += worst > (float)far, sum += worst, n++;
    }
  *mean = (float)(sum / n);
  return 100.0f * (float)bad / (float)n;
}
/* the true picture, to look at beside a made one */
QUICK static void picture_of(const char *name, const struct eye_cam *c) {
  if (!getenv("DC128_PICTURES"))
    return;
  u8 *p = malloc(W * H * 4);
  for (u32 y = 0; y < H; y++)
    for (u32 x = 0; x < W; x++) {
      float w[3];
      trace(c, (((float)x + 0.5f) / W * 2 - 1) * c->tx, (1 - ((float)y + 0.5f) / H * 2) * c->ty, w);
      for (int k = 0; k < 3; k++)
        p[(y * W + x) * 4 + (u32)k] = (u8)(fminf(fmaxf(w[k], 0), 1) * 255 + 0.5f);
    }
  picture(name, p, 0, W);
  free(p);
}
static void other_side(struct eye_cam *o, const struct eye_cam *c, float metres) {
  *o = *c;
  for (int k = 0; k < 3; k++)
    o->pos[k] += metres * c->right[k];
}

/* ---------------------------------------------------------------- the checks */
#define AT(x, y) (((y) * H / 1080 * W + (x) * W / 1920) * 4) /* a pixel, said for 1920 x 1080 */
static u8 *g_ref[2];
static int near_enough(float a, float b) { return fabsf(a - b) < 1e-3f; }
/* the game's own frame drawn without us, for the TV's picture */
static void reference(const struct made_up *f, int b, u8 *to) {
  static u32 cx_was[0x400], sh_was[0x400];
  memcpy(cx_was, g_cx, sizeof g_cx), memcpy(sh_was, g_sh, sizeof g_sh);
  for (u32 i = 0; i < f->n; i++)
    run_packets(f->dcb[i], f->bytes[i] / 4, 1);
  memcpy(to, g_display[b], W * H * 4);
  memset(g_display[b], 0x55, W * H * 4);
  memcpy(g_cx, cx_was, sizeof g_cx), memcpy(g_sh, sh_was, sizeof g_sh);
}
QUICK static u32 differ(const u8 *a, const u8 *b, int by, int alpha) {
  u32 n = 0;
  for (u32 i = 0; i < W * H * 4; i++)
    n += (alpha || (i & 3) != 3) && abs((int)a[i] - (int)b[i]) > by;
  return n;
}

/* is the TV's picture `left` (RGB, no HUD) wherever the HUD's picture covers nothing? */
QUICK static u32 not_left(const u8 *tv, const u8 *left, const u8 *hud) {
  u32 n = 0;
  for (u32 i = 0; i < W * H * 4; i += 4)
    if (!hud || !(hud[i] | hud[i + 1] | hud[i + 2] | hud[i + 3]))
      n += tv[i] != left[i + 2] || tv[i + 1] != left[i + 1] || tv[i + 2] != left[i];
  return n;
}
static u64 all_bytes(const struct made_up *f) {
  u64 n = 0;
  for (u32 i = 0; i < f->n; i++)
    n += f->bytes[i];
  return n;
}
/* the game's depth is found first: it is looked for in one buffer a frame */
static void find_depth(int how) {
  struct made_up f;
  int i = 0;
  g_depth_at.base = 0, g_depth_look.next = 0, g_depth_look.step = 0;
  for (; i < (how & DEEP ? 90 : 80) && !g_depth_at.base; i++) {
    drive(0, 0, 45), cam_of(&g_scene_cam, g_block, g_call_now.body), make_frame(&f, i & 1, g_block, how), submit(&f, i & 1, i);
    frame_step();
    struct vr_frame h = g_sub;
    dc128_frame(&h);
  }
  CHECK(g_depth_at.base == (u64)g_depth && g_depth_at.w == W && g_depth_at.z_info == (3 | 1u << 29), "the unpacked depth is found after %d frames", i);
}
/* `middle`: both eyes made from a camera between them */
static void a_race(int how, int middle, const char *what) {
  struct eye_cam truth;
  struct made_up f;
  float worst = 0, worst_mean = 0, all_off = 0, all_mean = 0;
  int eyes[2] = {0, 0}, was_eye = -1;
  static u8 *left; /* the left eye's picture of the frame before */
  if (!left)
    left = malloc(W * H * 4);
  g_vrset.n = VRSET_N;
  for (int i = 0; i < VRSET_N; i++)
    g_vrset.v[i] = vrset_defs[i].def;
  g_vrset.v[VRSET_EYEWAY] = how & PLAIN ? DC_EYEWAY_PLAIN : (float)middle, g_vrset.v[VRSET_GLOW] = 0.5f;
  g_glass = !!(how & GLASS), g_shadow = !!(how & SHADOW);
  /* every race from the same moment, whatever ran before it: how much the made eye differs goes with the place and the first eye */
  g_car_z = 100, g_car_x = 0.3f, g_yaw = g_turn = 0;
  if (g_ncall & 1)
    drive(0, 0, 45), g_car_z = 100, g_car_x = 0.3f;
  find_depth(how);
  if (how & DEEP) { /* the search is all of it: it ends further down the road than the others, where the eyes compare differently */
    g_vrset.n = 0;
    return;
  }
  g_turn = how & HAIRPIN ? 1.2f : 0; /* 72 degrees a second */
  for (int i = 0; i < 6; i++) {
    const int b = i & 1;
    drive(8 * sinf((float)i * 0.5f), 0.03f * sinf((float)i * 0.4f), 45);
    cam_of(&g_scene_cam, g_block, g_call_now.body);
    make_frame(&f, b, g_block, how);
    reference(&f, b, g_ref[0]);
    static u8 before[0x40000];
    const u64 all = (u64)((u8 *)f.dcb[f.n - 1] - (u8 *)f.dcb[0]) + f.bytes[f.n - 1];
    memcpy(before, f.dcb[0], all);
    const int subs = g_subs;
    const u32 vr = g_n.vr;
    CHECK(submit(&f, b, 1000 + i) == 0 && g_flip_args[1] == (u32)b && g_flip_args[2] == 1000u + (u32)i, "%s: the flip goes on as asked", what);
    CHECK(!memcmp(before, f.dcb[0], all), "%s: the game's own buffers are never written", what);
    if (how & (LONG | SPLIT)) /* the GPU begins the scene at once: only its first draw into the display buffer waits */
      CHECK(how & NO_WAIT ? !g_waits.n : g_waits.n == 1 && g_waits.scene == 1, "%s: %u waits for the screen, after %u scenes", what, g_waits.n, g_waits.scene);
    if (how & LONG)
      CHECK(f.n >= 55 && g_read_bytes < 24000 && g_read.from + 5 > f.n, "%s: %u of its %u buffers are read, %lu of %lu bytes", what,
            f.n - g_read.from, f.n, (unsigned long)g_read_bytes, (unsigned long)all_bytes(&f));
    CHECK(g_n.vr == vr + 1, "%s: a picture for the eyes (%s)", what, g_last_log);
    CHECK(g_scan.post == (u64)g_post, "%s: the glow's numbers are found", what);
    for (int k = 0; k < DC_POST_BYTES / 4; k++) /* the player's half of it, once, and nothing else of them */
      if (!near_enough(g_post[k] * 1000, (k >= 60 && k < 84 ? (5 + 0.1f * (float)(k % 24)) * (k % 4 < 3 ? 0.5f : 1) : 1000)))
        CHECK(0, "%s: the glow's number %d is %f", what, k, g_post[k]);
    /* the registers after it: what the game's next frame counts on */
    static u32 cx_now[0x400], sh_now[0x400];
    memcpy(cx_now, g_cx, sizeof g_cx), memcpy(sh_now, g_sh, sizeof g_sh);
    CHECK(sh_now[SH_CS_PGM] == 0x1234 && sh_now[SH_CS_THREADS] == 16 && sh_now[SH_CS_USER] == 11 && sh_now[SH_CS_USER + 1] == 12 && sh_now[SH_CS_RSRC] == 0x55, "%s: the game's compute shader is back", what);
    const struct slot *sent = &g.slot[(u64)(g_before.slot - g.slot)];
    if (middle) {
      const u32 far = differ(g_display[b], g_ref[0], 2, 0);
      CHECK(far == 0, "%s: the TV's picture differs in %u bytes", what, far);
    } else if (was_eye >= 0) { /* (its HUD is what the check with a camera between the eyes looks at) */
      const u32 far = not_left(g_display[b], left, sent->hud ? sent->hudpic : 0);
      CHECK(far == 0, "%s: the TV shows the left eye's view of the frame before: %u pixels don't", what, far);
    }
    if (i == 5)
      picture("tv", g_display[b], 1, W);
    g_now += 3000;
    frame_step();
    CHECK(g_subs == subs + 1 && g_sub.layer[0].kind == LAYER_EYES, "%s: handed to the headset", what);
    for (int e = 0; e < 2; e++)
      if (middle || e == g_call_now.eye)
        CHECK(g_meter.at[e] == g_now && g_meter.eye[e].seen && fabsf(g_meter.eye[e].here - SMALL_HERE) < (W == 1920 ? 0.08f : 0.06f), "%s: its light: %f, not %f", what, g_meter.eye[e].here, SMALL_HERE);
    struct vr_frame h = g_sub;
    struct slot *s = &g.slot[(u64)h.flip_arg & 0xff];
    CHECK(dc128_frame(&h) == 0, "%s: taken", what);
    const int eye = s->shot.eye;
    if (middle) {
      CHECK(eye == -1 && h.layer[0].tsharp[0][0] == g.made_t[0][0] && h.layer[0].tsharp[1][0] == g.made_t[1][0], "%s: both eyes made", what);
      for (int e = 0; e < 2; e++) {
        float mean;
        other_side(&truth, &g_scene_cam, e ? 0.0315f : -0.0315f);
        const float off = unlike(g.made[e], &truth, 24, &mean);
        worst = fmaxf(worst, off), worst_mean = fmaxf(worst_mean, mean);
      }
      continue;
    }
    eyes[eye]++, was_eye = eye;
    memcpy(left, eye ? g.made[0] : s->colour, W * H * 4);
    CHECK(eye == g_call_now.eye && s->shot.pose_us == g_call_now.t, "%s: the frame's own camera", what);
    CHECK(near_enough(h.layer[0].uv[0].scale_x, 0.5f / 1.9523f), "%s: how wide it is", what);
    float mean, off = unlike(s->colour, &g_scene_cam, 3, &mean);
    /* the scene alone, but for the flare that belongs to it */
    if (!(how & (COUNTED | UNKNOWN))) /* (these keep it in) */
      CHECK(off < 1, "%s: the scene without its HUD: %f%% differ", what, off);
    CHECK(h.layer[0].tsharp[eye][0] == s->colour_t[0] && h.layer[0].tsharp[!eye][0] == g.made_t[0][0], "%s: the drawn eye's own picture, the other one made", what);
    other_side(&truth, &g_scene_cam, eye ? -0.063f : 0.063f);
    off = unlike(g.made[0], &truth, 24, &mean);
    if (i >= 2)
      worst = fmaxf(worst, off), worst_mean = fmaxf(worst_mean, mean), all_off += off / 4, all_mean += mean / 4;
    if (i == 5 && !how)
      picture_of(eye ? "left_truth" : "right_truth", &truth);
    if (i == 5 && (g_glass || g_shadow))
      picture_of(how & HAIRPIN ? "hairpin_truth" : g_glass ? "glass_truth" : "shadow_truth", &truth);
    if (i == 5)
      picture(g_glass ? "glass_drawn" : eye ? "right_drawn" : "left_drawn", s->colour, 0, W), picture(how & HAIRPIN ? "hairpin_made" : g_glass ? "glass_made" : g_shadow ? "shadow_made" : eye ? "left_made" : "right_made", g.made[0], 0, W), picture("hud", s->hudpic, 1, W);
    if (how & (COUNTED | UNKNOWN))
      continue;
    /* the HUD's own picture: colours, and how much they cover */
    const u8 *q = s->hudpic + AT(650, 980), *t = s->hudpic + AT(200, 855), *e = s->hudpic + AT(900, 500);
    CHECK(s->hud && abs(q[3] - 153) <= 2, "%s: the glass covers 60%%: %d", what, q[3]);
    CHECK(t[0] == 255 && t[3] == 255, "%s: the text covers all: %d %d", what, t[0], t[3]);
    CHECK(!e[0] && !e[1] && !e[2] && !e[3], "%s: nothing where no HUD is", what);
    CHECK(s->hudpic[AT(800, 870) + 3] == 0 && s->hudpic[AT(800, 870) + 2] > 0, "%s: added light covers nothing", what);
    CHECK(s->hudpic[AT(350, 230) + 3] == 0, "%s: the flare isn't the HUD's (%d)", what, s->hudpic[AT(350, 230) + 3]);
    u32 ts[8], sm[4];
    float row[3][4];
    CHECK(dc128_panel(&h, 0, ts, sm, row) == (g_info == INFO_SRGB ? 1 : 2) && ts[0] == s->hud_t[0], "%s: its panel", what);
  }
  g_vrset.n = 0, g_glass = g_shadow = 0, g_turn = g_yaw = 0, g_car_x = 0.3f;
  CHECK(middle || (eyes[0] == 3 && eyes[1] == 3), "%s: the eyes in turns: %d, %d", what, eyes[0], eyes[1]);
  printf("  %s: the made eye differs in %.2f%% of its pixels, %.2f of 255 in the mean\n", what, worst, worst_mean);
  static float plain[2]; /* the same without the made eye's last own picture */
  if (how & PLAIN)
    plain[0] = all_off, plain[1] = all_mean;
  else if (how & GLASS) /* what is on the glass is where this eye has it, not where the scene behind it is */
    CHECK(all_off < plain[0] * 0.92f && all_mean < plain[1] * 0.82f, "%s: the made eye: %.2f%% and %.2f, and %.2f%% and %.2f without", what, all_off, all_mean, plain[0], plain[1]);
  else if (how & SHADOW) /* what goes along with the car over the road is where this frame has it */
    CHECK(worst < 1.3f, "%s: the made eye: %.2f%%", what, worst);
  else if (how & (COUNTED | UNKNOWN)) /* the HUD is moved with what is behind it */
    CHECK(worst < 15 && worst_mean < 9, "%s: the made eye", what);
  else
    CHECK(worst < 2 && worst_mean < 2, "%s: the made eye", what);
}

/* a GPU that finishes nothing from the start: a Pro start closes itself before the console hangs, a PS4's is left alone, and
 * so is a game that has been playing (asleep with the console, its frames are late too) */
static void stuck_at_the_start(void) {
  static struct made_up f;
  const u32 neo = g_dc.neo;
  for (int k = 0; k < 4; k++) {
    CHECK(g_nsent == 0, "nothing on its way");
    g_hold = 1, g_dc.neo = k & 1 ? DC_NEO_PRO : DC_NEO_BASE, g_ever = k >> 1, g_first = 0;
    drive(0, 0, 45);
    make_frame(&f, 0, g_block, 0);
    submit(&f, 0, 300 + k);
    frame_step();
    g_now += 7900000, frame_step();
    CHECK(!g_exits, "not before 8 s");
    g_now += 200000, frame_step();
    CHECK(g_exits == (k == 1), "%s, %s: %s", k & 1 ? "a Pro" : "a PS4", k >> 1 ? "playing" : "at the start", g_exits ? "closed" : "goes on");
    g_exits = 0, g_hold = 0;
    while (g_nsent)
      gpu_on();
    frame_step();
  }
  g_dc.neo = neo, g_ever = 1;
}

/* The record of a start that hangs (dc128_stuck.h): the first frames and queues, what lies at their labels, 3 s on; none
 * when frames finish. DC128_STUCK: a file for tools/re/dc128_stuck.py. */
static void stuck_record(void) {
  static struct made_up f[2];
  static u32 *ring;
  if (!ring)
    ring = block(4096);
  u32 *const label = ring + 512, *const rptr = ring + 1000;
  const u64 at = (u64)label;
  for (int hang = 1; hang >= 0; hang--) {
    CHECK(g_nsent == 0, "nothing on its way");
    memset(&g_stuck, 0, sizeof g_stuck);
    g_dc.stuck = 1, g_hold = 1, g_ever = 0, g_first = 0;
    u32 *o = dc_wait(ring, at, 7);
    dc_stuck_queue(0x38, ring, 256, rptr);
    for (int i = 0; i < 2; i++) {
      drive(0, 0, 45);
      make_frame(&f[i], i, g_block, 0);
      submit(&f[i], i, 400 + i);
      dc_stuck_ding(0x38, (u32)(o - ring));
    }
    frame_step();
    CHECK(!g_stuck.done && g_stuck.submits == 2, "%u submits kept", g_stuck.submits);
    if (!hang) {
      g_hold = 0;
      while (g_nsent)
        gpu_on();
      frame_step();
    }
    g_now += 3100000, frame_step();
    CHECK(g_stuck.done == (u32)hang && g_dc.stuck == (u32)hang, "%s: %s", hang ? "hangs" : "goes on", g_stuck.done ? "a record" : "none");
    if (hang) {
      u32 n[12] = {0}, what, bytes;
      int saw = 0;
      for (u64 k = 16; k + 16 <= g_stuck.at; k += (16 + (u64)bytes + 15) & ~15ull) {
        u64 where;
        memcpy(&what, g_stuck.mem + k, 4), memcpy(&bytes, g_stuck.mem + k + 4, 4), memcpy(&where, g_stuck.mem + k + 8, 8);
        CHECK(what < 12, "a piece %u", what);
        n[what % 12]++;
        saw |= what == 3 && where == (at & ~0xfffull) && !memcmp(g_stuck.mem + k + 16 + (at & 0xfff), label, 4);
      }
      CHECK(!g_stuck.full && n[8] == 2 && n[9] == 2 && n[10] == 1 && n[11] == 1 && n[0] == 1 && n[1] > 4 && n[3] >= 1 && saw,
            "the record: %u submits, %u rung, %u queues, %u rings, %u buffers, %u pages, the queue's label %d", n[8], n[9], n[10], n[11], n[1], n[3], saw);
      FILE *file = getenv("DC128_STUCK") ? fopen(getenv("DC128_STUCK"), "wb") : 0;
      if (file)
        fwrite(g_stuck.mem, 1, g_stuck.at, file), fclose(file);
    }
    g_hold = 0;
    while (g_nsent)
      gpu_on();
    frame_step();
  }
  g_dc.stuck = 0, g_ever = 1;
}

/* frames of another kind go out as they are, or whole onto the still screen */
static void other_frames(void) {
  struct made_up f;
  struct vr_frame h;
  drive(0, 0, 45);
  cam_of(&g_scene_cam, g_block, g_call_now.body);
  /* a menu: no scene; the whole picture with everything on it, on the still screen */
  g_now += 2000000;
  make_frame(&f, 0, 0, MENU);
  reference(&f, 0, g_ref[0]);
  const u32 flat = g_n.flat;
  submit(&f, 0, 1);
  CHECK(g_waits.n == 1 && !g_waits.draws, "a menu: its wait for the screen stays in front");
  CHECK(g_n.flat == flat + 1 && !differ(g_display[0], g_ref[0], 0, 0), "a menu: the TV's picture is untouched");
  frame_step();
  CHECK(g_sub.layer[0].kind == LAYER_SCREEN && g_sub.layer[0].uv[0].scale_x == 1, "a menu: on the still screen");
  h = g_sub;
  const int passes = g_passes_run;
  CHECK(dc128_frame(&h) == 0 && g_passes_run == passes, "a menu: no other eye is made");
  struct slot *s = &g.slot[(u64)h.flip_arg & 0xff];
  u32 far = 0;
  for (u32 i = 0; i < W * H; i++)
    for (int k = 0; k < 3; k++)
      far += abs((int)s->colour[i * 4 + (u32)k] - (int)g_ref[0][i * 4 + 2 - (u32)k]) > 1;
  CHECK(!far, "a menu: whole, HUD and all (%u bytes differ)", far);
  u32 ts[8], sm[4];
  float row[3][4];
  CHECK(dc128_panel(&h, 0, ts, sm, row) == 0, "a menu: no panel");

  /* the HUD left in the picture when the player wants it so */
  g_vrset.n = VRSET_N;
  for (int i = 0; i < VRSET_N; i++)
    g_vrset.v[i] = vrset_defs[i].def;
  g_vrset.v[VRSET_HUD] = 1;
  drive(0, 0, 45);
  cam_of(&g_scene_cam, g_block, g_call_now.body);
  make_frame(&f, 1, g_block, 0);
  reference(&f, 1, g_ref[0]);
  submit(&f, 1, 2);
  frame_step();
  h = g_sub;
  s = &g.slot[(u64)h.flip_arg & 0xff];
  CHECK(h.layer[0].kind == LAYER_EYES && !s->hud, "the HUD in the picture: still for the eyes");
  CHECK(g_waits.n == 1 && !g_waits.draws, "the HUD in the picture: the wait for the screen stays in front");
  CHECK(dc128_frame(&h) == 0 && abs((int)s->colour[AT(200, 855)] - 255) < 2, "the HUD in the picture: it is there");

  /* the HUD off: drawn on the TV, not in the headset */
  g_vrset.v[VRSET_HUD] = 2, g_vrset.v[VRSET_EYEWAY] = 1, g_vrset.v[VRSET_EXPOSURE] = 9; /* and the exposure as in the game: no measure of the light */
  memset(&g_meter, 0, sizeof g_meter);
  drive(0, 0, 45);
  cam_of(&g_scene_cam, g_block, g_call_now.body);
  make_frame(&f, 0, g_block, 0);
  reference(&f, 0, g_ref[0]);
  submit(&f, 0, 3);
  frame_step();
  h = g_sub;
  CHECK(dc128_frame(&h) == 0 && dc128_panel(&h, 0, ts, sm, row) == 0 && differ(g_display[0], g_ref[0], 2, 0) == 0, "the HUD off: only on the TV");
  CHECK(!g_meter.at[0] && !g_meter.at[1] && g_post[62] == 0.005f + 0.0001f * 14, "the game's own exposure and glow: nothing is measured, nothing written");
  g_vrset.n = 0;

  /* no flip's place at the end: a frame the driver would flip another way */
  drive(0, 0, 45);
  make_frame(&f, 1, g_block, NO_TAIL);
  const u32 plain = g_n.plain;
  const int subs = g_subs;
  g_refuse = 0;
  g_calls = 0;
  /* (the stand-in's driver looks for the tail itself: taken out of its checks here) */
  struct out o;
  CHECK(take_frame(&o, f.n, f.d, f.bytes, 0, 0, 1) == 0 && g_n.plain == plain + 1, "no place for the flip: as it is");
  /* a buffer that isn't there */
  void *d[2] = {f.d[0], (void *)0x123450000ull};
  CHECK(take_frame(&o, 2, d, f.bytes, 0, 0, 1) == 0, "memory that can't be read: as it is");
  make_frame(&f, 1, g_block, 0);
  CHECK(take_frame(&o, f.n, f.d, f.bytes, 0, 0, 0xffffffffu) == 0, "a flip to nothing: as it is");
  CHECK(g_subs == subs, "nothing handed over");

  /* a scene without a camera among its composite's arguments: the still screen */
  drive(5, 0, 45);
  cam_of(&g_scene_cam, g_block, g_call_now.body);
  make_frame(&f, 1, g_block, NO_CAMERA);
  const u32 lost = g_n.lost;
  submit(&f, 1, 4);
  frame_step();
  h = g_sub;
  CHECK(g_n.lost == lost + 1 && h.layer[0].kind == LAYER_SCREEN && dc128_frame(&h) == 0, "no camera in its constants: the still screen, and it is counted");

  /* a camera that isn't ours drew the scene (a replay): the still screen */
  g_now += 400000;
  float far_block[0x3f0 / 4];
  memcpy(far_block, g_block, sizeof far_block);
  far_block[12] += 30;
  make_frame(&f, 0, far_block, 0);
  submit(&f, 0, 5);
  frame_step();
  CHECK(g_sub.layer[0].kind == LAYER_SCREEN, "a replay: on the still screen");
  h = g_sub;
  CHECK(dc128_frame(&h) == 0 && !g.own[0] && !g.own[1], "a replay: the eyes' last pictures are let go");
}

/* a GPU that falls behind, a console that refuses, a compute queue that never answers */
static void when_it_goes_wrong(void) {
  struct made_up f[8];
  for (u32 i = 0; i < SLOTS; i++)
    CHECK(g.slot[i].state != DRAWN, "slot %u: nothing on its way", i);
  g_hold = 1;
  const u32 none = g_n.noslot;
  int taken = 0;
  for (int i = 0; i < 6; i++) {
    drive(0, 0, 45);
    make_frame(&f[i], i & 1, g_block, 0);
    const u32 vr = g_n.vr;
    CHECK(submit(&f[i], i & 1, 100 + i) == 0, "six frames waiting: each goes on");
    taken += g_n.vr != vr;
  }
  CHECK(taken >= 2 && taken <= (int)SLOTS && g_n.noslot > none, "%d of them ours, the others the game's own", taken);
  const int subs = g_subs;
  frame_step();
  CHECK(g_subs == subs, "none is handed over before it is drawn");
  cam_of(&g_scene_cam, g_block, g_call_now.body);
  g_hold = 0;
  while (g_nsent)
    gpu_on();
  frame_step();
  CHECK(g_subs == subs + 1, "then only the newest");
  struct vr_frame h = g_sub, old;
  CHECK(dc128_frame(&h) == 0, "and it is taken");
  /* a frame the headset's side comes too late for */
  for (int i = 0; i < 2; i++) {
    old = g_sub;
    drive(0, 0, 45);
    cam_of(&g_scene_cam, g_block, g_call_now.body);
    make_frame(&f[0], i, g_block, 0);
    submit(&f[0], i, 200 + i);
    frame_step();
  }
  CHECK(old.flip_arg != g_sub.flip_arg && dc128_frame(&old) == -1, "a frame that was passed over is dropped");
  h = g_sub;
  CHECK(dc128_frame(&h) == 0 && dc128_frame(&h) == 0, "the newest is taken, again too");
  int free = 0;
  for (u32 i = 0; i < SLOTS; i++)
    free += g.slot[i].state == FREE;
  CHECK(free >= 2, "%d slots free after it", free);

  /* the console says no: the game's own frame, at once */
  drive(0, 0, 45);
  make_frame(&f[0], 0, g_block, 0);
  g_refuse = 1, g_calls = 0;
  submit(&f[0], 0, 300);
  CHECK(g_calls == 2 && g_no_clock, "refused: the game's own goes instead, and its first buffer stays whole from then on");
  g_refuse = 0, g_no_clock = 0;

  /* the headset's queue is stuck: both eyes the drawn picture, and it isn't asked again */
  drive(0, 0, 45);
  cam_of(&g_scene_cam, g_block, g_call_now.body);
  make_frame(&f[0], 0, g_block, 0);
  submit(&f[0], 0, 301);
  frame_step();
  h = g_sub, g_queue_dead = 1;
  CHECK(dc128_frame(&h) == 0 && h.layer[0].tsharp[0][0] == h.layer[0].tsharp[1][0] && g.queue_off, "the queue is stuck: the same picture for both eyes");
  g_queue_dead = 0, g.queue_off = 0;

  /* frames for a long while: no slot is lost */
  for (int i = 0; i < 40; i++) {
    g_now += 16667;
    make_frame(&f[0], i & 1, 0, MENU);
    submit(&f[0], i & 1, 400 + i);
    if (i % 3 != 1)
      frame_step();
    if (i % 5 == 0)
      h = g_sub, dc128_frame(&h);
  }
  frame_step();
  h = g_sub, dc128_frame(&h);
  free = 0;
  for (u32 i = 0; i < SLOTS; i++)
    free += g.slot[i].state == FREE;
  CHECK(free == SLOTS - 1, "%d slots free in the end", free);
}

/* A race that is too much for the GPU, in slow motion: what is ours goes until it holds, the wait for the screen isn't
 * taken for work, and with an easier track it all comes back. */
static float now_costs(void) { /* what our settings cost this console, ms */
  return (setting_now(VRSET_UPSCALE) > 1 ? 0.9f : 0) + (setting_now(VRSET_SMOOTH) > 1 ? 1.1f : setting_now(VRSET_SMOOTH) > 0 ? 0.4f : 0) +
         (setting_now(VRSET_SHARPEN) > 0 ? 0.5f : 0) + (setting_now(VRSET_FARAWAY) > 1 ? 1.2f : setting_now(VRSET_FARAWAY) > 0 ? 0.8f : 0);
}
static float a_minute(float game_ms, int seconds, float *load) { /* -> frames a second over the last 5 s */
  static struct made_up f;
  static int turn;
  const u64 until = g_now + (u64)seconds * 1000000;
  u64 from = 0;
  int n = 0;
  while (g_now < until) {
    const float ms = game_ms + now_costs(), frame = ms > 16.2f ? 33.334f : 16.667f; /* two display buffers: the next refresh or the one after */
    drive(0, 0, 45);
    g_now += (u64)((frame - 16.667f) * 1000);
    make_frame(&f, ++turn & 1, g_block, SPLIT);
    g_gpu_clock = g_now * 100, g_scene_ticks = (u64)(ms * 100000), g_screen_wait = (u64)((frame - ms) * 100000);
    submit(&f, turn & 1, turn);
    frame_step();
    struct vr_frame h = g_sub;
    dc128_frame(&h);
    if (until - g_now < 5000000)
      from = from ? from : g_now, n++;
  }
  *load = (float)g_pace.load;
  return (float)(n - 1) * 1e6f / (float)(g_now - from);
}
static void the_speed(void) {
  float load;
  g_vrset.n = VRSET_N;
  for (int i = 0; i < VRSET_N; i++)
    g_vrset.v[i] = vrset_defs[i].def;
  g_vrset.v[VRSET_UPSCALE] = 4, g_vrset.v[VRSET_SMOOTH] = 2, g_vrset.v[VRSET_SHARPEN] = 0.5f, g_vrset.v[VRSET_FARAWAY] = 2;
  g_no_pictures = 1, g_tick = 100;
  g_now += 61000000; /* the GPU's clock is measured afresh */
  g_pace = (struct dc_pace){0}, g_dc_given = 0;
  float fps = a_minute(9, 20, &load);
  CHECK(fps > 59 && !g_dc_given && load > 73 && load < 78, "an easy track: %.1f a second, %.0f%% of the time at work (12.7 of 16.7 ms), nothing given up (%x)", fps, load, g_dc_given);
  fps = a_minute(13.4f, 20, &load);
  CHECK(fps > 59 && g_dc_given && g_pace.gpu >= 2 && g_pace.gpu < DC_GPU_STEPS, "a hard one: %.1f a second again at %.0f%%, step %u", fps, load, g_pace.gpu);
  fps = a_minute(8, 90, &load);
  CHECK(fps > 59 && !g_dc_given, "an easy one after it: %.1f a second, everything is back (%x)", fps, g_dc_given);
  fps = a_minute(17, 20, &load);
  const u32 all = g_dc_given;
  CHECK(fps < 31 && all, "more than it can do without us: %.1f a second, %x given up", fps, all);
  g_vrset.v[VRSET_KEEPRATE] = 0;
  a_minute(17, 2, &load);
  CHECK(!g_dc_given, "switched off: the player's settings hold");
  g_vrset.v[VRSET_KEEPRATE] = 1;
  g_no_clock = 1;
  a_minute(8, 4, &load);
  CHECK(!load && !g_dc_given, "without the clock after the wait its time isn't known: %.0f%%", load);
  fps = a_minute(13.4f, 20, &load);
  CHECK(fps > 59 && g_dc_given, "a late race then: %.1f a second, %x given up", fps, g_dc_given);
  g_no_clock = 0, g_dc_given = 0, g_pace = (struct dc_pace){0};
  /* the check that says where the time goes: the frames are the same, with clocks between the game's buffers */
  memset(&g_times, 0, sizeof g_times);
  g_dc.record = DC_TIMES;
  fps = a_minute(9, 3, &load);
  u32 seen = 0, last = 0, rising = 1;
  for (u32 i = 0; i < 128; i++)
    if (g_times.n[i]) {
      const u32 us = (u32)(g_times.us[i] / g_times.n[i]);
      seen++, rising &= us >= last && us < 16667, last = us;
    }
  CHECK(fps > 59 && seen && rising && last, "times between the buffers: %u places, up to %u us, %.1f a second", seen, last, fps);
  g_dc.record = 0;
  g_no_pictures = 0, g_tick = 100000, g_screen_wait = 0;
  g_ticks_ms = 100000;
}

/* the panel's place, seen from the seat, from beside it and turned */
static void panel(void) {
  float row[3][4];
  const float at[3] = {0, -0.1f, -1.4f}, eye[3] = {0.0315f, 0, 0};
  dc_panel_rows(at, 1.5f, 1.5f * 9 / 16, eye, (struct dc_quat){0, 0, 0, 1}, row);
  const float tx = (0.3f - eye[0]) / 1.4f, ty = 0.1f / 1.4f; /* a point 30 cm right of its middle */
  float w = row[2][0] * tx + row[2][1] * ty + row[2][2];
  CHECK(near_enough((row[0][0] * tx + row[0][1] * ty + row[0][2]) / w, 0.5f + 0.3f / 1.5f) && near_enough((row[1][0] * tx + row[1][1] * ty + row[1][2]) / w, 0.5f), "the panel's middle and side");
  /* the head turned 30 degrees left: the panel is to its right */
  const float a = 30 / DC_DEG;
  dc_panel_rows(at, 1.5f, 1.5f * 9 / 16, (float[3]){0, 0, 0}, (struct dc_quat){0, sinf(a / 2), 0, cosf(a / 2)}, row);
  const float t2 = tanf(a), d2 = (0.1f / 1.4f) * cosf(0) / cosf(a);
  w = row[2][0] * t2 + row[2][1] * d2 + row[2][2];
  CHECK(w > 0 && near_enough((row[0][0] * t2 + row[0][1] * d2 + row[0][2]) / w, 0.5f) && near_enough((row[1][0] * t2 + row[1][1] * d2 + row[1][2]) / w, 0.5f), "the head turned: it stays where it is");
  const float behind[3] = {0, 0, -1.5f};
  dc_panel_rows(at, 1.5f, 0.8f, behind, (struct dc_quat){0, 0, 0, 1}, row);
  CHECK(row[2][0] == 0 && row[2][2] == 0, "not from behind it");
}

/* ---------------------------------------------------------------- frames recorded on the console */
/* (dc128_rec.h; the game's, so not in the repository: refs/driveclub-frames.) What is read of them, and what is sent. */
#include <sys/mman.h>
#define GAME_AT 0x4000000000ull /* its GPU memory */
#define GAME_LEN 0x2000000000ull
static u8 *g_recorded, *g_known; /* a sparse map of all of it, and which 4 KB are there */
static const void *recorded_at(unsigned long a) { return g_recorded && a >= GAME_AT && a < GAME_AT + GAME_LEN ? g_recorded + (a - GAME_AT) : (const void *)a; }
static int recorded_query(const void *at, int flags, void *info, size_t n) {
  (void)flags, (void)n;
  u64 a = (u64)at;
  if (a >= (u64)g_recorded && a < (u64)g_recorded + GAME_LEN) /* a command buffer, handed over where it is here */
    a = a - (u64)g_recorded + GAME_AT;
  if (a < GAME_AT || a >= GAME_AT + GAME_LEN || !g_known[(a - GAME_AT) >> 12])
    return -1;
  u64 lo = (a - GAME_AT) >> 12, hi = lo;
  while (lo && g_known[lo - 1])
    lo--;
  while (g_known[hi])
    hi++;
  const u64 from = (u64)at - ((a - GAME_AT) - (lo << 12));
  struct vq q = {from, from + ((hi - lo) << 12), 0, 3, 0, 0, ""};
  memcpy(info, &q, sizeof q);
  return 0;
}
static void put_there(u64 where, const u8 *from, u64 n) {
  if (where < GAME_AT || where + n > GAME_AT + GAME_LEN)
    return; /* a page of the game's program or heap: nothing of the frame's */
  memcpy(g_recorded + (where - GAME_AT), from, n);
  for (u64 p = (where - GAME_AT) >> 12; p <= (where + n - 1 - GAME_AT) >> 12; p++)
    g_known[p] = 1;
}
static void recorded(const char *path) {
  FILE *in = fopen(path, "rb");
  if (!in) {
    CHECK(0, "%s isn't there", path);
    return;
  }
  fseek(in, 0, SEEK_END);
  const size_t n = (size_t)ftell(in);
  rewind(in);
  u8 *d = malloc(n);
  if (fread(d, 1, n, in) != n)
    exit(2);
  fclose(in);
  const char *name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
  g_recorded = mmap(0, GAME_LEN, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
  g_known = calloc(1, (GAME_LEN >> 12) + 1);
  if (g_recorded == MAP_FAILED || !g_known || memcmp(d, "DCFRAME1", 8))
    exit(2);
  sceKernelVirtualQuery = recorded_query;
  memset(g_range, 0, sizeof g_range);
  g_dc.record = DC_LOOK, g.ready = 1;
  g_vrset.n = 0;
  g_depth_at.base = 0, g_depth_look.next = 0, g_depth_look.step = 0, g_depth_look.far = 27;
  static void *dcb[PARTS], *ccb[PARTS];
  static u32 bytes[PARTS], cbytes[PARTS], count;
  int frames = 0;
  for (int turn = 0; turn < 40 && !(turn && g_depth_at.base); turn++) { /* the recorded frames again and again, until the depth is found */
    for (size_t at = 16; at + 16 <= n;) {
      u32 what, len;
      u64 where;
      memcpy(&what, d + at, 4), memcpy(&len, d + at + 4, 4), memcpy(&where, d + at + 8, 8);
      const u8 *p = d + at + 16;
      if (what == 4) {
        count = 0, memset(ccb, 0, sizeof ccb), memset(cbytes, 0, sizeof cbytes);
      } else if (what == 1 && count < PARTS) {
        put_there(where, p, len), dcb[count] = g_recorded + (where - GAME_AT), bytes[count++] = len;
      } else if (what == 2) {
        put_there(where, p, len), ccb[count - 1] = g_recorded + (where - GAME_AT), cbytes[count - 1] = len;
      } else if (what == 3) {
        put_there(where, p, len);
      } else if (what == 5) {
        memcpy(g_attr, p, 40), memcpy(g_vr.vo_buffers, p + 40, 128);
      } else if (what == 6) {
        memcpy(g_call, p, sizeof g_call), g_now = where + 1000000 * (u64)turn;
        for (int i = 0; i < DC_CALLS; i++)
          g_call[i].t += g_call[i].t ? 1000000 * (u64)turn : 0;
      } else if (what == 0) {
        static struct out o;
        u64 total = 0;
        g_range_now = 0, memset(g_range, 0, sizeof g_range);
        if (!turn)
          CHECK(dc_after_wait(dcb[0], bytes[0] / 4) == 359, "%s: its wait for the screen ends at %u", name, dc_after_wait(dcb[0], bytes[0] / 4));
        for (u32 i = 0; i < count; i++)
          total += bytes[i];
        /* which display buffer: not recorded; the one it draws to */
        u32 index = 0;
        for (u32 b = 0; b < 2; b++) {
          const u32 vr = g_n.vr;
          take_frame(&o, count, dcb, bytes, ccb, cbytes, b);
          index = g_n.vr != vr ? b + 1 : index;
        }
        frames++;
        CHECK(index, "%s: a picture for the eyes (scene %d, camera %d, bad %d)", name, g_scan.scene, g_scan.camera, g_scan.bad);
        CHECK(g_read_bytes < 200000, "%s: %lu bytes of %lu are read", name, (unsigned long)g_read_bytes, (unsigned long)total);
        CHECK(g_read.cut_dcb >= 0 && g_read.cut_at && !g_scan.bad && !g_scan.counted, "%s: it is cut", name);
        struct slot *s = &g.slot[(g_before.slot - g.slot)];
        take_frame(&o, count, dcb, bytes, ccb, cbytes, index - 1);
        CHECK(s->vr && s->hud && s->hud_srgb && !*g_why_uncut, "%s: its HUD is drawn apart %s", name, g_why_uncut);
        { /* its wait for the screen: once, right before the buffer that first draws into it */
          const u32 *was = (const u32 *)dcb[0] + 352;
          u32 waits = 0, right = 0;
          for (u32 i = 0; i < o.n; i++)
            for (u32 k = 0, n = o.dcb_bytes[i] / 4, len; k < n && (len = dc_packet_len(o.dcb[i], k, n)) != 0; k += len)
              if (len == 7 && !memcmp((const u32 *)o.dcb[i] + k, was, 28))
                waits++, right += i + 1 < o.n && o.dcb[i + 1] == dcb[g_read.cut_dcb] && (u8 *)o.dcb[i] >= s->small && (u8 *)o.dcb[i] < s->small + 0x10000;
          CHECK(waits == 1 && right == 1, "%s: %u waits for the screen, %u where it should be", name, waits, right);
        }
        CHECK(s->shot.eye >= 0 && fabsf(s->shot.tx - 1.9523f) < 0.02f && fabsf(s->shot.ty - 1.4486f) < 0.02f && s->shot.z32 > 0 && fabsf(s->shot.z22) < 0.01f,
              "%s: eye %d, extents %f %f, depth %f %f", name, s->shot.eye, s->shot.tx, s->shot.ty, s->shot.z22, s->shot.z32);
        if (!turn) { /* the glow's numbers, made half once however often the frame comes by */
          float was[24];
          const float *post = recorded_at(g_scan.post);
          CHECK(g_scan.post && (g_scan.copies[2] & 0xfffffff) == (511 | 383 << 14), "%s: the glow is found (0x%lx)", name, (unsigned long)g_scan.post);
          if (g_scan.post) {
            memcpy(was, (const u8 *)post + DC_POST_GLOW, sizeof was);
            glow(g_scan.post, 0.5f), glow(g_scan.post, 0.5f);
            for (int i = 0; i < 24; i++)
              CHECK(was[i] >= 0 && was[i] < 0.05f && post[DC_POST_GLOW / 4 + i] == was[i] * (i % 4 < 3 ? 0.5f : 1), "%s: its number %d: %f, was %f", name, i,
                    post[DC_POST_GLOW / 4 + i], was[i]);
          }
        }
        if (!turn || g_depth_at.base) {
          /* the HUD's commands: every draw of them into our picture, none left that writes clears out */
          static struct dc_scan c;
          u32 hud = 0, wrong = 0, dispatches = 0;
          memcpy(&c, &g_at_cut, sizeof c);
          for (u32 i = 0; i < o.n; i++) {
            if ((u8 *)o.dcb[i] < (u8 *)s->hudcmd || (u8 *)o.dcb[i] >= (u8 *)s->hudcmd + HUD_MAX)
              continue;
            const u32 *q = o.dcb[i], qn = o.dcb_bytes[i] / 4;
            for (u32 k = 0, l; k < qn && (l = dc_packet_len(q, k, qn)) != 0; k += l) {
              if (PM4_TYPE(q[k]) != 3)
                continue;
              dc_scan_sets(&c, q + k);
              dispatches += PM4_OP(q[k]) == OP_DISPATCH_DIRECT;
              if (dc_is_draw(PM4_OP(q[k]))) {
                const u64 to = (u64)c.ctx[CX_CB_COLOR(0)] << 8;
                hud += to == (u64)s->hudpic;
                wrong += to == g_scan.display || (to == (u64)s->hudpic && (c.ctx[CX_CB_COLOR(0) + CB_INFO] & CB_FAST)) || CB_MODE(c.ctx[CX_CB_CONTROL]) == 2;
              }
            }
          }
          CHECK(hud + 3 > g_scan.display_draws - 1 && hud > 20 && !wrong, "%s: %u of %u draws are the HUD's, %u wrong", name, hud, g_scan.display_draws, wrong);
          CHECK(o.n < count + 12, "%s: %u buffers sent for its %u", name, o.n, count);
          printf("  %s frame %d: %u buffers, %lu KB; %lu bytes read from buffer %u on; cut at %d+%u; eye %d, %u us old; %u HUD draws; depth 0x%lx\n", name,
                 frames, count, (unsigned long)(total >> 10), (unsigned long)g_read_bytes, g_read.from, g_read.cut_dcb, g_read.cut_at, s->shot.eye,
                 (u32)(g_now - s->shot.pose_us), hud, (unsigned long)g_depth_at.base);
        }
      }
      at += (16 + (size_t)len + 15) & ~(size_t)15;
    }
  }
  CHECK(g_depth_at.base == 0x500c4d0000ull && g_depth_at.w == 2048 && g_depth_at.h == 1152, "%s: the depth's copy: 0x%lx after %d frames", name, (unsigned long)g_depth_at.base, frames);
  munmap(g_recorded, GAME_LEN), free(g_known), free(d);
  g_recorded = 0, sceKernelVirtualQuery = query;
}

int main(int argc, char **argv) {
  g_say = getenv("DC128_SAY") != 0;
  tgovr_hdr.module = MODULE_DC128, g_dc.on = 1, g_dc.fps60 = 1;
  if (getenv("DC128_PRO")) /* as on a PS4 Pro, a larger picture */
    g_dc.pro = 1, g_dc.shape = DC_W == 1920 ? 2560 | 1440 << 16 : DC_W | DC_H << 16;
  static float image[(DC_ASPECT + 0x1000) / 4];
  g_dc.base = (unsigned long)image;
  image[DC_ASPECT / 4] = 1.7778f;
  for (int i = 0; i < 2; i++)
    g_display[i] = block(W * HIGH * 4), g_ref[i] = block(W * H * 4);
  g_depth = block(W * HIGH * 4), g_packed = block(W * HIGH * 4), g_gbuffer = block(W * HIGH * 4), g_mini = block(W * HIGH * 4), g_cmd = block(0x210000), g_small = block(SMALL_W * SMALL_H * 8);
  g_screen_label = (u32 *)block(0x1000);
  small_copies();
  g_scene = malloc(W * H * 12), g_scene_z = malloc(W * H * 4);
  g_copy = block(COPY_MAX);
  /* shaders with the footer their compiler leaves: the scene's, the composite's, the overlay's, the HUD's */
  static const u64 hashes[5] = {0x11112222, 0x8d52ab95, DC_VS_OVERLAY, 0x44606ffd, DC_VS_GLOW};
  for (u32 i = 0; i < 5; i++) {
    u32 *c = (u32 *)(g_cmd + 0x200000 + i * 0x100);
    c[0] = 0xbeeb03ffu, c[1] = 7;
    memcpy((u8 *)c + 64, "OrbShdr", 7), memcpy((u8 *)c + 64 + 16, &hashes[i], 8);
    g_shader[i] = (u64)c;
  }
  const u32 attr[10] = {0x80000000u, 0, 0, W, H, W};
  memcpy(g_attr, attr, sizeof attr);
  g_vr.ipd = 0.063f;

  struct made_up f;
  drive(0, 0, 45);
  make_frame(&f, 0, g_block, 0);
  submit(&f, 0, 0);
  CHECK(!g.ready && !g_subs, "before the display buffers are known: nothing");
  g_vr.vo_buffers[0] = g_display[0], g_vr.vo_buffers[1] = g_display[1];
  g_room = 5 * W * H * 4;
  frame_step();
  CHECK(!g.ready && g.tried, "no memory: the game stays as it is");
  drive(0, 0, 45), make_frame(&f, 0, g_block, 0), submit(&f, 0, 0), frame_step();
  CHECK(!g_subs, "no memory: nothing for the headset");
  g_room = 1u << 30, g.tried = 0;
  frame_step();
  CHECK(g.ready, "the memory is there");
  if (argc > 1) { /* recorded frames instead */
    if (getenv("DC128_TIMES"))
      g_dc.record = DC_TIMES;
    for (int i = 1; i < argc; i++)
      recorded(argv[i]);
    return printf("%s: recorded frames, %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails), fails != 0;
  }
  printf("  %lu MB\n", (unsigned long)(g_taken >> 20));

  /* DC128_PART=1, 2, 3: a third of it, to run side by side; all of it without */
  const int part = getenv("DC128_PART") ? atoi(getenv("DC128_PART")) : 0;
#define PART(n) if (!part || part == (n))
  PART(1) a_race(LONG | WITH_CCB | FAST, 0, "a race as recorded");
  if (getenv("DC128_ONE")) /* one race, for its pictures */
    return printf("%s: one race of %ux%u, %d checks, %d failed\n", fails ? "FAIL" : "ok", W, H, checks, fails), fails != 0;
  PART(1) a_race(LONG | WITH_CCB | FAST, 1, "from between the eyes");
  if (!part || part == 2 || part == 4) {
    a_race(GLASS | PLAIN, 0, "drops on the windscreen, a car beside us, without the eye's last picture");
    a_race(GLASS, 0, "drops on the windscreen, a car beside us");
    a_race(GLASS | HAIRPIN | PLAIN, 0, "drops on the windscreen in a hairpin, without the eye's last picture");
    a_race(GLASS | HAIRPIN, 0, "drops on the windscreen in a hairpin");
    a_race(SHADOW, 0, "from behind the car, with its shadow");
  }
  PART(2) {
    a_race(LONG | WITH_CCB | DEEP, 0, "the depth unpacked far into its buffer");
    a_race(SPLIT, 0, "a short frame");
    a_race(GOES_ON, 0, "a composite whose buffer goes on from another");
    a_race(CUT_LATE, 0, "a composite whose shader is set in the buffer before");
    a_race(GOES_ON | CUT_LATE, 0, "a composite set up over two buffers before it");
    g_info = INFO_PLAIN;
    a_race(0, 0, "blended in the encoded values");
    a_race(0, 1, "and from between the eyes");
    g_info = INFO_SRGB;
  }
  PART(3) {
    a_race(COUNTED, 0, "counted commands");
    a_race(UNKNOWN, 0, "commands not known here");
    a_race(NO_WAIT | SPLIT, 0, "no wait for the screen at its start");
    g_way.turn = 0, g_way.best = 0;
    other_frames();
    when_it_goes_wrong();
    stuck_at_the_start();
    stuck_record();
    the_speed();
    panel();
  }
  printf("%s: DRIVECLUB's frames, %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
  return fails != 0;
}
