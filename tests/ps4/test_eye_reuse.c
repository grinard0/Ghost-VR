// SPDX-License-Identifier: GPL-3.0-or-later
// Whether a game draws over an eye picture TGOVR is still reading (ps4/agent/reuse.c, ps4/gpu/spots.c), as Blood & Truth may
// (747: "the image at the top looks like it's tearing"): a game with two sets of pictures at 90 frames a second, the
// compositor's pass of the length its log has (11.9 ms at most), and a simulated GPU queue that runs reuse.c's own command
// buffers with the shader's C code on the very memory the game draws into.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../ps4/gpu/spots.c"
#undef K
#include "agent.h"
#include "vr2.h"

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
static char g_said[4096];
void agent_log(const char *fmt, ...) {
  char line[512];
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  if (n >= (int)sizeof line - 24)
    printf("FAIL a line too long for the log\n"), fails++;
  printf("  log: %s\n", line);
  snprintf(g_said + strlen(g_said), sizeof g_said - strlen(g_said), "%s\n", line);
}
static u64 g_clock = 5000000;
static u64 clock_stub(void) { return g_clock; }
u64 (*sceKernelGetProcessTime)(void) = clock_stub;
static int g_allocs, g_no_memory;
void *vr2_dalloc(size_t size, size_t align) {
  void *p = 0;
  g_allocs++;
  return g_no_memory || posix_memalign(&p, align, size) != 0 ? 0 : memset(p, 0, size);
}
struct vr_state g_vr;
const struct hmd_fov *vr_title_fov(void) {
  static const struct hmd_fov f = {.tan_out = 1.20743f, .tan_in = 1.181346f, .tan_top = 1.262872f, .tan_bottom = 1.262872f};
  return &f;
}
#include "eye_reuse_src.inc" /* vr2.c: the T#'s fields, vr_eye_window; compose.c: make_tsharp_fmt, compose_rgba_tsharp */

#include "reuse.c"

/* ---------------------------------------------------------------- the GPU */
static int g_bad, g_submits, g_dispatches, g_hang;
static u8 *tex(int8 t, int x, int y, int store) {
  const u32 a = (u32)t[0], b = (u32)t[1], c = (u32)t[2], d = (u32)t[3], e = (u32)t[4];
  const int w = (int)(c & 0x3fff) + 1, h = (int)(c >> 14 & 0x3fff) + 1, pitch = (int)(e >> 13 & 0x3fff) + 1;
  if (d >> 28 != 9 || (b >> 20 & 0x3f) != 10 || (b >> 26 & 0xf) != 0 || x < 0 || y < 0 || x >= w || y >= h ||
      (store && ((d >> 20 & 0x1f) != 8 || pitch % 64)))
    g_bad++;
  return (u8 *)(((u64)a | (u64)(b & 0xff) << 32) << 8) + ((size_t)y * (size_t)pitch + (size_t)x) * 4;
}
float4 LOAD_host(int8 t, int x, int y) {
  const u8 *p = tex(t, x, y, 0);
  return (float4){p[0], p[1], p[2], p[3]} / 255.0f;
}
void STORE_host(float4 c, int8 t, int x, int y) {
  u8 *p = tex(t, x, y, 1);
  for (int i = 0; i < 4; i++)
    p[i] = (u8)(c[i] * 255.0f + 0.5f);
}
int gen1_submit_acb(const u32 *cb, u32 ndw) {
  u64 pgm = 0, user = 0;
  g_submits++;
  for (u32 i = 0; i < ndw && !g_hang;) {
    const u32 h = cb[i], op = (h >> 8) & 0xff, *d = cb + i + 1;
    if (h >> 30 != 3)
      return g_bad++, -1;
    if (op == 0x76 && d[0] == 0x20c)
      pgm = ((u64)d[1] | (u64)d[2] << 32) << 8;
    else if (op == 0x76 && d[0] == 0x240)
      user = (u64)d[1] | (u64)d[2] << 32;
    else if (op == 0x3c) /* the compositor's label: `after` runs once the pass is done */
      g_bad += *(volatile u32 *)((u64)d[1] | (u64)d[2] << 32) != d[3];
    else if (op == 0x49)
      *(volatile u32 *)((u64)d[2] | (u64)d[3] << 32) = d[4];
    else if (op == 0x15) {
      g_dispatches++;
      g_bad += pgm != (u64)g_r.mem || memcmp(g_r.mem, k_spots_gcn, sizeof k_spots_gcn) != 0;
      for (u32 y = 0; y < d[1] * 8; y++)
        for (u32 x = 0; x < d[0] * 8; x++)
          spots_host((const struct sk *)user, (int)x, (int)y);
    }
    i += ((h >> 16) & 0x3fff) + 2;
  }
  return 0;
}

/* ---------------------------------------------------------------- the game */
#define W 120
#define H 135
#define MOST_SETS 3
static u32 *g_mem[MOST_SETS][2]; /* a set of pictures: the left eye's and the right's */
static int g_sets = 2, g_one_texture, g_upside_down;
static volatile u32 g_label;
/* the part [from, to) of the view, top 0 bottom 1, of picture `n` */
static void draw(int n, float from, float to, int eyes) {
  for (int e = 0; e < 2; e++)
    for (int y = (int)(from * H); y < (int)(to * H) && (eyes >> e & 1); y++) {
      const int row = g_upside_down ? H - 1 - y : y;
      u32 *at = g_one_texture ? g_mem[n % g_sets][0] + row * W * 2 + e * W : g_mem[n % g_sets][e] + row * W;
      for (int x = 0; x < W; x++) { /* a scene that hardly moves, with a game's own noise from picture to picture */
        const u32 v = 90 + (u32)(x / 40 + y / 40) * 3 + ((u32)(x * 7 + y * 13 + n * 31) * 2654435761u >> 28);
        at[x] = v | (v + 10) << 8 | (v / 2) << 16 | 0xff000000u;
      }
    }
}
static void frame_of(struct vr_frame *f, int n) {
  memset(f, 0, sizeof *f);
  f->nlayers = 1, f->layer[0].kind = LAYER_EYES;
  for (int e = 0; e < 2; e++) {
    u32 *t = f->layer[0].tsharp[e];
    const u64 at = (u64)g_mem[n % g_sets][g_one_texture ? 0 : e];
    const u32 w = g_one_texture ? W * 2 : W;
    t[0] = (u32)(at >> 8), t[1] = (u32)((at >> 40) & 0xff) | (10u << 20) | (9u << 26); /* 8_8_8_8 sRGB */
    t[2] = (w - 1) | ((H - 1) << 14), t[3] = (9u << 28) | (14u << 20), t[4] = (w - 1) << 13;
    /* Blood & Truth's own mapping (747) */
    f->layer[0].uv[e] = (struct hmd_eye_uv){.scale_x = g_one_texture ? 0.2093f : 0.4186f, .scale_y = g_upside_down ? -0.3959f : 0.3959f,
                                            .offset_x = (e ? 0.4945f : 0.5055f) * (g_one_texture ? 0.5f : 1) + (g_one_texture && e ? 0.5f : 0), .offset_y = 0.5f};
  }
}
/* `frames` frames 11.1 ms apart, each read from 1 ms after it came for 7.1 ms, every eighth for pass_us (747: 6.4 to 8.8 ms
 * on average, 11.9 at most). When the next one comes meanwhile the game goes on with the set after it, at once: the part
 * [from, to) of the view, of `eyes`. */
static int g_n;
static u64 g_next;
static void hand_over(void) {
  while (g_clock >= g_next) {
    struct vr_frame f;
    frame_of(&f, g_n);
    f.handed_us = g_next;
    g_vr.frame[(g_vr.frame_w + 1) & 3] = f;
    g_vr.frame_w++, g_n++, g_next += 11111;
  }
}
static void play(int frames, u32 slow_us, float from, float to, int eyes) {
  u32 last = g_vr.frame_w;
  for (int i = 0; i < frames; i++) {
    if (g_vr.frame_w == last)
      g_clock = g_next, draw(g_n, 0, 1, 3), hand_over();
    const u32 w = g_vr.frame_w, pass_us = i % 8 == 0 ? slow_us : 7100;
    last = w;
    const int n = g_n - 1;
    const struct vr_frame f = g_vr.frame[w & 3];
    const u64 begin = f.handed_us + 1000 > g_clock ? f.handed_us + 1000 : g_clock;
    g_clock = begin;
    reuse_before(&f);
    if (begin + pass_us >= g_next && to > from)
      draw(n + g_sets, from, to, eyes);
    g_label = w, reuse_after(&g_label, w);
    const u64 end = begin + pass_us;
    g_clock = end;
    hand_over();
    reuse_end(w, &f);
    if (g_vr.frame_w == w)
      g_clock = g_next - 100; /* until the next one: drawn whole by then */
  }
}
static void fresh(int sets, int shared, int upside_down) {
  memset(&g_r, 0, sizeof g_r);
  g_sets = sets, g_one_texture = shared, g_upside_down = upside_down;
  memset(&g_vr.frame, 0, sizeof g_vr.frame), g_vr.frame_w = 0, g_n = 0;
  g_next = g_clock + 11111;
  g_said[0] = 0, g_submits = g_dispatches = g_allocs = g_bad = 0;
}
static int said(const char *what) { return strstr(g_said, what) != 0; }

int main(void) {
  for (int i = 0; i < MOST_SETS; i++)
    for (int e = 0; e < 2; e++)
      posix_memalign((void **)&g_mem[i][e], 0x10000, W * H * 8);

  fresh(2, 0, 0);
  play(2000, 7100, 0, 0, 0);
  EXPECT("every frame read in time: said, nothing taken, nothing on the GPU", said(" frames were read before the game's next one came") &&
         !g_submits && !g_allocs && !said("came while"));

  /* 747's slowest passes, 11.9 ms: the next frame comes 1.8 ms before the end, and the game begins at the top */
  fresh(2, 0, 0);
  play(910, 11900, 0, 0.12f, 3);
  EXPECT("a pass longer than a frame: how many and how much too early", said("came while TGOVR still read this one: 113 of 9") && said(", 1.7 ms before the end on average, 1.7 at most") && said("two sets of pictures in turn"));
  EXPECT("drawn over at the top: the top eighth alone, both eyes", said("drawn over while they were read") && said(" 0 0 0 0 0 0 0, right eye ") &&
         !said("left eye 0 ") && !said("right eye 0 ") && g_r.mem != 0);
  EXPECT("the GPU's part went as meant", g_bad == 0 && g_dispatches == g_submits * 2);

  fresh(2, 0, 0);
  play(910, 11900, 0, 0, 0);
  EXPECT("the next one comes early, the game doesn't draw there: no row changed", said("came while") && said(": 0 drawn over while") &&
         said("left eye 0 0 0 0 0 0 0 0, right eye 0 0 0 0 0 0 0 0"));

  fresh(2, 0, 1);
  play(910, 11900, 0, 0.12f, 3);
  EXPECT("an upside-down picture: still the top of the view", !said("left eye 0 ") && said(" 0 0 0 0 0 0 0, right eye ") && g_bad == 0);

  fresh(2, 1, 0);
  play(910, 11900, 0.9f, 1, 1);
  EXPECT("one texture for both eyes, the left one's bottom drawn over: that eye and place alone",
         said("left eye 0 0 0 0 0 0 0 ") && !said("left eye 0 0 0 0 0 0 0 0,") && said("right eye 0 0 0 0 0 0 0 0") && g_bad == 0);

  fresh(3, 0, 0);
  play(910, 11900, 0, 0, 0);
  EXPECT("a game with three sets", said("three sets of pictures in turn") && said("into the same memory 0 times"));
  fresh(1, 0, 0);
  play(910, 11900, 0, 1, 3);
  EXPECT("a game with one set: the same memory each time", said("draws into one set of pictures") && !said("into the same memory 0 times"));

  /* now and then only: looked at for the 10 s after it, then left alone again */
  fresh(2, 0, 0);
  play(100, 7100, 0, 0, 0), play(1, 11900, 0, 0, 0), play(400, 7100, 0, 0, 0);
  const int during = g_submits;
  play(1500, 7100, 0, 0, 0);
  const int then = g_submits;
  play(500, 7100, 0, 0, 0);
  EXPECT("one early frame: looked at for 10 s, then no more", during > 700 && then < 1850 && g_submits == then);

  /* the GPU stops: nothing more is asked of it, no harm */
  fresh(2, 0, 0);
  play(20, 11900, 0, 0.1f, 3);
  g_hang = 1;
  const int before = g_submits;
  play(100, 11900, 0, 0.1f, 3);
  EXPECT("a GPU that doesn't answer isn't asked again", g_submits - before <= 2);
  g_hang = 0;

  fresh(2, 0, 0);
  g_no_memory = 1;
  play(910, 11900, 0, 0.1f, 3);
  g_no_memory = 0;
  EXPECT("no memory: said once, the count is there all the same", g_allocs == 1 && !g_submits && said("no memory to look") && said("came while"));

  printf("%s: test_eye_reuse\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
