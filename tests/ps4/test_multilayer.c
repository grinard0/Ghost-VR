// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's multilayer frames on the host: hmd.c's multilayer() and vr2.c's eye window (cut out of the sources by
// run.sh into multilayer_src.inc), compose.c, and gpu/compose.c's shader run pixel by pixel on the CPU.
// Robinson: The Journey (754, 755: a dark circle about a third of the view wide that went where the headset faced)
// hands three layers a frame, types 1, 1 and 2 (agent.log "hmd: StartMultilayer layer 0 type 1"). libSceHmd
// (sub_bf60) gives a type 1 layer an inner picture per eye: textures +0x10 / +0x18, uv +0x48 / +0x58, radii +0x68 /
// +0x6c. Only the first pair was drawn. The sizes, uvs and field of view below are 754's; the inner
// pictures' textures, uvs and radii aren't in its log (they are logged now), so the ones here are made up. The scene's
// outer picture is left dark where the inner one goes, as a game that renders the middle only once would leave it.
// Built with -DOLD against the sources before the change, the middle of the view comes out dark.
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

void agent_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  printf("  log: ");
  vprintf(fmt, ap);
  printf("\n");
  va_end(ap);
}
static int usleep_stub(u32 us) { (void)us; return 0; }
int (*sceKernelUsleep)(u32) = (int (*)(u32))usleep_stub;
static u64 time_stub(void) { static u64 t; return t += 1000; }
u64 (*sceKernelGetProcessTime)(void) = time_stub;
struct vr_state g_vr;
struct agent_header tgovr_hdr;
int agent_snprintf(char *out, size_t n, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(out, n, fmt, ap);
  va_end(ap);
  return r;
}
u32 vr_profile(void) { return PROFILE_PSVR2_FOV; } /* no lens mask: not what's tested */
int vr_title_fov_psvr2(void) { return 1; }
static struct hmd_fov g_fov = {1.2074f, 1.1813f, 1.2629f, 1.2629f}; /* 754's GetFieldOfView */
const struct hmd_fov *vr_title_fov(void) { return &g_fov; }
size_t vr2_room(void) { return (size_t)320 << 20; }
int vr2_has_reserve(void) { return 1; }
void *vr2_dalloc(size_t size, size_t align) { void *p = aligned_alloc(align, (size + align - 1) / align * align); memset(p, 0, size); return p; }
void gen1_note_game_tsharp(const u32 *t) { (void)t; }
int gen1_queue_ready(void) { return 1; }
void comfort_cone(int flat, float out[2]) { (void)flat, out[0] = out[1] = 0; }
void gaze_area(float out[4]) { out[0] = out[1] = out[2] = 0, out[3] = -1; }
void gen1_log_last(const char *why) { (void)why; }
volatile u32 g_frames_again_pct;
int psvr1_visible(int eye, int ch, float tx, float ty) { (void)eye; (void)ch; (void)tx; (void)ty; return 1; }
u64 tsharp_base(const u32 *t) { return ((u64)t[0] | ((u64)(t[1] & 0xff) << 32)) << 8; }
u32 tsharp_width(const u32 *t) { return (t[2] & 0x3fff) + 1; }
u32 tsharp_height(const u32 *t) { return ((t[2] >> 14) & 0x3fff) + 1; }

static struct vr_frame g_sub;
static s32 submit(struct vr_frame *f, u64 *label, s64 flip_arg, const char *what) {
  (void)label, (void)flip_arg, (void)what;
  g_sub = *f;
  return 0;
}
#define HMD_ERR_PARAMETER_NULL (-1)
#define HMD_ERR_PARAMETER_INVALID (-2)
static void set_pose(struct vr_frame *f, const struct hmd_tracker_state *ts) { (void)f, (void)ts; }
vrset_live g_vrset;
int dc128_panel(const struct vr_frame *f, int eye, u32 tsharp[8], u32 sampler[4], float row[3][4]) { return 0; } /* dc128_gpu.c: test_dc128_frames.c */
int menu_showing(void) { return 0; }
int menu_panel(const struct vr_frame *f, int eye, u32 tsharp[8], u32 sampler[4], float row[3][4]) {
  (void)f, (void)eye, (void)tsharp, (void)sampler, (void)row;
  return 0;
}
void gen1_flip_counts(u32 *refreshes, u32 *shown, u32 *again) { *refreshes = *shown = *again = 0; }
int gen1_submit_acb(const u32 *cb, u32 ndw) { (void)cb, (void)ndw; return 0; } /* the pass runs below, on the CPU */
#include "multilayer_src.inc"
#include "perf.c"
void vr2_nap(u32 us) { sceKernelUsleep(us); }
void *vr2_spare_take(size_t size) { (void)size; return 0; }
/* reuse.c: test_eye_reuse.c */
void reuse_before(const struct vr_frame *f) { (void)f; }
void reuse_after(volatile u32 *label, u32 v) { (void)label, (void)v; }
#include "compose.c"

/* -- the GPU, on the CPU (test_menu.c's) ---------------------------------------------------------------------- */
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int4 __attribute__((ext_vector_type(4)));
typedef int int8 __attribute__((ext_vector_type(8)));
void compose_host(const void *k, int x, int y);
static int g_bad_read;
static void tdec(int8 t, u8 **p, u32 *w, u32 *h, u32 *pitch, u32 *fmt) {
  u32 v[8];
  memcpy(v, &t, 32);
  *p = (u8 *)tsharp_base(v), *w = tsharp_width(v), *h = tsharp_height(v);
  *pitch = ((v[4] >> 13) & 0x3fff) + 1, *fmt = (v[1] >> 20) & 0x3f;
}
float4 LOAD_host(int8 t, int x, int y) {
  u8 *p;
  u32 w, h, pitch, fmt;
  tdec(t, &p, &w, &h, &pitch, &fmt);
  if (fmt != 10 || x < 0 || y < 0 || x >= (int)w || y >= (int)h) {
    g_bad_read++;
    return (float4)0;
  }
  p += ((size_t)y * pitch + (size_t)x) * 4;
  return (float4){p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f};
}
#define CL(a, n) ((a) < 0 ? 0 : (a) >= (int)(n) ? (int)(n) - 1 : (a))
float4 SAMPLE_host(int8 t, int4 s, float u, float v) {
  (void)s;
  u8 *p;
  u32 w, h, pitch, fmt;
  tdec(t, &p, &w, &h, &pitch, &fmt);
  const float x = u * (float)w - 0.5f, y = v * (float)h - 0.5f;
  const int x0 = (int)floorf(x), y0 = (int)floorf(y);
  const float fx = x - (float)x0, fy = y - (float)y0;
  return (LOAD_host(t, CL(x0, w), CL(y0, h)) * (1 - fx) + LOAD_host(t, CL(x0 + 1, w), CL(y0, h)) * fx) * (1 - fy) +
         (LOAD_host(t, CL(x0, w), CL(y0 + 1, h)) * (1 - fx) + LOAD_host(t, CL(x0 + 1, w), CL(y0 + 1, h)) * fx) * fy;
}
void STORE_host(float4 c, int8 t, int x, int y) {
  u8 *p;
  u32 w, h, pitch, fmt, o = 3u << 30;
  tdec(t, &p, &w, &h, &pitch, &fmt);
  for (int i = 0; i < 3; i++)
    o |= (u32)((c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i]) * 1023.0f + 0.5f) << (10 * i);
  ((u32 *)p)[(size_t)y * pitch + (size_t)x] = o;
}
float LOAD1_host(int8 t, int x) {
  u8 *p;
  u32 w, h, pitch, fmt;
  tdec(t, &p, &w, &h, &pitch, &fmt);
  g_bad_read += x < 0 || x >= (int)w;
  return ((float *)p)[CL(x, w)];
}

/* -- the game's pictures -------------------------------------------------------------------------------------- */
/* RGBA8 textures in host memory, filled as `paint` says for each texel's view tangent (through the layer's uv) */
typedef void (*paint_fn)(float tx, float ty, u8 out[4]);
static u32 *texture(u32 t[8], u32 w, u32 h, const struct hmd_eye_uv *uv, paint_fn paint) {
  u8 *p = aligned_alloc(256, (size_t)w * h * 4);
  for (u32 y = 0; y < h; y++)
    for (u32 x = 0; x < w; x++) {
      float u = ((float)x + 0.5f) / (float)w, v = ((float)y + 0.5f) / (float)h;
      paint((u - uv->offset_x) / uv->scale_x, (v - uv->offset_y) / uv->scale_y, p + ((size_t)y * w + x) * 4);
    }
  make_tsharp_fmt(t, (u64)p, w, h, w, 10, 0);
  return t;
}
#define R0 0.35f /* the inner pictures' radii (made up: see the top) */
#define R1 0.45f
static void put(u8 o[4], u8 r, u8 g, u8 b, u8 a) { o[0] = r, o[1] = g, o[2] = b, o[3] = a; }
/* the scene's outer picture: grey, dark where the inner picture goes */
static void scene_outer(float tx, float ty, u8 o[4]) { float r = sqrtf(tx * tx + ty * ty); u8 g = r < R0 ? 0 : 128; put(o, g, g, g, 255); }
/* its inner picture: white */
static void scene_inner(float tx, float ty, u8 o[4]) { (void)tx, (void)ty; put(o, 255, 255, 255, 255); }
/* the overlay's outer picture: nothing, a green bar low in the view */
static void hud_outer(float tx, float ty, u8 o[4]) { (void)tx; put(o, 0, 255, 0, ty > 0.8f && ty < 0.9f ? 255 : 0); }
/* its inner picture: a red dot in the middle (the pointer the players thought it was) */
static void hud_inner(float tx, float ty, u8 o[4]) { put(o, 255, 0, 0, tx * tx + ty * ty < 0.03f * 0.03f ? 255 : 0); }
/* the head-locked layer: nothing */
static void head_layer(float tx, float ty, u8 o[4]) { (void)tx, (void)ty; put(o, 0, 0, 0, 0); }

/* one layer as the game hands it over: 0xa8 bytes, written at libSceHmd's offsets */
static void ml_layer(u8 l[0xa8], u32 type, const u32 *t[4], const struct hmd_eye_uv uv[4], float r0, float r1) {
  static u32 sampler[4] = {0x92, 0, 0x05500000, 0};
  memset(l, 0, 0xa8);
  for (int i = 0; i < 4; i++) {
    const void *p = t[i];
    memcpy(l + 8 * i, &p, 8);
  }
  const void *s = sampler;
  memcpy(l + 0x20, &s, 8);
  memcpy(l + 0x28, uv, 4 * sizeof *uv);
  memcpy(l + 0x68, &r0, 4), memcpy(l + 0x6c, &r1, 4);
  memcpy(l + 0x78, &type, 4);
}

/* the composed eye: the colour at a pixel, and its view tangent (the column and row tables) */
static void pixel(const struct cc *c, u32 x, u32 y, float rgb[3], float *tx, float *ty) {
  int8 out, cu, rv;
  memcpy(&out, c->out, 32), memcpy(&cu, c->colu, 32), memcpy(&rv, c->rowv, 32);
  compose_host(c, (int)x, (int)y);
  u8 *p;
  u32 w, h, pitch, fmt;
  tdec(out, &p, &w, &h, &pitch, &fmt);
  u32 v = ((u32 *)p)[(size_t)y * pitch + x];
  for (int i = 0; i < 3; i++)
    rgb[i] = (float)((v >> (10 * i)) & 1023) / 1023.0f;
  *tx = c->tx0 + LOAD1_host(cu, (int)x) * c->tdx, *ty = c->ty0 + LOAD1_host(rv, (int)y) * c->tdy;
}

int main(void) {
  /* StartMultilayer #0 in 754's agent.log */
  const struct hmd_eye_uv eye[2] = {{0.4186f, 0.3959f, 0.5055f, 0.5f}, {0.4186f, 0.3959f, 0.4945f, 0.5f}};
  /* the inner pictures: twice as sharp over the middle (made up) */
  const struct hmd_eye_uv in[2] = {{0.8372f, 0.7918f, 0.5f, 0.5f}, {0.8372f, 0.7918f, 0.5f, 0.5f}};
  static u32 t0[4][8], t1[4][8], t2[2][8];
  for (int e = 0; e < 2; e++) {
    texture(t0[e], 800, 904, &eye[e], scene_outer);    /* "L base 0x160f140000 800x904 dfmt 10" */
    texture(t0[2 + e], 960, 1080, &in[e], scene_inner);
    texture(t1[e], 1440, 1620, &eye[e], hud_outer);    /* "L base 0x1611d40000 1440x1620" */
    texture(t1[2 + e], 960, 1080, &in[e], hud_inner);
    texture(t2[e], 1440, 1620, &eye[e], head_layer);   /* "L base 0x16163c0000 1440x1620" */
  }
  static u8 ls[3][0xa8];
  const struct hmd_eye_uv uv4[4] = {eye[0], eye[1], in[0], in[1]}, uv2[4] = {eye[0], eye[1]};
  const u32 *p0[4] = {t0[0], t0[1], t0[2], t0[3]}, *p1[4] = {t1[0], t1[1], t1[2], t1[3]}, *p2[4] = {t2[0], t2[1], 0, 0};
  ml_layer(ls[0], 1, p0, uv4, R0, R1); /* "StartMultilayer layer 0 type 1" */
  ml_layer(ls[1], 1, p1, uv4, R0, R1); /* "layer 1 type 1" */
  ml_layer(ls[2], 2, p2, uv2, 0, 0);   /* "layer 2 type 2" */
  u64 label = 0;
  struct hmd_ml_common common;
  memset(&common, 0, sizeof common);
  common.frame_label = &label;
  struct hmd_tracker_state ts;
  memset(&ts, 0, sizeof ts);
  EXPECT("multilayer takes Robinson's frame", multilayer((const struct hmd_ml_layer *)ls, 3, &common, &ts, 0, "StartMultilayer") == 0);
  struct vr_frame *f = &g_sub;
  printf("  %u layers\n", f->nlayers);
#ifndef OLD
  EXPECT("5 layers: the scene, its inner picture, the overlay, its inner picture, the head's",
         f->nlayers == 5 && f->layer[0].kind == LAYER_EYES && f->layer[1].kind == LAYER_NEAR &&
             f->layer[2].kind == LAYER_OVERLAY && f->layer[3].kind == LAYER_OVERLAY && f->layer[4].kind == LAYER_OVERLAY);
  EXPECT("an inner picture is the second texture pair (+0x10 left, +0x18 right)",
         !memcmp(f->layer[1].tsharp[0], t0[2], 32) && !memcmp(f->layer[1].tsharp[1], t0[3], 32) &&
             !memcmp(f->layer[3].tsharp[0], t1[2], 32) && !memcmp(f->layer[3].tsharp[1], t1[3], 32));
  EXPECT("its uv from +0x48 and +0x58", f->layer[1].uv[0].scale_x == in[0].scale_x && f->layer[3].uv[1].scale_y == in[1].scale_y);
  EXPECT("its radii from +0x68 and +0x6c", f->layer[1].range[0] == R0 && f->layer[1].range[1] == R1 && !f->layer[1].outside);
  EXPECT("the overlay's outer picture gives way inside them", f->layer[2].outside && f->layer[2].range[1] == R1);
  EXPECT("the type 2 layer has none", f->layer[4].range[1] == 0 && !memcmp(f->layer[4].tsharp[0], t2[0], 32));
#endif

  struct compose_target t[1];
  static const float psvr2_fov[4] = {1.8418f, 0.9472f, 1.3290f, 1.3290f};
  EXPECT("compose buffers", compose_init(psvr2_fov, t, 1) == 0);
  *(volatile u32 *)(g_c.mem + LABEL_AT) = g_c.seq + 1;
  struct eye_window out[2];
  EXPECT("compose_frame submits one pass", compose_frame(f, &t[0], out) == 0);
#ifdef OLD
  const u32 eye_at = 0x400;
#else
  const u32 eye_at = CONSTS_EYE;
#endif
  for (int e = 0; e < 2; e++) {
    const struct cc *c = (const struct cc *)(g_c.mem + CONSTS_AT + e * eye_at);
    printf("  eye %d: %u layers in the pass, %ux%u\n", e, c->nlayers, c->w, c->h);
#ifndef OLD
    EXPECT("all 5 layers in the pass", c->nlayers == 5);
    EXPECT("the scene's inner picture covers it (alpha 1), the overlay's has its own",
           c->layer[1].amul == 0 && c->layer[1].aadd == 1 && c->layer[3].amul == 1 && c->layer[3].aadd == 0);
#endif
    /* every 7th pixel: in the middle, the ring between the radii, past them */
    u32 mid = 0, mid_dark = 0, mid_red = 0, far = 0, far_grey = 0, bar = 0, bar_green = 0;
    for (u32 y = 3; y < c->h; y += 7)
      for (u32 x = 3; x < c->w; x += 7) {
        float rgb[3], tx, ty;
        pixel(c, x, y, rgb, &tx, &ty);
        float r = sqrtf(tx * tx + ty * ty);
        if (r < 0.025f)
          mid_red += rgb[0] > 0.9f && rgb[1] < 0.1f;
        else if (r < R0 - 0.02f)
          mid++, mid_dark += rgb[0] < 0.5f;
        else if (r > R1 + 0.02f && r < 0.75f)
          far++, far_grey += fabsf(rgb[0] - 0.5f) < 0.03f && fabsf(rgb[1] - 0.5f) < 0.03f;
        if (fabsf(tx) < 0.3f && ty > 0.82f && ty < 0.88f)
          bar++, bar_green += rgb[1] > 0.9f && rgb[0] < 0.1f;
      }
    printf("  eye %d: middle %u pixels, %u dark; %u red at the very middle; past the radii %u, %u grey; bar %u, %u green\n",
           e, mid, mid_dark, mid_red, far, far_grey, bar, bar_green);
    EXPECT("no dark circle in the middle of the view", mid > 100 && mid_dark == 0);
    EXPECT("the inner overlay's pointer shows", mid_red > 0);
    EXPECT("the outer scene past the radii", far > 100 && far_grey == far);
    EXPECT("the overlay's outer picture past the radii", bar > 10 && bar_green == bar);
  }
  EXPECT("every read inside its texture", g_bad_read == 0);

  /* a type 1 layer without its second pair, and a type 0 one with one: no inner picture (libSceHmd refuses both) */
  {
    const u32 *q[4] = {t0[0], t0[1], 0, 0};
    ml_layer(ls[0], 1, q, uv4, R0, R1);
    EXPECT("type 1 without the second pair: drawn as one picture", multilayer((const struct hmd_ml_layer *)ls, 1, &common, &ts, 0, "StartMultilayer") == 0 &&
           g_sub.nlayers == 1);
    ml_layer(ls[0], 0, p0, uv4, R0, R1);
    EXPECT("type 0: one picture", multilayer((const struct hmd_ml_layer *)ls, 1, &common, &ts, 0, "StartMultilayer") == 0 && g_sub.nlayers == 1);
  }
  printf("%s: %d failed\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
}
