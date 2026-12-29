/* Whether a game draws over an eye picture TGOVR is still reading.
 *
 * PS VR's own pass read a frame's pictures between the reprojection's start and end events and gave an older frame's back
 * once it was done with them. TGOVR reads them as soon as they come, and takes longer: its filter and its compositor run
 * beside the game's own GPU work. A game that draws into two sets of pictures in turn has the older one back the moment it
 * hands the next frame over (Blood & Truth 1.11 waits for the events alone, never for the frame label, and hands a frame
 * over as early as right after the end event), so a pass that isn't through by then can read a picture with the next
 * one's rows in it: "the image at the top looks like it's tearing in some scenes, it flickers a bit" (747, 90 frames a
 * second, passes of up to 11.9 ms with 11.1 ms from frame to frame). Nothing in the log said whether that happens.
 *
 * So, for every composed frame: had the game's next one come before this one was read, and how long before. Only once that
 * is seen, for the 10 s after it: 16x32 places of each eye's picture, read on the GPU right before the compositor and right
 * after it (gpu/spots.c), and for the frames it happened to, which rows changed in between. Not changed: the game waits
 * for something else before it draws there, and a tear has another cause.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#include "vr2.h"
#include "spots_gcn.h"

#define COLS 16
#define ROWS 32
#define PITCH 64     /* a linear picture's, texels */
#define BANDS 8      /* the view from the top down, in eighths */
#define WINDOW_US 10000000ull

/* struct sk in gpu/spots.c */
struct spots_k {
  u32 src[8], dst[8];
  float x0, y0, dx, dy;
  s32 cols, rows, pad[2];
};
_Static_assert(sizeof(struct spots_k) == 96, "spots constants");

/* g_r.mem */
#define CONSTS_AT 0x1000 /* [before, after][eye], 256 bytes each */
#define CB_AT 0x2000     /* the two command buffers, 0x400 each */
#define LABEL_AT 0x3000
#define OUT_AT 0x4000    /* [before, after][eye] */
#define OUT_EYE (PITCH * ROWS * 4)
#define MEM_SIZE 0x10000
_Static_assert(sizeof k_spots_gcn <= CONSTS_AT, "the shader outgrew its space");
_Static_assert(OUT_AT + 4 * OUT_EYE <= MEM_SIZE, "spots memory");

static struct {
  u8 *mem;
  int off;
  u64 look_until;        /* the places are read until then */
  u32 seq;
  int before;            /* this frame's `before` went to the GPU */
  int due, flipped[2];   /* a frame's places to compare, once the label is there; the picture is upside down */
  u64 from;              /* the compositor began to read then */
  /* the 10 s report */
  u64 at, sum_us, max_us;
  u32 frames, early, unread, same, looked, over, rows[2][BANDS], windows, sets;
} g_r;

static u32 pm4(u32 op, u32 body) { return 0xc0000000u | ((body - 1) << 16) | (op << 8); }

/* every cache of this queue's shaders, the constants the CPU wrote and what other queues drew among it (as compose.c) */
static u32 acquire(u32 *cb, u32 n) {
  cb[n++] = pm4(0x58, 6);
  cb[n++] = (1u << 22) | (1u << 23) | (1u << 27) | (1u << 29);
  cb[n++] = 0xffffffffu, cb[n++] = 0xff, cb[n++] = 0, cb[n++] = 0, cb[n++] = 0x0a;
  return n;
}
static struct spots_k *consts(int after, int eye) { return (struct spots_k *)(g_r.mem + CONSTS_AT + 256 * (after * 2 + eye)); }
static u8 *places(int after, int eye) { return g_r.mem + OUT_AT + OUT_EYE * (after * 2 + eye); }
static volatile u32 *done_label(void) { return (volatile u32 *)(g_r.mem + LABEL_AT); }

static u32 dispatch(u32 *cb, u32 n, int after) {
  const u64 shader = (u64)g_r.mem;
  cb[n++] = pm4(0x76, 4), cb[n++] = 0x204, cb[n++] = 0, cb[n++] = 0, cb[n++] = 0;
  cb[n++] = pm4(0x76, 4), cb[n++] = 0x207, cb[n++] = 8, cb[n++] = 8, cb[n++] = 1;
  cb[n++] = pm4(0x76, 3), cb[n++] = 0x20c, cb[n++] = (u32)(shader >> 8), cb[n++] = (u32)(shader >> 40);
  const u32 rsrc1 = ((K_SPOTS_GCN_VGPRS - 1) / 4) | (((K_SPOTS_GCN_SGPRS - 1) / 8) << 6) | (0xc0u << 12) | (1u << 21);
  const u32 rsrc2 = (2u << 1) | (1u << 7) | (1u << 8) | (1u << 11);
  cb[n++] = pm4(0x76, 3), cb[n++] = 0x212, cb[n++] = rsrc1, cb[n++] = rsrc2;
  for (int e = 0; e < 2; e++) {
    const u64 a = (u64)consts(after, e);
    cb[n++] = pm4(0x76, 3), cb[n++] = 0x240, cb[n++] = (u32)a, cb[n++] = (u32)(a >> 32);
    cb[n++] = pm4(0x15, 4), cb[n++] = COLS / 8, cb[n++] = ROWS / 8, cb[n++] = 1, cb[n++] = 0x41;
  }
  return n;
}

static int setup(void) {
  g_r.mem = vr2_dalloc(MEM_SIZE, 0x10000);
  if (!g_r.mem) {
    g_r.off = 1;
    LOG("vr2: no memory to look where a picture is drawn over while it is read");
    return -1;
  }
  memcpy(g_r.mem, k_spots_gcn, sizeof k_spots_gcn);
  return 0;
}

/* The places of the last frame looked at, if it was one the game's next came too early for: which rows changed. A game's
 * next picture is a little different everywhere, so a row counts from two places on. */
static void compare(void) {
  if (!g_r.due || *done_label() != g_r.seq)
    return;
  g_r.due = 0, g_r.looked++;
  int any = 0;
  for (int e = 0; e < 2; e++) {
    u32 hit[BANDS] = {0};
    for (int j = 0; j < ROWS; j++) {
      const u32 *a = (const u32 *)(places(0, e) + j * PITCH * 4), *b = (const u32 *)(places(1, e) + j * PITCH * 4);
      int n = 0;
      for (int i = 0; i < COLS; i++) {
        const u32 x = a[i], y = b[i];
        int most = 0;
        for (int c = 0; c < 24 && x != y; c += 8) {
          const int d = (int)(x >> c & 255) - (int)(y >> c & 255);
          most = d > most ? d : -d > most ? -d : most;
        }
        n += most > 2;
      }
      if (n >= 2)
        hit[(g_r.flipped[e] ? ROWS - 1 - j : j) * BANDS / ROWS] = 1;
    }
    for (int k = 0; k < BANDS; k++)
      g_r.rows[e][k] += hit[k], any |= (int)hit[k];
  }
  g_r.over += (u32)any;
}

/* compose.c, right before a frame's pass goes to the GPU */
void reuse_before(const struct vr_frame *f) {
  const u64 now = sceKernelGetProcessTime();
  g_r.from = now, g_r.before = 0;
  if (g_r.off || now >= g_r.look_until || f->layer[0].kind == LAYER_SCREEN || (!g_r.mem && setup() != 0))
    return;
  compare();
  if (g_r.seq && *done_label() != g_r.seq)
    return; /* the GPU still has the last one's */
  g_r.due = 0;
  for (int e = 0; e < 2; e++) {
    const u32 *t = f->layer[0].tsharp[e], type = t[3] >> 28;
    if (type != 9 && type != 13)
      return; /* not a plain 2D picture: the shader's read is for those */
    struct eye_window w;
    vr_eye_window(&f->layer[0], e, &w);
    for (int after = 0; after < 2; after++) {
      struct spots_k *k = consts(after, e);
      memset(k, 0, sizeof *k);
      memcpy(k->src, t, 32);
      if (((k->src[1] >> 26) & 0xf) == 9) /* sRGB -> UNORM: the values as they are */
        k->src[1] &= ~(0xfu << 26);
      compose_rgba_tsharp(k->dst, (u64)places(after, e), COLS, ROWS, PITCH);
      k->x0 = (float)w.x, k->y0 = (float)w.y;
      k->dx = (float)w.w / COLS, k->dy = (float)w.h / ROWS;
      k->cols = COLS, k->rows = ROWS;
    }
    g_r.flipped[e] = f->layer[0].uv[e].scale_y < 0;
  }
  u32 *cb = (u32 *)(g_r.mem + CB_AT);
  const u32 n = dispatch(cb, acquire(cb, 0), 0);
  __asm__ volatile("mfence" ::: "memory");
  g_r.before = gen1_submit_acb(cb, n) == 0;
}

/* ... and right after: once the pass is done (its label), the same places again */
void reuse_after(volatile u32 *label, u32 v) {
  if (!g_r.before)
    return;
  u32 *cb = (u32 *)(g_r.mem + CB_AT + 0x400), n = 0;
  const u64 wait = (u64)label, done = (u64)done_label();
  cb[n++] = pm4(0x3c, 6); /* WAIT_REG_MEM, memory, equal, as filter.c's barrier */
  cb[n++] = 3 | (1u << 4);
  cb[n++] = (u32)wait, cb[n++] = (u32)(wait >> 32), cb[n++] = v, cb[n++] = 0xffffffffu;
  cb[n++] = 4;
  n = dispatch(cb, acquire(cb, n), 1);
  cb[n++] = pm4(0x49, 6); /* RELEASE_MEM: the stores in memory, then the label */
  cb[n++] = (1u << 16) | (1u << 17) | (1u << 15) | (5u << 8) | 0x14;
  cb[n++] = 1u << 29;
  cb[n++] = (u32)done, cb[n++] = (u32)(done >> 32), cb[n++] = g_r.seq + 1, cb[n++] = 0;
  __asm__ volatile("mfence" ::: "memory");
  if (gen1_submit_acb(cb, n) == 0)
    g_r.seq++;
  else
    g_r.before = 0;
}

static u64 picture(const struct vr_frame *f) { return tsharp_base(f->layer[0].tsharp[0]); }

static void report(u64 now) {
  if (!g_r.at)
    g_r.at = now;
  if (now - g_r.at < WINDOW_US)
    return;
  g_r.at = now;
  if (g_r.early) {
    const u64 avg = g_r.sum_us / g_r.early;
    LOG("vr2: the game's next frame came while TGOVR still read this one: %u of %u frames (%u not begun yet), %lu.%lu ms "
        "before the end on average, %lu.%lu at most; into the same memory %u times; the game draws into %s",
        g_r.early, g_r.frames, g_r.unread, avg / 1000, avg / 100 % 10, g_r.max_us / 1000, g_r.max_us / 100 % 10, g_r.same,
        g_r.sets == 1   ? "one set of pictures"
        : g_r.sets == 2 ? "two sets of pictures in turn"
        : g_r.sets == 3 ? "three sets of pictures in turn"
        : g_r.sets      ? "more than three sets of pictures, or moves them"
                        : "an unknown number of pictures");
    if (g_r.looked) {
      const u32 *l = g_r.rows[0], *r = g_r.rows[1];
      LOG("vr2: %u of those looked at in 512 places an eye: %u drawn over while they were read; the view in eighths from the "
          "top down, left eye %u %u %u %u %u %u %u %u, right eye %u %u %u %u %u %u %u %u", g_r.looked, g_r.over, l[0], l[1],
          l[2], l[3], l[4], l[5], l[6], l[7], r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
    }
  } else if (g_r.windows++ % 6 == 0) {
    LOG("vr2: all %u frames were read before the game's next one came", g_r.frames);
  }
  g_r.sum_us = g_r.max_us = 0;
  g_r.frames = g_r.early = g_r.unread = g_r.same = g_r.looked = g_r.over = 0;
  memset(g_r.rows, 0, sizeof g_r.rows);
}

/* The compositor is done with frame w (vr2.c's loop). */
void reuse_end(u32 w, const struct vr_frame *f) {
  const u64 now = sceKernelGetProcessTime();
  const u32 newest = __atomic_load_n(&g_vr.frame_w, __ATOMIC_ACQUIRE), since = newest - w;
  g_r.frames++;
  u32 sets = since ? g_r.sets : 4; /* the ring holds the last four: not enough of them to say so while behind */
  for (u32 k = 1; k < 4 && w > k && since + k < 4; k++)
    if (picture(&g_vr.frame[(w - k) & 3]) == picture(f)) {
      sets = k;
      break;
    }
  g_r.sets = sets;
  if (since) {
    const u64 came = g_vr.frame[(since < 4 ? w + 1 : newest + 1) & 3].handed_us, early = now > came ? now - came : 0;
    g_r.early++, g_r.sum_us += early;
    g_r.max_us = early > g_r.max_us ? early : g_r.max_us;
    g_r.unread += came <= g_r.from;
    for (u32 k = 1; k <= since && k < 4; k++)
      if (picture(&g_vr.frame[(w + k) & 3]) == picture(f)) {
        g_r.same++;
        break;
      }
    g_r.look_until = now + WINDOW_US;
    g_r.due = g_r.before;
  }
  if (g_r.due)
    compare();
  report(now);
}
