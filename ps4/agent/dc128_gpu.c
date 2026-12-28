/* DRIVECLUB in PS VR2: its frames to the headset (dc128.c sets its cameras).
 *
 * The game hands each finished frame's command buffers to the console in one call. Here their end is read first
 * (dc128_pm4.h): which camera of ours the frame was drawn from and where its HUD begins. Then it goes on with work of
 * ours put between, the game's own buffers never written to:
 *
 *   the game's buffers up to the HUD | GRAB: scene and depth into a slot of ours (and METER: how bright it is, for
 *   dc128_look.c) | the HUD's commands again, drawing
 *   into a picture of ours | TV: the HUD over the scene, into the display buffer | a label | the game's flip
 *
 * A frame thread waits for the label and hands the slot to the headset's side (vr2.c), which calls dc128_frame here
 * before it composes: the other eye is made from the drawn one and its depth (gpu/dc128.c) on Hmd2's queue. The HUD is
 * a panel in front of the player (dc128_panel, compose.c). Menus, replays and anything not drawn from a camera of ours
 * go to the headset whole, on a still screen.
 *
 * Anything this doesn't know (no room, a frame it can't cut) leaves the frame as the game made it.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "dc128.h"
#include "dc128_look.h"
#include "hooks_decl.h"
#include "dc128_gcn.h"

enum { GRAB, TV, CLEAR, SCATTER, GATHER, METER, PASSES };

struct dc { /* gpu/dc128.c struct dk */
  u32 a[8], b[8], c[8], d[8], e[8], out[8], out2[8], out3[8], s[4];
  s32 w, h, has, srgb;
  float z22, z32, shift, ncar, tx, ty;
  s32 hw, hh;
  float world[3][4], car[3][4], pad[8];
};
_Static_assert(sizeof(struct dc) == 448 && __builtin_offsetof(struct dc, s) == 256 && __builtin_offsetof(struct dc, world) == 320,
               "gpu/dc128.c struct dk");

#define W dc_wide() /* what the game draws */
#define H dc_high()
#define SLOTS 4 /* one drawn on the GPU, one ready, one on show, the other eye's last one */
#define MADE 2
#define HUD_MAX (768u << 10) /* bytes of the HUD's commands */
#define SMALL 0x6000u        /* a slot's constants, our packets, labels, its measured light */

/* what a frame was drawn from */
struct dc_shot {
  struct pose head;
  u64 pose_us;
  int eye;                     /* 0, 1; -1 between them */
  int seat;                    /* the driver's, behind a windscreen; 0: another view of the car */
  float pos[3], axes[9];       /* right, up, forward */
  float body[12];              /* the car: left, up, forward, place */
  float tx, ty, z22, z32;
};

enum { FREE, DRAWN /* the GPU has it */, READY /* handed over */, HELD /* the headset's side reads it */ };
struct slot {
  volatile u32 state;
  u32 serial;
  int vr;                 /* 1: a picture for the eyes, 0: for the still screen */
  int hud;                /* its HUD is in its own picture */
  int hud_srgb;           /* its colours were blended in light */
  int depth, metered;
  struct dc_shot shot;
  volatile u32 tv_wants;  /* the TV shows the picture made of this frame, if it is made in time (its serial; 0: none) */
  u8 *colour, *near, *hudpic, *small;
  u32 *hudcmd;
  u32 colour_t[8], near_t[8], hud_t[8];
  u64 sent_us, ready_us;
};
/* in a slot's `small` */
#define AT_GRAB 0x0
#define AT_TV 0x200
#define AT_METER 0x400
#define AT_P0 0x800
#define AT_P1 0xa00
#define AT_P2 0x1000
#define AT_LABELS 0x3000 /* u32 done; u64 clocks at +16 (start), +24 (scene), +32 (end), +40 (the frame's work begins), +48 and +56 (before and after the wait for the screen, where it was moved); u32 steps at +64 */
#define AT_TIMES 0x3200 /* DC_TIMES: up to 16 clock packets, then a clock for each of the game's buffers */
#define AT_LIGHT 0x4000 /* METER's: a row of 64 floats for each of its places down */
_Static_assert(AT_LIGHT + DC_METER_H * 256 <= SMALL, "a slot's small things");

static struct {
  volatile u32 lock;    /* the slots' states */
  volatile u32 ready;   /* the memory is there */
  u32 tried, serial;
  struct slot slot[SLOTS];
  u8 *made[MADE], *hit, *code, *work;
  u32 made_t[MADE][8], hit_t[8];
  u32 code_at[PASSES], vgprs[PASSES], sgprs[PASSES];
  u64 hud_bytes;
  /* the headset's side */
  volatile u32 made_left; /* the frame whose left picture is in made[0] (its serial) */
  struct slot *now, *own[2];
  u32 seq;
  int queue_off;
} g;

static const u32 k_bilinear[4] = {0x92, 0x00fff000, 0x05500000, 0}; /* clamped to the edge */

/* ---------------------------------------------------------------- pictures */
/* GCN T#s: linear ones of ours (tiling index 8), the game's display buffers (10, 2D thin) */
static void view(u32 t[8], u64 at, u32 w, u32 h, u32 pitch, u32 dfmt, u32 nfmt, u32 sel, u32 tile) {
  t[0] = (u32)(at >> 8);
  t[1] = (u32)((at >> 40) & 0xff) | (dfmt << 20) | (nfmt << 26);
  t[2] = (w - 1) | ((h - 1) << 14) | (4u << 28);
  t[3] = sel | (tile << 20) | (9u << 28);
  t[4] = (pitch - 1) << 13;
  t[5] = t[6] = t[7] = 0;
}
#define SEL_RGBA 0xfacu
#define SEL_BGRA 0xf2eu /* the bytes are B G R A */
#define SEL_X 0x924u

/* A display buffer as the game registered it (PS4 SceVideoOutBufferAttribute a): 0 = a format not read here. `raw`:
 * its bytes in their own order, to write them. */
int dc_display_view(u64 base, const u32 *a, int raw, u32 t[8]) {
  const u32 sel = a[0] == 0x80000000u ? SEL_BGRA : a[0] == 0x80002200u ? SEL_RGBA : 0; /* A8R8G8B8, A8B8G8R8 sRGB */
  if (!sel || a[3] != W || a[4] != H)
    return 0;
  view(t, base, a[3], a[4], a[5] ? a[5] : a[3], 10, 0, raw ? SEL_RGBA : sel, a[1] == 1 ? 8 : 10);
  if (g_dc.pro)
    t[6] |= 1u << 24; /* ALT_TILE_MODE, as dc_screen_hook has it drawn */
  return 1;
}

/* the size of one of its display buffers: how far apart it registered them (a tiled one is padded) */
static u64 display_bytes(const u32 *a) {
  const u32 pad = g_dc.pro ? 127 : 63;
  const u64 rows = (a[4] + pad) & ~pad, plain = (u64)(a[5] ? a[5] : a[3]) * rows * 4;
  const u64 b0 = (u64)g_vr.vo_buffers[0], b1 = (u64)g_vr.vo_buffers[1], apart = b1 > b0 ? b1 - b0 : b0 - b1;
  return b0 && b1 && apart >= plain && apart <= plain * 2 ? apart : plain;
}

static void rec_memory(void); /* dc128_rec.h */

/* The memory, on our own thread, once the game has its display buffers. Before the first frame goes to the headset:
 * the compositor sizes its pictures by what is left. */
static void take_memory(const u32 *a) {
  static const struct {
    const u32 *code;
    u32 bytes, vgprs, sgprs;
  } k[PASSES] = {{k_dc128_0, sizeof k_dc128_0, K_DC128_0_VGPRS, K_DC128_0_SGPRS}, {k_dc128_1, sizeof k_dc128_1, K_DC128_1_VGPRS, K_DC128_1_SGPRS},
                 {k_dc128_2, sizeof k_dc128_2, K_DC128_2_VGPRS, K_DC128_2_SGPRS}, {k_dc128_3, sizeof k_dc128_3, K_DC128_3_VGPRS, K_DC128_3_SGPRS},
                 {k_dc128_4, sizeof k_dc128_4, K_DC128_4_VGPRS, K_DC128_4_SGPRS}, {k_dc128_5, sizeof k_dc128_5, K_DC128_5_VGPRS, K_DC128_5_SGPRS}};
  g.tried = 1;
  if (g_dc.record && g_dc.record != DC_TIMES)
    rec_memory();
  g.hud_bytes = (display_bytes(a) + 0xffff) & ~0xffffull;
  const u64 colour = (W * H * 4 + 0xffff) & ~0xffffull, near = (W * H * 2 + 0xffff) & ~0xffffull;
  const u64 small = (SLOTS * (SMALL + HUD_MAX) + 0xffff) & ~0xffffull;
  u8 *mem = vr2_dalloc(0x20000, 0x10000), *cmd = mem ? vr2_dalloc(small, 0x10000) : 0;
  int ok = cmd != 0;
  if (ok && g_dc.record == DC_LOOK) { /* no pictures: nothing is sent */
    for (u32 i = 0; i < SLOTS; i++)
      g.slot[i].colour = g.slot[i].near = g.slot[i].hudpic = mem, g.slot[i].small = cmd + (u64)i * SMALL,
      g.slot[i].hudcmd = (u32 *)(cmd + SLOTS * SMALL + (u64)i * HUD_MAX);
    LOG("dc128: it only looks: no pictures, nothing of ours goes to the GPU");
    g.code = mem, g.work = mem + 0x10000;
    __atomic_store_n(&g.ready, 1, __ATOMIC_RELEASE);
    return;
  }
  for (u32 i = 0; ok && i < SLOTS; i++) {
    struct slot *s = &g.slot[i];
    s->colour = vr2_dalloc(colour, 0x10000), s->near = s->colour ? vr2_dalloc(near, 0x10000) : 0;
    s->hudpic = s->near ? vr2_dalloc(g.hud_bytes, 0x10000) : 0;
    s->small = cmd + (u64)i * SMALL, s->hudcmd = (u32 *)(cmd + SLOTS * SMALL + (u64)i * HUD_MAX);
    ok = s->hudpic != 0;
    if (!ok)
      break;
    view(s->colour_t, (u64)s->colour, W, H, W, 10, 0, SEL_RGBA, 8);
    view(s->near_t, (u64)s->near, W, H, W, 2, 7, SEL_X, 8);
    dc_display_view((u64)s->hudpic, a, 0, s->hud_t);
  }
  for (u32 i = 0; ok && i < MADE; i++) {
    g.made[i] = vr2_dalloc(colour, 0x10000);
    ok = g.made[i] != 0;
    view(g.made_t[i], (u64)g.made[i], W, H, W, 10, 0, SEL_RGBA, 8);
  }
  g.hit = ok ? vr2_dalloc(colour, 0x10000) : 0;
  if (!g.hit) {
    LOG("dc128: no memory for its pictures: DRIVECLUB stays a flat picture");
    vr2_notify("Ghost VR: there isn't enough memory left for DRIVECLUB in VR. Restart the game, please.");
    return;
  }
  view(g.hit_t, (u64)g.hit, W, H, W, 4, 4, SEL_X, 8);
  g.code = mem, g.work = mem + 0x10000;
  u32 at = 0;
  for (int i = 0; i < PASSES; i++) {
    memcpy(g.code + at, k[i].code, k[i].bytes);
    g.code_at[i] = at, g.vgprs[i] = k[i].vgprs, g.sgprs[i] = k[i].sgprs;
    at = (at + k[i].bytes + 255) & ~255u;
  }
  LOG("dc128: %u frames of %ux%u, %lu MB in all", SLOTS, W, H, (SLOTS * (colour + near + g.hud_bytes) + (MADE + 1) * colour + small) >> 20);
  __atomic_store_n(&g.ready, 1, __ATOMIC_RELEASE);
}

/* ---------------------------------------------------------------- the game's memory, read safely */
struct vq { /* SceKernelVirtualQueryInfo */
  u64 lo, hi, offset;
  s32 prot, type;
  u32 bits;
  char name[36];
};
_Static_assert(sizeof(struct vq) == 72, "SceKernelVirtualQueryInfo");
static struct { /* the game's submit thread only */
  u64 lo, hi, at;
  s32 prot;
} g_range[64];
static u64 g_range_now;
static u32 g_asked_no, g_asked; /* questions to the kernel, for the 10 s line */
static int mapped(u64 at, u32 n, s32 prot) {
  u32 k = (u32)(at >> 21) % 64;
  for (u32 i = 0; i < 4; i++) {
    const u32 j = (k + i) % 64;
    if (at >= g_range[j].lo && at + n <= g_range[j].hi && g_range_now - g_range[j].at < 1000000)
      return (g_range[j].prot & prot) == prot;
  }
  struct vq q;
  g_asked++;
  memset(&q, 0, sizeof q);
  if (at < 0x100000 || at >> 47 || !sceKernelVirtualQuery)
    return 0;
  if (sceKernelVirtualQuery((const void *)at, 0, &q, sizeof q) != 0 || !(q.prot & 1) || at < q.lo || at + n > q.hi) {
    g_asked_no++;
    return 0;
  }
  for (u32 i = 1; i < 4; i++) /* the oldest of its places */
    if (g_range[(k + i) % 64].at < g_range[k].at)
      k = (k + i) % 64;
  g_range[k].lo = q.lo, g_range[k].hi = q.hi, g_range[k].at = g_range_now, g_range[k].prot = q.prot;
  return (q.prot & prot) == prot;
}
static int readable(u64 at, u32 n) { return mapped(at, n, 1); }

/* The game's commands are in memory the CPU doesn't cache: 90 MB a second, 16 bytes at a time. Which way of reading is
 * the fastest there is found out by using each in turn for the first frames. */
#define WAYS 3
static struct {
  u64 ns[WAYS], bytes[WAYS];
  u32 turn, best; /* 1 + the way, 0: not known yet */
} g_way;
static void read_as(int way, void *to, const void *from, u64 n) {
#ifdef __x86_64__
  typedef long long v2 __attribute__((vector_size(16)));
  const u8 *p = from;
  u8 *o = to;
  while (n && ((u64)p & 31)) {
    u32 v = *(const volatile u32 *)p;
    *(u32 *)o = v, p += 4, o += 4, n -= 4;
  }
  __asm__ volatile("mfence" ::: "memory");
  for (; n >= 64; n -= 64, p += 64, o += 64) {
    if (way == 0) {
      v2 a, b, c, d;
      __asm__ volatile("vmovntdqa (%4), %0\n\tvmovntdqa 16(%4), %1\n\tvmovntdqa 32(%4), %2\n\tvmovntdqa 48(%4), %3"
                       : "=x"(a), "=x"(b), "=x"(c), "=x"(d) : "r"(p) : "memory");
      __builtin_memcpy(o, &a, 16), __builtin_memcpy(o + 16, &b, 16), __builtin_memcpy(o + 32, &c, 16), __builtin_memcpy(o + 48, &d, 16);
    } else if (way == 1) {
      __asm__ volatile("vmovntdqa (%0), %%ymm0\n\tvmovntdqa 32(%0), %%ymm1\n\tvmovdqu %%ymm0, (%1)\n\tvmovdqu %%ymm1, 32(%1)"
                       : : "r"(p), "r"(o) : "memory", "ymm0", "ymm1");
    } else {
      __asm__ volatile("vmovdqa (%0), %%ymm0\n\tvmovdqa 32(%0), %%ymm1\n\tvmovdqu %%ymm0, (%1)\n\tvmovdqu %%ymm1, 32(%1)"
                       : : "r"(p), "r"(o) : "memory", "ymm0", "ymm1");
    }
  }
  __asm__ volatile("vzeroupper" ::: "memory", "ymm0", "ymm1");
  memcpy(o, p, n);
#else
  (void)way;
  memcpy(to, from, n);
#endif
}
static u64 g_read_bytes; /* this frame's */
static void read_fast(void *to, const void *from, u64 n) {
  g_read_bytes += n;
  if (g_way.best || n < 4096) {
    read_as(g_way.best ? (int)g_way.best - 1 : 0, to, from, n);
    return;
  }
  const int way = (int)(g_way.turn++ % WAYS);
  const u64 t = now_us();
  read_as(way, to, from, n);
  g_way.ns[way] += (now_us() - t) * 1000, g_way.bytes[way] += n;
  if (g_way.turn < 60 * WAYS)
    return;
  u32 best = 0;
  u64 mb[WAYS];
  for (u32 i = 0; i < WAYS; i++) {
    mb[i] = g_way.bytes[i] * 1000 / (g_way.ns[i] + 1);
    if (mb[i] > mb[best] + mb[best] / 16)
      best = i;
  }
  g_way.best = best + 1;
  LOG("dc128: the game's commands are read at %lu, %lu or %lu MB/s: way %u", mb[0], mb[1], mb[2], best);
}

/* ---------------------------------------------------------------- a frame, read */
#define MAX_DCB 128 /* a race's frame has 50 to 75 */
struct frame_read {
  u32 count, from;    /* the game's buffers; those from `from` on are read */
  u32 *copy[MAX_DCB]; /* in memory of ours */
  u32 n[MAX_DCB];     /* dwords */
  int cut_dcb;        /* where the HUD begins (the end of the scene's last draw into the display buffer), -1 not known */
  u32 cut_at;
  int first_dcb; /* the first of them that draws into the display buffer, -1 none */
};
static struct dc_scan g_scan, g_look_scan, g_at_cut; /* the last: as it stands where the HUD begins */
static struct frame_read g_read;
static struct dc_depth g_depth_at;
static u8 *g_copy; /* the commands as read */
static struct { /* for the 10 s line */
  u64 bytes;
  u32 frames, parts, most_parts, no_glow, far, most_far; /* far: how many buffers from the end the composite is */
  const char *why; /* the last frame that was left alone */
  u32 why_n;
} g_look;
#define COPY_MAX (12u << 20)
#define END_BYTES (384u << 10) /* what is read at most for the composite: 77 to 112 KB in races */
#define END_BUFFERS 32u

static u32 dc_max_u(u32 a, u32 b) { return a > b ? a : b; }
static void note_cut(struct frame_read *r, int dcb, u32 at) {
  r->cut_dcb = dcb, r->cut_at = at;
  memcpy(&g_at_cut, &g_scan, sizeof g_at_cut);
}
static int dcb_ok(void *const *dcb, const u32 *bytes, u32 i) {
  return dcb[i] && !((u64)dcb[i] & 3) && !(bytes[i] & 3) && bytes[i] && bytes[i] <= 0x3ffffc && readable((u64)dcb[i], bytes[i]);
}

/* what was read, gone through from its first buffer on */
static void scan_read(struct frame_read *r, const struct dc_world *w) {
  dc_scan_clear(&g_scan);
  r->cut_dcb = r->first_dcb = -1, r->cut_at = 0;
  for (u32 i = r->from; i < r->count; i++) {
    const u32 *p = r->copy[i], n = r->n[i];
    u32 k = 0, over = 0; /* where a packet that counts the dwords after it stops */
    while (k < n) {
      const u32 len = dc_packet_len(p, k, n);
      if (!len) {
        g_scan.bad = 1;
        break;
      }
      const int type3 = PM4_TYPE(p[k]) == 3, what = type3 ? dc_scan_packet(&g_scan, w, p + k) : DC_OTHER;
      const u32 op = type3 ? PM4_OP(p[k]) : 0;
      k += len;
      if (r->first_dcb < 0 && g_scan.display_draws)
        r->first_dcb = (int)i;
      if (op == OP_COND_EXEC || op == OP_PRED_EXEC)
        over = dc_max_u(over, k + (p[k - 1] & 0x3fff));
      if (what == DC_DISPLAY_SCENE)
        g_scan.counted = k < over, note_cut(r, (int)i, k); /* those before the cut are done by then */
    }
  }
}

/* The end of the frame, back to its composite. 0 = nothing is known of it; else r->cut_dcb >= 0 tells where its HUD
 * begins. The last buffer is read in any case (its last 64 dwords are the flip's place: not part of it). */
static int read_frame(struct frame_read *r, const struct dc_world *w, u32 count, void *const *dcb, const u32 *bytes) {
  u32 at = 0, more = 0;
  int found = 0, may = -1; /* may: the buffer with a draw that may be it, once what was set before it is known */
  dc_scan_clear(&g_scan);
  r->count = r->from = count, r->cut_dcb = r->first_dcb = -1, r->cut_at = 0;
  for (u32 i = count; i-- > 0;) {
    if (!dcb_ok(dcb, bytes, i)) {
      static u32 n;
      LOG_FIRST(n, 6, "dc128: buffer %u of %u can't be read: %p, %u bytes", i, count, dcb[i], bytes[i]);
      break;
    }
    if (at + bytes[i] > END_BYTES || count - i > END_BUFFERS)
      break;
    r->copy[i] = (u32 *)(g_copy + at), r->n[i] = bytes[i] / 4 - (i + 1 == count ? DC_TAIL : 0);
    read_fast(r->copy[i], dcb[i], bytes[i]);
    at += (bytes[i] + 63) & ~63u;
    r->from = i;
    if (!found && may >= 0) {
      dc_scan_clear(&g_look_scan);
      for (int j = (int)i; j < may; j++)
        dc_scan_on(&g_look_scan, r->copy[j], r->n[j]);
      const int is = dc_has_composite(&g_look_scan, w, r->copy[may], r->n[may]);
      found = is == 1, may = is ? may : -1;
    }
    if (!found) {
      dc_scan_clear(&g_look_scan);
      const int is = dc_has_composite(&g_look_scan, w, r->copy[i], r->n[i]);
      found = is == 1, may = is == 2 && may < 0 ? (int)i : may;
    }
    if (!found)
      continue;
    scan_read(r, w);
    if (g_scan.post || ++more > 2) /* the glow comes just before it: in a buffer of its own now and then */
      break;
  }
  if (r->cut_dcb >= 0) {
    const u32 far = count - (u32)r->cut_dcb;
    g_look.far += far, g_look.most_far = dc_max_u(g_look.most_far, far);
  }
  return found || r->from < count;
}

/* The game's unpacked copy of the depth (dc128_pm4.h): one buffer a frame is looked through, at most, first where it was
 * the last time, seen from the end, then on either side of it; then all of them again and to their ends, for it is not
 * always near a buffer's start. Once it is known, again every two seconds. */
#define DEPTH_FAR 40u /* buffers from the end: 25 to 31 in races */
#define DEPTH_ROUND (2 * 2 * DEPTH_FAR) /* there and on either side: up to twice as far */
static struct {
  u32 far, step, misses;
  u64 next;
} g_depth_look = {27, 0, 0, 0};
static void look_for_depth(u64 now, u32 count, void *const *dcb, const u32 *bytes) {
  if (g_dc.pro) { /* there is no such copy then, and the game says where it is */
    dc_pro_depth(&g_depth_at);
    dc_pro_tick(now, mapped);
    return;
  }
  if (now < g_depth_look.next)
    return;
  u32 far = 0;
  int whole;
  do {
    const u32 k = g_depth_look.step++, side = k % DEPTH_ROUND, off = (side + 1) / 2;
    whole = k >= DEPTH_ROUND;
    if (k >= 2 * DEPTH_ROUND) { /* gone through all of it, twice: not there */
      g_depth_look.step = 0;
      if (++g_depth_look.misses > 2)
        g_depth_at.base = 0;
      g_depth_look.next = now + 500000;
      return;
    }
    far = side & 1 ? g_depth_look.far + off : off < g_depth_look.far ? g_depth_look.far - off : 0;
  } while (far < 2 || far > count || far > 2 * DEPTH_FAR || bytes[count - far] < 1024);
  const u32 i = count - far;
  if (!dcb_ok(dcb, bytes, i) || bytes[i] > END_BYTES)
    return;
  u8 *to = g_copy + (1u << 20);
  struct dc_depth d;
  /* mostly it is near the buffer's start */
  const u32 head = bytes[i] < 8192 ? bytes[i] : 8192;
  read_fast(to, dcb[i], head);
  int is = dc_depth_copy(&g_look_scan, (const u32 *)to, head / 4, W, H, &d);
  if (!is && head < bytes[i] && whole) {
    read_fast(to + head, (const u8 *)dcb[i] + head, bytes[i] - head);
    is = dc_depth_copy(&g_look_scan, (const u32 *)to, bytes[i] / 4, W, H, &d);
  }
  if (!is)
    return;
  if (d.base != g_depth_at.base || d.w != g_depth_at.w || d.h != g_depth_at.h || d.z_info != g_depth_at.z_info) {
    static u32 n;
    LOG_FIRST(n, 6, "dc128: the scene's depth: 0x%lx, %ux%u, info %x (%u buffers from the end)", d.base, d.w, d.h, d.z_info, far);
  }
  g_depth_at = d;
  g_depth_look.far = far, g_depth_look.step = g_depth_look.misses = 0, g_depth_look.next = now + 2000000;
}

/* The frame's camera from its own constants: place, axes, extents and depth out of its view-projection. */
static int shot_of(struct dc_shot *o, const struct dc_call *c, const float *vp) {
  float x[3] = {vp[0], vp[4], vp[8]}, y[3] = {vp[1], vp[5], vp[9]}, z[3] = {vp[2], vp[6], vp[10]}, f[3] = {vp[3], vp[7], vp[11]};
  const float fl = dc_sqrt(dc_dot(f, f)), xl = dc_sqrt(dc_dot(x, x)), yl = dc_sqrt(dc_dot(y, y));
  if (!(fl > 0.5f && fl < 2) || !(xl > 0.05f && xl < 20) || !(yl > 0.05f && yl < 20))
    return 0;
  memset(o, 0, sizeof *o);
  o->head = c->head, o->pose_us = c->t, o->eye = c->eye, o->seat = c->camera != 0;
  memcpy(o->pos, c->pos, 12), memcpy(o->body, c->body, sizeof o->body);
  o->tx = fl / xl, o->ty = fl / yl;
  o->z22 = -dc_dot(z, f) / (fl * fl), o->z32 = (dc_dot(z, c->pos) + vp[14]);
  dc_frame_turn(c, vp, &o->head);
  dc_unit(f), dc_unit(x);
  if (dc_dot(f, c->axes + 6) < 0)
    return 0;
  const float e = dc_dot(x, f);
  for (int k = 0; k < 3; k++)
    x[k] -= e * f[k];
  dc_unit(x);
  if (dc_dot(x, c->axes) > 0) /* theirs points left */
    x[0] = -x[0], x[1] = -x[1], x[2] = -x[2];
  o->axes[3] = x[1] * f[2] - x[2] * f[1], o->axes[4] = x[2] * f[0] - x[0] * f[2], o->axes[5] = x[0] * f[1] - x[1] * f[0];
  if (dc_dot(o->axes + 3, c->axes + 3) < 0)
    for (int k = 3; k < 6; k++)
      o->axes[k] = -o->axes[k];
  memcpy(o->axes, x, 12), memcpy(o->axes + 6, f, 12);
  return 1;
}

/* ---------------------------------------------------------------- slots */
static struct slot *slot_take(void) {
  struct slot *s = 0;
  dc_lock(&g.lock);
  for (u32 i = 0; i < SLOTS && !s; i++)
    if (g.slot[i].state == FREE)
      s = &g.slot[i];
  if (s)
    s->state = DRAWN, s->serial = ++g.serial;
  dc_unlock(&g.lock);
  return s;
}
static void slot_free(struct slot *s) { __atomic_store_n(&s->state, FREE, __ATOMIC_RELEASE); }
static volatile u32 *done_of(struct slot *s) { return (volatile u32 *)(s->small + AT_LABELS); }

/* ---------------------------------------------------------------- our packets between the game's */
static u32 *cs_done(u32 *o) { /* every compute pass so far has ended (EVENT_WRITE CS_PARTIAL_FLUSH) */
  o[0] = PM4_3(OP_EVENT_WRITE, 1), o[1] = 7u | 4u << 8;
  return o + 2;
}
static struct dc_shader shader(int pass) { return (struct dc_shader){(u64)g.code + g.code_at[pass], g.vgprs[pass], g.sgprs[pass]}; }
static u32 *settle(u32 *o, u64 label, u32 value) { /* what was drawn is in memory, and read from there */
  o = cs_done(o);
  o = dc_eop(o, label, value, 0);
  o = dc_wait(o, label, value);
  return dc_acquire(o);
}

/* the scene (and its depth) into the slot, the HUD's picture emptied */
static u32 *grab(u32 *o, struct slot *s, const u32 *attr, u64 display, int clear, u32 step) {
  struct dc *k = (struct dc *)(s->small + AT_GRAB);
  const u64 labels = (u64)(s->small + AT_LABELS);
  memset(k, 0, sizeof *k);
  dc_display_view(display, attr, 0, k->a);
  memcpy(k->out, s->colour_t, 32), memcpy(k->out2, s->near_t, 32), memcpy(k->s, k_bilinear, 16);
  k->w = W, k->h = H, k->z22 = s->shot.z22, k->z32 = s->shot.z32;
  u32 gx = (W + 7) / 8, gy = (H + 7) / 8;
  if (s->depth) {
    k->has |= 1;
    /* as the game's own shaders read it: 32-bit floats, the depth target's tiling */
    view(k->b, g_depth_at.base, W, H, g_depth_at.w, 4, 7, SEL_X, g_depth_at.z_info >> 20 & 7);
  }
  if (clear) {
    k->has |= 2, k->hw = 2048, k->hh = (s32)(g.hud_bytes / 8192);
    view(k->out3, (u64)s->hudpic, 2048, (u32)k->hh, 2048, 10, 0, SEL_RGBA, 8); /* every byte, whatever its tiling */
    gx = dc_max_u(2048, W + 7) / 8, gy = (u32)(k->hh > (s32)H ? k->hh : (s32)H) / 8 + 1;
  }
  const struct dc_shader sh = shader(GRAB);
  o = settle(o, labels + 64, step);
  o = dc_eop(o, labels + 24, 0, 1);
  o = dc_dispatch(o, &sh, (u64)k, gx, gy);
  if (s->metered) {
    struct dc *m = (struct dc *)(s->small + AT_METER);
    const struct dc_shader light = shader(METER);
    memset(m, 0, sizeof *m);
    memcpy(m->a, g_scan.copies, 32), memcpy(m->s, k_bilinear, 16);
    view(m->out, (u64)(s->small + AT_LIGHT), DC_METER_W, DC_METER_H, 64, 4, 7, SEL_X, 8);
    m->w = DC_METER_W, m->h = DC_METER_H;
    dc_meter_part(g_scan.copies, dc_wide(), dc_high(), &m->tx, &m->ty, &m->shift);
    o = dc_dispatch(o, &light, (u64)m, DC_METER_W / 8, DC_METER_H / 8);
  }
  return settle(o, labels + 64, step + 1);
}
/* The game draws the eyes in turn, and the TV shows it all: shown as drawn, its picture would jump from side to side. So
 * the TV gets the left eye's view of the frame before this one: drawn, or made for the headset when that frame was the
 * right eye's. The made one is ready while this frame is still being drawn: tv_made puts it in then. Until then, and
 * when it comes too late, the newest left picture there is. */
static struct {
  struct slot *slot;
  u32 serial;
  int eye;
} g_before, g_left; /* the frame sent before this one; the last one for the left eye. The game's submit thread's */
static int still_there(const struct slot *s, u32 serial) { return s && s->serial == serial; }
static void tv_made(u32 serial) { /* made[0] is the left picture of that frame now */
  __atomic_store_n(&g.made_left, serial, __ATOMIC_SEQ_CST);
  for (u32 i = 0; serial && i < SLOTS; i++)
    if (__atomic_load_n(&g.slot[i].tv_wants, __ATOMIC_SEQ_CST) == serial)
      *(volatile u32 *)(g.slot[i].small + AT_TV) = g.made_t[0][0]; /* (the rest of the T# is the same) */
}
static u32 *tv(u32 *o, struct slot *s, const u32 *attr, u64 display, u32 step) {
  struct dc *k = (struct dc *)(s->small + AT_TV);
  u32 wants = 0;
  memset(k, 0, sizeof *k);
  memcpy(k->a, s->colour_t, 32), memcpy(k->b, s->hud_t, 32), memcpy(k->s, k_bilinear, 16);
  if (s->shot.eye >= 0 && still_there(g_before.slot, g_before.serial) && g_before.eye >= 0) {
    if (g_before.eye == 0)
      memcpy(k->a, g_before.slot->colour_t, 32);
    else if (g.made_t[0][1] == s->colour_t[1])
      wants = g_before.serial;
  }
  if (s->shot.eye == 1 && g_before.eye != 0 && g_left.slot != s && still_there(g_left.slot, g_left.serial))
    memcpy(k->a, g_left.slot->colour_t, 32);
  k->has = s->hud ? 1 : 0;
  dc_display_view(display, attr, 1, k->out);
  k->w = W, k->h = H;
  k->srgb = s->hud_srgb;
  __atomic_store_n(&s->tv_wants, wants, __ATOMIC_SEQ_CST);
  if (wants && __atomic_load_n(&g.made_left, __ATOMIC_SEQ_CST) == wants)
    *(volatile u32 *)k = g.made_t[0][0];
  const struct dc_shader sh = shader(TV);
  o = settle(o, (u64)(s->small + AT_LABELS + 64), step);
  o = dc_dispatch(o, &sh, (u64)k, (W + 7) / 8, (H + 7) / 8);
  return cs_done(o);
}

/* The glow of lamps and the sky, weaker: the numbers its copies are times, before the frame goes to the GPU. The game
 * writes them for each frame into memory it takes in turn; one that has ours in it already wasn't written again. */
static void glow(u64 post, float share) {
  static struct {
    u64 at;
    float now[3 * DC_GLOW_COPIES];
  } done[8];
  static u32 turn;
  const u64 at = post + DC_POST_GLOW;
  if (!post || !(share >= 0 && share < 1) || !mapped(at, DC_GLOW_COPIES * 16, 3))
    return;
  float v[3 * DC_GLOW_COPIES];
  volatile float *p = (volatile float *)DC_AT(at);
  for (int i = 0; i < 3 * DC_GLOW_COPIES; i++) {
    v[i] = p[i / 3 * 4 + i % 3];
    if (!(v[i] >= 0 && v[i] < 100))
      return; /* not what is known */
  }
  for (int i = 0; i < 8; i++)
    if (done[i].at == at && memcmp(done[i].now, v, sizeof v) == 0)
      return;
  int k = (int)(turn++ % 8);
  for (int i = 0; i < 8; i++)
    if (done[i].at == at)
      k = i;
  done[k].at = at;
  for (int i = 0; i < 3 * DC_GLOW_COPIES; i++)
    p[i / 3 * 4 + i % 3] = done[k].now[i] = v[i] * share;
}

/* The HUD's commands again, drawing into the slot's picture: one part for each of the game's buffers it is in.
 * -> how many parts, 0 = it can't be */
struct parts {
  u32 n;
  void *at[MAX_DCB];
  u32 bytes[MAX_DCB];
  int of[MAX_DCB]; /* the game's buffer it stands for */
};
static int hud_again(struct slot *s, const struct frame_read *r, struct parts *p, void **ccb, const u32 *cbytes) {
  static struct dc_scan c; /* the registers from where the HUD begins */
  memcpy(&c, &g_at_cut, sizeof c);
  struct dc_hud h = {.display = c.display, .target = (u64)s->hudpic, .base = c.ctx[CX_CB_COLOR(0)], .info = c.ctx[CX_CB_COLOR(0) + CB_INFO],
                     .blend = c.ctx[CX_CB_BLEND0], .mask = c.ctx[CX_CB_TARGET_MASK]};
  u32 *o = s->hudcmd, *const end = o + HUD_MAX / 4;
  p->n = 0;
  for (u32 i = (u32)r->cut_dcb; i < r->count; i++) {
    const u32 *q = r->copy[i], n = r->n[i];
    u32 *const from = o;
    for (u32 k = i == (u32)r->cut_dcb ? r->cut_at : 0; k < n;) {
      const u32 len = dc_packet_len(q, k, n);
      if (!len)
        return 0;
      if (PM4_TYPE(q[k]) == 3) {
        dc_scan_sets(&c, q + k);
        o = dc_hud_packet(&h, &c, q + k, len, o, end);
        if (!o)
          return 0;
      }
      k += len;
    }
    if (o == from) {
      if (i != (u32)r->cut_dcb && ccb && cbytes && cbytes[i])
        return 0; /* nothing left to send its constant engine's part with */
      continue;
    }
    p->at[p->n] = from, p->bytes[p->n] = (u32)((u8 *)o - (u8 *)from), p->of[p->n] = (int)i;
    if (p->bytes[p->n++] > 0x3ffffc)
      return 0;
    o += (16 - ((u64)(o - s->hudcmd) & 15)) & 15; /* the next one on a cache line */
  }
  s->hud_srgb = (h.first_info >> 8 & 7) == 6; /* the target's NUMBER_TYPE */
  return h.into ? (int)p->n : 0;
}

/* ---------------------------------------------------------------- the frame, with our work in it */
#define MAX_OUT (MAX_DCB + 8 + 16)
struct out {
  u32 n;
  void *dcb[MAX_OUT], *ccb[MAX_OUT];
  u32 dcb_bytes[MAX_OUT], ccb_bytes[MAX_OUT];
};
static void put(struct out *o, void *d, u32 bytes, void *c, u32 cbytes) {
  o->dcb[o->n] = d, o->dcb_bytes[o->n] = bytes, o->ccb[o->n] = cbytes ? c : 0, o->ccb_bytes[o->n++] = cbytes;
}

static struct { /* for the 10 s line */
  u32 vr, flat, plain, uncut, flatdepth, lost, noslot;
  u64 scan_us, scan_max, draw_us, draw_max, ours_us;
  u32 hud_draws, timed, idle_in, late_wait; /* idle_in: with the wait for the screen in their time; late_wait: moved to where the screen is drawn to */
  u64 idle_us;
} g_n;
static u32 g_no_clock; /* the console refused a frame with its first buffer in two */
static const char *g_why_uncut = "";
static u32 g_unflipped; /* calls that sent commands without a flip */

/* ---- where a frame's time goes (g_dc.record == DC_TIMES, checks only): the GPU's clock behind every sixth of the game's
 * buffers, other ones each frame, from the end of its wait for the screen */
#define TIMES_STEP 6u
#define TIMES_CLOCK(s) ((volatile u64 *)((s)->small + AT_TIMES + 0x400))
_Static_assert(AT_TIMES + 0x400 + 128 * 8 <= AT_LIGHT && 16 * 24 <= 0x400, "the clocks between the buffers");
static struct {
  u64 us[128];
  u32 n[128], bytes[128];
} g_times;
static void put_time(struct out *o, struct slot *s, u32 i, u32 bytes) {
  if (g_dc.record != DC_TIMES || !s->vr || i >= 128 || (i + s->serial) % TIMES_STEP)
    return;
  if (i / TIMES_STEP >= 16)
    return;
  u32 *p = (u32 *)(s->small + AT_TIMES + i / TIMES_STEP * 24), *q = dc_eop(p, (u64)&TIMES_CLOCK(s)[i], 0, 1);
  g_times.bytes[i] = bytes;
  put(o, p, (u32)((u8 *)q - (u8 *)p), 0, 0);
}
static int dc_put_time(char *to, u32 i, u32 us, u32 bytes) { /* " 12:3456/789" */
  char d[12];
  int n = 0;
  const u32 v[3] = {i, us, bytes >> 10};
  for (int k = 0; k < 3; k++) {
    int m = 0;
    u32 x = v[k];
    to[n++] = " :/"[k];
    do
      d[m++] = (char)('0' + x % 10), x /= 10;
    while (x);
    while (m)
      to[n++] = d[--m];
  }
  return n;
}
static void times_log(void) {
  char line[256];
  for (u32 i = 0; i < 128;) {
    u32 at = 0;
    for (; i < 128 && at < sizeof line - 40; i++)
      if (g_times.n[i])
        at += (u32)dc_put_time(line + at, i, (u32)(g_times.us[i] / g_times.n[i]), g_times.bytes[i]);
    line[at] = 0;
    if (at)
      LOG("dc128: times:%s", line);
  }
  memset(&g_times, 0, sizeof g_times);
}

static int build(struct out *o, struct slot *s, const struct frame_read *r, const u32 *attr, u64 display, const u32 *tail, void **dcb, u32 *bytes, void **ccb, u32 *cbytes) {
  const u32 last = r->count - 1;
  const u64 labels = (u64)(s->small + AT_LABELS);
  static struct parts hud;
  int cut = s->vr && g_scan.hud && r->cut_dcb >= 0 && r->cut_at && setting(VRSET_HUD) != 1;
  g_why_uncut = "";
  if (cut && (g_scan.bad || g_scan.counted))
    cut = 0, g_why_uncut = g_scan.bad ? "commands not known here" : "counted commands";
  if (cut && !hud_again(s, r, &hud, ccb, cbytes))
    cut = 0, g_why_uncut = "the HUD's commands don't fit";
  *done_of(s) = 0;
  memset(s->small + AT_LABELS, 0, 256);
  if (g_dc.record == DC_TIMES)
    memset((void *)TIMES_CLOCK(s), 0, 128 * 8);
  o->n = 0;
  s->hud = cut;
#define CCB(i) (ccb && cbytes ? ccb[i] : 0), (ccb && cbytes ? cbytes[i] : 0)
  u32 *p = (u32 *)(s->small + AT_P0), *q = dc_eop(p, labels + 16, 0, 1);
  put(o, p, (u32)((u8 *)q - (u8 *)p), 0, 0);
  const u32 step = s->serial * 8;
  /* The first buffer in two, the GPU's clock between them, once its wait for the screen is over. The wait itself goes to
   * where the frame first draws into the display buffer: the scene has targets of its own, so the GPU begins it as soon as
   * the frame before is done, and one frame that takes long eats into the next one's spare time, not into the screen's. */
  u32 first = 0;
  u32 *wait = 0;
  const u32 begun = s->vr && !g_no_clock && last && (!cut || r->cut_dcb) ? dc_after_wait(dcb[0], bytes[0] / 4) : 0;
  if (begun && begun < bytes[0] / 4) {
    p = (u32 *)(s->small + AT_P0 + 0x80), q = dc_eop(p, labels + 40, 0, 1);
    if (cut && r->first_dcb == r->cut_dcb && begun > DC_WAIT_LEN)
      wait = (u32 *)dcb[0] + begun - DC_WAIT_LEN;
    put(o, dcb[0], (wait ? begun - DC_WAIT_LEN : begun) * 4, CCB(0));
    put(o, p, (u32)((u8 *)q - (u8 *)p), 0, 0);
    put(o, (u32 *)dcb[0] + begun, bytes[0] - begun * 4, 0, 0);
    first = 1;
  }
  if (cut) {
    const u32 c = (u32)r->cut_dcb;
    for (u32 i = first; i < c; i++)
      put(o, dcb[i], bytes[i], CCB(i)), put_time(o, s, i, bytes[i]);
    if (wait) {
      p = (u32 *)(s->small + AT_P0 + 0x100), q = dc_eop(p, labels + 48, 0, 1);
      memcpy(q, wait, DC_WAIT_LEN * 4), q += DC_WAIT_LEN;
      q = dc_eop(q, labels + 56, 0, 1);
      put(o, p, (u32)((u8 *)q - (u8 *)p), 0, 0);
    }
    put(o, dcb[c], r->cut_at * 4, CCB(c));
    p = q = (u32 *)(s->small + AT_P1);
    q = grab(q, s, attr, display, 1, step);
    q = dc_cs_back(q, g_at_cut.sh + 0x200, g_at_cut.cs_set);
    put(o, p, (u32)((u8 *)q - (u8 *)p), 0, 0);
    for (u32 i = 0; i < hud.n; i++) {
      const u32 b = (u32)hud.of[i], own = b != c && ccb && cbytes; /* c's went with its first part */
      put(o, hud.at[i], hud.bytes[i], own ? ccb[b] : 0, own ? cbytes[b] : 0);
    }
  } else {
    for (u32 i = first; i < last; i++)
      put(o, dcb[i], bytes[i], CCB(i)), put_time(o, s, i, bytes[i]);
    if (bytes[last] > DC_TAIL * 4)
      put(o, dcb[last], bytes[last] - DC_TAIL * 4, CCB(last));
  }
  const int alone = !cut && bytes[last] == DC_TAIL * 4; /* its constant engine's part goes with ours */
  p = q = (u32 *)(s->small + AT_P2);
  if (!cut)
    q = grab(q, s, attr, display, 0, step);
  if (cut || (s->vr && s->shot.eye >= 0))
    q = tv(q, s, attr, display, step + 3);
  g_before.slot = s, g_before.serial = s->serial, g_before.eye = s->vr ? s->shot.eye : -1;
  if (!g_before.eye)
    g_left = g_before;
  q = dc_cs_back(q, g_scan.sh + 0x200, g_scan.cs_set); /* the game's next frame finds them as this one left them */
  q = dc_eop(q, labels + 32, 0, 1);
  q = dc_eop(q, labels, s->serial, 0);
  memcpy(q, tail, DC_TAIL * 4); /* where the console writes the flip */
  q += DC_TAIL;
  put(o, p, (u32)((u8 *)q - (u8 *)p), alone && ccb && cbytes ? ccb[last] : 0, alone && ccb && cbytes ? cbytes[last] : 0);
#undef CCB
  _Static_assert(AT_P1 + (5 * 22 + 6 + 30 + 40) * 4 <= AT_P2 && AT_P2 + (6 * 22 + 6 + 60 + 40 + 12 + DC_TAIL) * 4 <= AT_LABELS, "our packets");
  return 1;
}

#include "dc128_rec.h"
static u32 g_ever; /* a frame has finished on the GPU */
#include "dc128_stuck.h"

/* In the car and still no picture for the eyes: why, now and then. */
static void flat_in_car(u64 now, u64 display, u32 count, const u32 *bytes) {
  static u64 next;
  static u32 n, seen;
  if (g_dc.record == DC_FLAT && ++seen == 20) /* (the first ones are the race's start) */
    dc_record_next();
  if (now < next || n >= 40)
    return;
  next = now + 1000000, n++;
  u32 all = 0, read = 0;
  for (u32 i = 0; i < count; i++)
    all += bytes[i], read += i >= g_read.from ? bytes[i] : 0;
  LOG("dc128: a flat frame in the car: scene %d, camera %d, into 0x%lx of 0x%lx, %u draws there, %u in all; %u buffers, %u KB, the last %u read, %u KB",
      g_scan.scene, g_scan.camera, (unsigned long)g_scan.display, (unsigned long)display, g_scan.display_draws, g_scan.draws, count, all >> 10,
      count - g_read.from, read >> 10);
}

/* One frame on its way to the console: what goes instead, or 0 = as it is. The game's submit thread. */
static struct slot *take_frame(struct out *o, u32 count, void **dcb, u32 *bytes, void **ccb, u32 *cbytes, u32 index) {
  const u32 *attr;
  if (!__atomic_load_n(&g.ready, __ATOMIC_ACQUIRE) || main_port_info(&attr) < 0)
    return 0;
  static struct dc_call calls[DC_CALLS];
  static u32 tail[DC_TAIL];
  u32 t[8];
  const u64 t0 = now_us(), display = index < 16 ? (u64)g_vr.vo_buffers[index] : 0;
  g_range_now = t0, g_read_bytes = 0;
  const char *why = 0;
  u32 why_n = 0;
  if (!count || count > MAX_DCB)
    why = "how many buffers it has", why_n = count;
  else if (!display || !dc_display_view(display, attr, 0, t))
    why = "the screen's format", why_n = attr[0];
  else if (!dcb_ok(dcb, bytes, count - 1) || bytes[count - 1] < DC_TAIL * 4)
    why = "its last buffer", why_n = bytes[count - 1];
  else {
    memcpy(tail, (const u8 *)dcb[count - 1] + bytes[count - 1] - DC_TAIL * 4, sizeof tail);
    if (!dc_is_tail(tail))
      why = "no place for the flip at its end", why_n = tail[0];
  }
  if (why) {
    g_look.why = why, g_look.why_n = why_n, g_n.plain++;
    return 0;
  }
  dc_calls(calls);
  u64 shown[16];
  int n = 0;
  for (int i = 0; i < 16; i++)
    if (g_vr.vo_buffers[i])
      shown[n++] = (u64)g_vr.vo_buffers[i];
  const struct dc_world w = {readable, shown, n, calls, t0};
  read_frame(&g_read, &w, count, dcb, bytes);
  struct dc_shot shot;
  const int vr = g_scan.scene && g_scan.camera >= 0 && g_scan.display == display && shot_of(&shot, &calls[g_scan.camera], g_scan.vp);
  if (vr)
    look_for_depth(t0, count, dcb, bytes);
  else if (dc_in_car(t0))
    g_n.lost += g_scan.scene, flat_in_car(t0, display, count, bytes);
  g_look.no_glow += vr && !g_scan.post;
  g_look.frames++, g_look.parts += count, g_look.most_parts = dc_max_u(g_look.most_parts, count), g_look.bytes += g_read_bytes;
  const u64 took = now_us() - t0;
  g_n.scan_us += took, g_n.scan_max = took > g_n.scan_max ? took : g_n.scan_max;
  record_frame(count, dcb, bytes, ccb, cbytes, attr);
  struct slot *s = slot_take();
  if (!s) {
    g_n.noslot++;
    return 0;
  }
  s->vr = vr, s->tv_wants = 0;
  if (vr)
    s->shot = shot;
  else
    memset(&s->shot, 0, sizeof s->shot);
  s->depth = vr && g_depth_at.base && s->shot.z32 > 0;
  s->metered = vr && g_scan.copies[0] && setting(VRSET_EXPOSURE) <= 4;
  if (vr && g_dc.record != DC_LOOK)
    glow(g_scan.post, setting(VRSET_GLOW));
  build(o, s, &g_read, attr, display, tail, dcb, bytes, ccb, cbytes);
  s->sent_us = t0;
  if (s->vr)
    g_n.vr++, g_n.uncut += !s->hud, g_n.flatdepth += !s->depth, g_n.hud_draws += g_scan.display_draws;
  else
    g_n.flat++;
  if (g_dc.record == DC_LOOK) { /* all of it was gone through, none of it is sent */
    slot_free(s);
    return 0;
  }
  return s;
}

/* ---------------------------------------------------------------- the game's two calls */
typedef s32 (*submit_fn)(u32, void **, u32 *, void **, u32 *);
typedef s32 (*flip_fn)(u32, void **, u32 *, void **, u32 *, u32, u32, u32, s64);

s32 h_sceGnmSubmitCommandBuffers(u32 count, void **dcb, u32 *dcb_size, void **ccb, u32 *ccb_size) {
  dc_threads();
  if (dc_on() && count && dcb && dcb_size && g_copy) {
    /* a part of a frame sent ahead of its flip (the game does it only when it doesn't flip): its registers count */
    static u32 n;
    g_unflipped++;
    LOG_FIRST(n, 4, "dc128: %u command buffers without a flip", count);
  }
  stuck_submit(count, dcb, dcb_size, ccb, ccb_size, 0);
  return CALL_ORIG(submit_fn, sceGnmSubmitCommandBuffers, count, dcb, dcb_size, ccb, ccb_size);
}

s32 h_sceGnmSubmitAndFlipCommandBuffers(u32 count, void **dcb, u32 *dcb_size, void **ccb, u32 *ccb_size, u32 vo, u32 index,
                                        u32 mode, s64 arg) {
  static struct out o;
  static volatile u32 busy;
  dc_threads();
  if (dc_on() && dcb && dcb_size && !__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) {
    struct slot *s = take_frame(&o, count, dcb, dcb_size, ccb, ccb_size, index);
    if (s) {
#ifdef __x86_64__
      __asm__ volatile("mfence" ::: "memory");
#endif
      stuck_submit(o.n, o.dcb, o.dcb_bytes, o.ccb, o.ccb_bytes, 1 + index);
      s32 rc = CALL_ORIG(flip_fn, sceGnmSubmitAndFlipCommandBuffers, o.n, o.dcb, o.dcb_bytes, o.ccb, o.ccb_bytes, vo, index, mode, arg);
      if (rc != 0) { /* not taken: the game's own then, and no more of ours after a few */
        static u32 n;
        LOG_FIRST(n, 8, "dc128: the console refused a frame with our work in it (0x%x, %u buffers, %u of the game's)", rc, o.n, count);
        slot_free(s);
        g_no_clock = 1;
        if (n >= 8)
          __atomic_store_n(&g.ready, 0, __ATOMIC_RELEASE);
        rc = CALL_ORIG(flip_fn, sceGnmSubmitAndFlipCommandBuffers, count, dcb, dcb_size, ccb, ccb_size, vo, index, mode, arg);
      }
      __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
      return rc;
    }
    __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
  }
  stuck_submit(count, dcb, dcb_size, ccb, ccb_size, 1 + index);
  return CALL_ORIG(flip_fn, sceGnmSubmitAndFlipCommandBuffers, count, dcb, dcb_size, ccb, ccb_size, vo, index, mode, arg);
}

/* ---------------------------------------------------------------- finished frames to the headset's side */
static void hand_over(struct slot *s, u64 now) {
  struct vr_frame f;
  memset(&f, 0, sizeof f);
  f.source = s->vr ? SRC_START : SRC_2DVR, f.nlayers = 1;
  f.layer[0].kind = s->vr ? LAYER_EYES : LAYER_SCREEN;
  memcpy(f.layer[0].sampler, k_bilinear, 16);
  for (int e = 0; e < 2; e++) {
    memcpy(f.layer[0].tsharp[e], s->colour_t, 32);
    /* the picture holds +-tx, +-ty: u = 0.5 + tan / (2 tx) */
    f.layer[0].uv[e] = s->vr ? (struct hmd_eye_uv){0.5f / s->shot.tx, 0.5f / s->shot.ty, 0.5f, 0.5f} : (struct hmd_eye_uv){1, 1, 0, 0};
  }
  f.render_pose = s->shot.head, f.render_time = s->vr ? s->shot.pose_us : now;
  if (!s->vr)
    f.render_pose.pos[2] = DC_SEAT_Z, f.render_pose.rot[3] = 1;
  f.flip_arg = (s64)((u64)s->serial << 8 | (u64)(s - g.slot)), f.handed_us = now;
  __atomic_fetch_add(&g_vr.frames_in, 1, __ATOMIC_RELAXED);
  vr_submit_frame(&f);
  /* not vr_active: the game flips its own port, and that port's events and status stay the console's */
  g_vr.last_frame_us = now;
  if (s->vr)
    dc_delay_seen(s->shot.pose_us, now);
  agent_tick(); /* PS VR2 comes up after 120 of them */
}

static void ten_seconds(u64 now) {
  static u64 at;
  if (!at)
    at = now + 10000000;
  if (now < at)
    return;
  at = now + 10000000;
  const u32 n = g_n.vr + g_n.flat, f = g_look.frames ? g_look.frames : 1;
  if (n || g_n.plain || g_n.noslot)
    LOG("dc128: 10 s: %u frames for the eyes (%u with the HUD left in%s%s, %u without depth), %u for the screen (%u by a camera not known), "
        "%u left alone%s%s (%u), %u without a slot; on the GPU %lu us (longest %lu%s), ours %lu, %lu waiting for the screen%s",
        g_n.vr, g_n.uncut, *g_why_uncut ? ": " : "", g_why_uncut, g_n.flatdepth, g_n.flat, g_n.lost, g_n.plain, g_n.plain ? ": " : "",
        g_n.plain ? g_look.why : "", g_n.plain ? g_look.why_n : 0, g_n.noslot, g_n.timed ? (unsigned long)(g_n.draw_us / g_n.timed) : 0ul,
        (unsigned long)g_n.draw_max, g_n.idle_in ? ", its wait for the screen in it" : "", g_n.timed ? (unsigned long)(g_n.ours_us / g_n.timed) : 0ul,
        g_n.timed ? (unsigned long)(g_n.idle_us / g_n.timed) : 0ul, g_n.late_wait ? " late" : "");
  if (g_look.frames)
    LOG("dc128:       %u buffers (at most %u), the scene's %u from the end (at most %u), read %lu KB in %lu us (longest %lu); %u questions "
        "about memory (%u no); %u calls without a flip; %u frames without the glow's numbers", g_look.parts / f, g_look.most_parts, g_n.vr ? g_look.far / g_n.vr : 0, g_look.most_far,
        (unsigned long)(g_look.bytes / f >> 10), (unsigned long)(g_n.scan_us / f), (unsigned long)g_n.scan_max, g_asked, g_asked_no, g_unflipped, g_look.no_glow);
  dc_look_log();
  if (g_dc.record == DC_TIMES)
    times_log();
  memset(&g_look, 0, sizeof g_look), g_asked = g_asked_no = g_unflipped = 0;
  memset(&g_n, 0, sizeof g_n);
}

/* the GPU's clock in ours: how many of its ticks a millisecond has, seen over a second of frames */
static u32 g_ticks_ms = 100000;
static u64 ticks_us(u64 a, u64 b) { return b > a ? (b - a) * 1000 / g_ticks_ms : 0; }
static void times_seen(struct slot *s, u64 from) {
  for (u32 i = 0; i < 128 && from; i++) {
    const u64 at = TIMES_CLOCK(s)[i];
    if (at > from && at - from < 100ull * g_ticks_ms)
      g_times.us[i] += ticks_us(from, at), g_times.n[i]++;
  }
}
static void clock_seen(u64 now, u64 ticks) {
  static u64 cpu, gpu;
  if (!cpu || ticks < gpu || now - cpu > 60000000)
    cpu = now, gpu = ticks;
  else if (now - cpu > 1000000) {
    const u64 k = (ticks - gpu) * 1000 / (now - cpu);
    if (k > 1000 && k < 10000000)
      g_ticks_ms = (u32)k;
  }
}

/* The race holds its rate, or what this port adds to the picture gives way (dc128_pace.h). */
static struct dc_pace g_pace;
static void keep_the_speed(u64 now, u32 finished, u32 gpu_us) {
  const u32 frame_us = g_dc.fps60 ? 16667 : 33333; /* what the payload put in, or found in the game already */
  if (setting(VRSET_KEEPRATE) == 0) {
    g_dc_given = 0, g_pace = (struct dc_pace){0};
    return;
  }
  float set[VRSET_N];
  settings(set);
  const u32 was = g_dc_given;
  if (!dc_pace_step(&g_pace, now, finished, gpu_us, frame_us, set))
    return;
  g_dc_given = DC_GIVEN(g_pace.gpu, g_pace.cpu);
  static u32 n;
  LOG_FIRST(n, 60, "dc128: %u frames in a second, the GPU at work %u%% of a frame's time: %s (step %u, %u of what this port adds is given up)",
            g_pace.rate, g_pace.load, g_dc_given > was ? "less of it" : "room for more", g_pace.gpu, g_pace.cpu);
}

static u64 g_first; /* when the first was on its way */
static void frame_step(void) {
  const u64 now = now_us();
  const u32 *attr;
  if (!g.tried && main_port_info(&attr) >= 0 && g_vr.vo_buffers[0])
    take_memory(attr);
  struct slot *newest = 0;
  u32 finished = 0, waiting = 0;
  for (u32 i = 0; i < SLOTS; i++) {
    struct slot *s = &g.slot[i];
    if (__atomic_load_n(&s->state, __ATOMIC_ACQUIRE) != DRAWN)
      continue;
    waiting++;
    if (*done_of(s) == s->serial) {
      finished++, g_ever = 1;
      if (!newest || (s32)(s->serial - newest->serial) > 0) {
        if (newest)
          slot_free(newest);
        newest = s;
      } else {
        slot_free(s);
      }
    } else if (s->sent_us && now - s->sent_us > 3000000) {
      static u32 n;
      LOG_FIRST(n, 4, "dc128: frame %u never finished on the GPU", s->serial);
      s->sent_us = 0; /* left as it is: the GPU may still write there */
    }
  }
  if (!g_ever && waiting) { /* (one that takes 3 s while the game loads is nothing, 12-28) */
    if (!g_first)
      g_first = now;
    else if (g_dc.neo == DC_NEO_PRO && now - g_first > (g_dc.stuck ? 20000000u : 8000000u))
      g_ever = 1, dc_close("not one frame finished on the GPU in 8 s");
  }
  stuck_step(now);
  if (newest) {
    const volatile u64 *clock = (const volatile u64 *)(newest->small + AT_LABELS);
    clock_seen(now, clock[4]);
    const u64 idle = clock[6] ? ticks_us(clock[6], clock[7]) : clock[5] ? ticks_us(clock[2], clock[5]) : 0;
    const u64 span = ticks_us(clock[5] ? clock[5] : clock[2], clock[4]), whole = clock[6] && span > idle ? span - idle : span, ours = clock[3] ? ticks_us(clock[3], clock[4]) : 0;
    if (newest->vr && g_dc.record == DC_TIMES)
      times_seen(newest, clock[5]);
    if (newest->vr)
      keep_the_speed(now, finished, clock[5] && whole < 200000 ? (u32)whole : 0);
    if (whole && whole < 200000)
      g_n.timed++, g_n.idle_in += !clock[5], g_n.late_wait += clock[6] != 0, g_n.idle_us += idle, g_n.ours_us += ours, g_n.draw_us += whole, g_n.draw_max = whole > g_n.draw_max ? whole : g_n.draw_max;
    if (newest->metered) {
      static float light[DC_METER_H][64]; /* (its memory is read slowly: the used part of each row, once) */
      const struct dc_view v = {newest->shot.tx, newest->shot.ty};
      for (int y = 0; y < DC_METER_H; y++)
        read_as(0, light[y], newest->small + AT_LIGHT + y * 256, DC_METER_W * 4);
      dc_metered(light[0], 64, &v, newest->shot.axes, newest->shot.body, newest->shot.eye, now);
    }
    dc_lock(&g.lock);
    for (u32 i = 0; i < SLOTS; i++) /* one waiting that nobody took: this one is newer */
      if (g.slot[i].state == READY)
        g.slot[i].state = FREE;
    newest->state = READY, newest->ready_us = now;
    dc_unlock(&g.lock);
    hand_over(newest, now);
  }
  dc_game_tick(now);
  ten_seconds(now);
}

static void *frame_thread(void *arg) {
  (void)arg;
  LOG("dc128: frame thread");
  while (g_shared.cmd != CMD_QUIT) {
    frame_step();
    sceKernelUsleep(500);
  }
  return 0;
}

/* before the game sizes its pools: the commands as read, plain cached memory */
int dc_gpu_memory(void) {
  void *va = 0;
  if (sceKernelMapFlexibleMemory(&va, COPY_MAX, 3, 0) != 0 || !va)
    va = vr2_dalloc_type(COPY_MAX, 0x10000, 0);
  if (!va) {
    LOG("dc128: no memory to read the game's commands into");
    return -1;
  }
  g_copy = va;
  return 0;
}

int dc_gpu_start(void) { return g_copy ? dc_thread(frame_thread, 128 * 1024, "TGOVR dc frames") : -1; }

/* ---------------------------------------------------------------- the other eye */
/* A view direction (right, up, ahead = 1) and 1 / distance of a camera at `at` with `axes` -> the same in another's, for
 * a point that stays where it is. */
static void moved(const float at[3], const float axes[9], const float was_at[3], const float was_axes[9], float o[3][4]) {
  const float d[3] = {at[0] - was_at[0], at[1] - was_at[1], at[2] - was_at[2]};
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 3; j++)
      o[i][j] = dc_dot(axes + j * 3, was_axes + i * 3);
    o[i][3] = dc_dot(d, was_axes + i * 3);
  }
}
/* a camera in the car's own axes */
static void in_car(const float at[3], const float axes[9], const float body[12], float oat[3], float oaxes[9]) {
  const float d[3] = {at[0] - body[9], at[1] - body[10], at[2] - body[11]};
  for (int k = 0; k < 3; k++) {
    oat[k] = dc_dot(d, body + k * 3);
    for (int i = 0; i < 3; i++)
      oaxes[i * 3 + k] = dc_dot(axes + i * 3, body + k * 3);
  }
}

#define WORK_CONSTS 0
#define WORK_CB 0x4000
#define WORK_LABEL 0x7000
static u32 *run(u32 *o, int pass, const struct dc *from, u32 *n) {
  struct dc *k = (struct dc *)(g.work + WORK_CONSTS) + (*n)++;
  *k = *from;
  const u64 code = (u64)g.code + g.code_at[pass], at = (u64)k;
  o[0] = PM4_3(OP_SET_SH_REG, 3), o[1] = SH_CS_PGM, o[2] = (u32)(code >> 8), o[3] = (u32)(code >> 40), o += 4;
  o[0] = PM4_3(OP_SET_SH_REG, 3), o[1] = SH_CS_RSRC;
  o[2] = ((g.vgprs[pass] - 1) / 4) | ((g.sgprs[pass] - 1) / 8) << 6 | 0xc0u << 12 | 1u << 21;
  o[3] = 2u << 1 | 1u << 7 | 1u << 8 | 1u << 11, o += 4;
  o[0] = PM4_3(OP_SET_SH_REG, 3), o[1] = SH_CS_USER, o[2] = (u32)at, o[3] = (u32)(at >> 32), o += 4;
  o[0] = PM4_3(OP_DISPATCH_DIRECT, 4), o[1] = (W + 7) / 8, o[2] = (H + 7) / 8, o[3] = 1, o[4] = 0x41;
  return o + 5;
}
static u32 *release(u32 *o, u64 at, u32 sel, u32 v) { /* RELEASE_MEM, as Hmd2's compute queue takes it (made.c) */
  o[0] = PM4_3(OP_RELEASE_MEM, 6), o[1] = 1u << 16 | 1u << 17 | 1u << 15 | 5u << 8 | 0x14, o[2] = sel << 29;
  o[3] = (u32)at, o[4] = (u32)(at >> 32), o[5] = v, o[6] = 0;
  return o + 7;
}
static u32 *barrier(u32 *o, u32 v) {
  const u64 label = (u64)(g.work + WORK_LABEL);
  o = release(o, label, 1, v);
  o[0] = PM4_3(OP_WAIT_REG_MEM, 6), o[1] = 3 | 1u << 4, o[2] = (u32)label, o[3] = (u32)(label >> 32), o[4] = v, o[5] = 0xffffffffu, o[6] = 4;
  return dc_acquire(o + 7);
}

/* The picture `eye` would see, `side` metres to the right of the drawn camera, into made picture m. */
static u32 *other_eye(u32 *o, const struct slot *s, const struct slot *own, float side, int m, int own_first, u32 *n, u32 *step) {
  struct dc k;
  const struct dc_shot *x = &s->shot;
  memset(&k, 0, sizeof k);
  memcpy(k.a, s->colour_t, 32), memcpy(k.b, s->near_t, 32), memcpy(k.c, g.hit_t, 32), memcpy(k.s, k_bilinear, 16);
  k.w = W, k.h = H, k.tx = x->tx, k.ty = x->ty;
  k.shift = -side * (float)W / (2 * x->tx);
  k.ncar = 1.0f / 1.9f; /* what is nearer than the bonnet's end moves with the car */
  memcpy(k.out, g.hit_t, 32);
  o = run(o, CLEAR, &k, n);
  o = barrier(o, ++*step);
  o = run(o, SCATTER, &k, n);
  o = barrier(o, ++*step);
  memcpy(k.out, g.made_t[m], 32);
  if (own) {
    const struct dc_shot *y = &own->shot;
    float at[3], ca[3], caxes[9], wa[3], waxes[9];
    for (int i = 0; i < 3; i++)
      at[i] = x->pos[i] + side * x->axes[i];
    memcpy(k.d, own->colour_t, 32), memcpy(k.e, own->near_t, 32);
    moved(at, x->axes, y->pos, y->axes, k.world);
    in_car(at, x->axes, x->body, ca, caxes);
    in_car(y->pos, y->axes, y->body, wa, waxes);
    moved(ca, caxes, wa, waxes, k.car);
    k.has = 1 | (own_first ? 2 : 0) | (x->seat ? 4 : 0);
  }
  o = run(o, GATHER, &k, n);
  return barrier(o, ++*step);
}

/* The headset's side is about to compose this frame: its other eye. 0 = go on, -1 = the frame is gone, a newer one is
 * there. */
int dc128_frame(struct vr_frame *f) {
  if (!dc_on() || !g.hit)
    return 0;
  const u32 i = (u32)((u64)f->flip_arg & 0xff), serial = (u32)((u64)f->flip_arg >> 8);
  if (i >= SLOTS)
    return -1;
  struct slot *s = &g.slot[i];
  dc_lock(&g.lock);
  const int here = (s->state == READY || s == g.now) && s->serial == serial;
  if (here && s != g.now) {
    /* the one before is done with; an eye's last own picture stays until its next */
    struct slot *old = g.now;
    s->state = HELD, g.now = s;
    if (old && old != g.own[0] && old != g.own[1])
      old->state = FREE;
    const int eye = s->vr ? s->shot.eye : -1;
    for (int e = 0; e < 2; e++) /* the still screen or a camera between the eyes: neither has a picture of its own */
      if (g.own[e] && (e == eye || eye < 0))
        g.own[e]->state = FREE, g.own[e] = 0;
    if (eye >= 0)
      g.own[eye] = s;
  }
  dc_unlock(&g.lock);
  if (!here)
    return -1;
  if (!s->vr)
    return 0;
  const int eye = s->shot.eye, way = (int)setting_now(VRSET_EYEWAY);
  int rc = 0;
  if (s->depth && !g.queue_off && gen1_queue_ready()) {
    const float ipd = g_vr.ipd >= 0.05f && g_vr.ipd <= 0.08f ? g_vr.ipd : 0.063f;
    u32 *cb = (u32 *)(g.work + WORK_CB), *o = cb, n = 0, step = ++g.seq * 16;
    volatile u64 *ts = (volatile u64 *)(g.work + WORK_LABEL + 8);
    int m[2] = {-1, -1};
    o = dc_acquire(o);
    o[0] = PM4_3(OP_SET_SH_REG, 4), o[1] = SH_CS_START, o[2] = o[3] = o[4] = 0, o += 5;
    o[0] = PM4_3(OP_SET_SH_REG, 4), o[1] = SH_CS_THREADS, o[2] = 8, o[3] = 8, o[4] = 1, o += 5;
    o = release(o, (u64)&ts[0], 3, 0);
    for (int e = 0; e < 2; e++) {
      if (e == eye)
        continue;
      const struct slot *own = eye >= 0 && way != DC_EYEWAY_PLAIN ? g.own[e] : 0;
      if (own && (own == s || s->shot.pose_us - own->shot.pose_us > 120000 || !own->depth))
        own = 0; /* too long ago */
      const float side = eye >= 0 ? (e ? ipd : -ipd) : (e ? 0.5f : -0.5f) * ipd;
      m[e] = eye >= 0 ? 0 : e;
      o = other_eye(o, s, own, side, m[e], way == 2, &n, &step);
    }
    o = release(o, (u64)&ts[1], 3, 0);
    o = barrier(o, ++step);
    _Static_assert(6 * sizeof(struct dc) <= WORK_CB, "the passes' constants");
    _Static_assert((6 * (17 + 21) + 64) * 4 <= WORK_LABEL - WORK_CB, "the passes' commands");
#ifdef __x86_64__
    __asm__ volatile("mfence" ::: "memory");
#endif
    volatile u32 *label = (volatile u32 *)(g.work + WORK_LABEL);
    const u64 t0 = now_us();
    int done = 0;
    rc = gen1_submit_acb(cb, (u32)(o - cb));
    for (int k = 0; rc == 0 && k < 20400 && !(done = *label == step); k++) /* up to 1 s: the next buffer writes over this */
      vr2_nap(50);
    if (rc != 0 || !done) {
      LOG("dc128: the other eye: submit 0x%x, %s: both eyes get the same picture", rc, done ? "done" : "the GPU never finished");
      g.queue_off = 1;
    } else {
      const u64 us = ticks_us(ts[0], ts[1]);
      perf_ours((u32)(us && us < 100000 ? us : now_us() - t0));
      for (int e = 0; e < 2; e++)
        if (m[e] >= 0)
          memcpy(f->layer[0].tsharp[e], g.made_t[m[e]], 32);
      tv_made(eye == 1 ? s->serial : 0);
      static u64 sum, at, worst;
      static u32 cnt;
      sum += us, cnt++, worst = us > worst ? us : worst;
      if (!at)
        at = t0;
      if (t0 - at > 10000000) {
        LOG("dc128: the other eye takes %lu us on the GPU (longest %lu)", (unsigned long)(sum / cnt), (unsigned long)worst);
        sum = worst = cnt = 0, at = t0;
      }
    }
  }
  return 0;
}

/* ---------------------------------------------------------------- the HUD's panel */
#define HUD_WIDE_M 1.5f  /* at size 1, 1.4 m away: 56 degrees */
#define HUD_BELOW_M 0.06f
/* For a view tangent (tx to the right, ty down) and t = (tx, ty, 1): u = row[0].t / w, v = row[1].t / w, w = row[2].t
 * (core/vrmenu.h vrm_rows). The panel stands still in front of the seat, wide x high metres in the middle at `at`. */
void dc_panel_rows(const float at[3], float wide, float high, const float eye[3], struct dc_quat q, float row[3][4]) {
  const float o[3] = {eye[0] - at[0], eye[1] - at[1], eye[2] - at[2]};
  const int seen = o[2] > 0.05f; /* not from behind it */
  for (int k = 0; k < 3; k++) {
    const float e[3] = {k == 0 ? 1.0f : 0.0f, k == 1 ? -1.0f : 0.0f, k == 2 ? -1.0f : 0.0f};
    float d[3];
    dc_qrot(q, e, d);
    const float w = -d[2];
    row[0][k] = seen ? (o[0] * w + o[2] * d[0]) / wide + 0.5f * w : 0;
    row[1][k] = seen ? 0.5f * w - (o[1] * w + o[2] * d[1]) / high : 0;
    row[2][k] = seen ? w : 0;
  }
  row[0][3] = row[1][3] = row[2][3] = 0;
}

int dc128_panel(const struct vr_frame *f, int eye, u32 tsharp[8], u32 sampler[4], float row[3][4]) {
  if (!dc_on() || f->layer[0].kind != LAYER_EYES || setting(VRSET_HUD) != 0)
    return 0;
  const struct slot *s = &g.slot[((u64)f->flip_arg & 0xff) % SLOTS];
  if (s != g.now || !s->hud)
    return 0;
  struct dc_quat q;
  float d[3], side[3] = {(eye ? 0.5f : -0.5f) * g_vr.ipd, 0, 0};
  dc_from_seat(&f->render_pose, &q, d);
  dc_qrot(q, side, side);
  const float far = setting(VRSET_HUDFAR), wide = HUD_WIDE_M * setting(VRSET_HUDSIZE) * far / 1.4f; /* as large to the eye at any distance */
  const float at[3] = {0, -HUD_BELOW_M * far, -far}, from[3] = {d[0] + side[0], d[1] + side[1], d[2] + side[2]};
  dc_panel_rows(at, wide, wide * (float)H / (float)W, from, q, row);
  memcpy(tsharp, s->hud_t, 32);
  memcpy(sampler, k_bilinear, 16);
  return s->hud_srgb ? 1 : 2;
}
