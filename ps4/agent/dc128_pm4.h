/* DRIVECLUB 1.28's frames in VR: its graphics command buffers read as the game submits them (dc128.c), without the game
 * or the console (tests/ps4/test_dc128_frames.c runs the same code on the Mac, on made-up frames and on recorded ones).
 *
 *  - A race's frame is 55 to 75 buffers, a megabyte, in memory the CPU reads at 90 MB a second. Only its end is read:
 *    back to the draw that puts the finished scene into the display buffer (the composite, vertex shader 8d52ab95),
 *    six buffers from the end. dc_buffer_is finds that buffer, dc_scan_packet follows the registers from there on.
 *  - The composite's vertex shader has the frame's camera among its own arguments, as a buffer of 512 bytes: floats 0-15
 *    the view-projection (column-major), 108-110 the camera's place. (The tables other draws find their buffers in are
 *    written by the GPU's constant engine: from the CPU they are still an older frame's.)
 *  - The scene's depth is compressed. Once a frame the game copies it and has the GPU unpack the copy, for its own
 *    lighting to read: dc_depth_copy finds that draw (its address stays the same, so it is looked for now and then).
 *  - A few draws before the composite the game puts its glow together (vertex shader 611c6f6a), from ever smaller copies
 *    of the scene. That draw has what is needed for the exposure and the glow's strength among its own arguments: those
 *    copies' texture, and the numbers each copy is multiplied by (dc_glow_draw).
 *  - What follows the composite in the display buffer is the HUD, but for the overlays drawn with vertex shader
 *    dc8e480a, which belong to the scene.
 *  - dc_hud_copy writes the HUD's part again with its display buffer replaced by a picture of our own, its coverage in
 *    the alpha. The game's own buffers are never written to.
 *
 * What to look for comes from DriveClub Recomp (OverkillLabs3/driveclub-recomp 68ed163, GPL-2.0-or-later:
 * gpu/shim/vr.cpp NoteCameraConstants and SceneOverlay, gpu/renderer/.../vk_rasterizer.cpp).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function" /* each file uses its part of this */
#pragma clang diagnostic ignored "-Wunneeded-internal-declaration"

#ifndef DC_AT /* the game's memory at an address it says (the Mac's tests have a recorded frame's elsewhere) */
#define DC_AT(a) ((const void *)(a))
#endif
#define PM4_TYPE(h) ((h) >> 30)
#define PM4_OP(h) (((h) >> 8) & 0xff)
#define PM4_BODY(h) ((((h) >> 16) & 0x3fff) + 1)
#define PM4_3(op, body) (0xc0000000u | ((u32)((body)-1) << 16) | ((u32)(op) << 8))
#define PM4_CS 2u /* a packet for the compute shader's registers, on the graphics queue */
enum {
  OP_NOP = 0x10, OP_COND_EXEC = 0x22, OP_PRED_EXEC = 0x23, OP_DISPATCH_DIRECT = 0x15, OP_DISPATCH_INDIRECT = 0x16, OP_DRAW_INDIRECT = 0x24, OP_DRAW_INDEX_INDIRECT = 0x25,
  OP_DRAW_INDEX_2 = 0x27, OP_DRAW_INDIRECT_MULTI = 0x2c, OP_DRAW_INDEX_AUTO = 0x2d, OP_DRAW_INDEX_MULTI_AUTO = 0x30,
  OP_DRAW_INDEX_OFFSET_2 = 0x35, OP_DRAW_INDEX_INDIRECT_MULTI = 0x38, OP_WAIT_REG_MEM = 0x3c, OP_INDIRECT_BUFFER = 0x3f,
  OP_EVENT_WRITE = 0x46, OP_EVENT_WRITE_EOP = 0x47, OP_RELEASE_MEM = 0x49, OP_DMA_DATA = 0x50, OP_ACQUIRE_MEM = 0x58,
  OP_SET_CONTEXT_REG = 0x69, OP_SET_SH_REG = 0x76
};
/* context registers, from 0xa000 */
#define CX_DB_RENDER_CONTROL 0x000
#define DB_UNPACK (1u << 5) /* DEPTH_COMPRESS_DISABLE */
#define CX_DB_Z_INFO 0x010
#define CX_DB_Z_READ_BASE 0x012
#define CX_DB_Z_WRITE_BASE 0x014
#define CX_DB_DEPTH_SIZE 0x016
#define CX_CB_TARGET_MASK 0x08e
#define CX_CB_BLEND0 0x1e0
#define CX_CB_CONTROL 0x202
#define CB_MODE(v) ((v) >> 4 & 7) /* 1: draws; the others work on what is there (2: fast clears written out) */
#define CX_CB_COLOR(i) (0x318 + 15 * (i)) /* base, pitch, slice, view, info, attrib */
#define CB_INFO 4
#define CB_FAST (3u << 13) /* its info: fast clears, compression (then its bytes alone aren't the picture) */
#define CX_REGS 0x400
/* shader registers, from 0x2c00 */
#define SH_PS 0x008
#define SH_VS 0x048
#define SH_CS_START 0x204
#define SH_CS_THREADS 0x207
#define SH_CS_PGM 0x20c
#define SH_CS_RSRC 0x212
#define SH_CS_USER 0x240
#define SH_REGS 0x400

/* the last 64 dwords of a frame's last command buffer: where the driver writes the flip */
#define DC_TAIL 64
static int dc_is_tail(const u32 *p) { return p[0] == 0xc03e1000u && p[1] >= 0x68750777u && p[1] <= 0x68750781u; }

#define DC_VS_COMPOSITE 0x8d52ab95ull /* the finished scene into the display buffer */
#define DC_VS_OVERLAY 0xdc8e480aull   /* drawn over the composite, part of the scene */
#define DC_VS_GLOW 0x611c6f6aull      /* the glow, put together */
#define DC_POST_BYTES 704u            /* its numbers (the composite's too) */
#define DC_POST_GLOW 0xf0u            /* among them: what the six copies are times, 4 floats each */
#define DC_GLOW_COPIES 6

struct dc_scan {
  u32 ctx[CX_REGS], sh[SH_REGS];
  u8 cs_set[0x50]; /* the compute registers (0x200-0x24f) that were set */
  u64 display;     /* the display buffer it draws into (0: none yet) */
  u32 draws, display_draws;
  int scene;       /* the composite came by: a scene is on the screen */
  int hud;         /* the HUD has started */
  int camera;      /* index of the call the scene was drawn from (dc_match), -1 none of ours */
  float vp[16];    /* and its view-projection */
  float at[3];     /* where the scene's camera is, one of ours or not */
  u32 copies[8];   /* the T# of the scene's small copies (0: the glow's draw didn't come by), */
  u64 post;        /* and where the glow's numbers are */
  int bad;         /* something the scan doesn't follow (the frame isn't cut in two) */
  int counted;     /* packets that count the dwords after them: nothing may be put between those */
  int nested;
};

/* What the scan needs from outside: is `n` bytes at `at` memory of the game's that can be read; the display buffers;
 * the camera calls. */
struct dc_world {
  int (*readable)(u64 at, u32 n);
  const u64 *display;
  int ndisplay;
  const struct dc_call *calls;
  u64 now;
};

static void dc_scan_clear(struct dc_scan *s) {
  memset(s, 0, sizeof *s);
  s->camera = -1;
}

static int dc_is_draw(u32 op) {
  return op == OP_DRAW_INDEX_2 || op == OP_DRAW_INDEX_AUTO || op == OP_DRAW_INDEX_OFFSET_2 || op == OP_DRAW_INDIRECT ||
         op == OP_DRAW_INDEX_INDIRECT || op == OP_DRAW_INDIRECT_MULTI || op == OP_DRAW_INDEX_INDIRECT_MULTI || op == OP_DRAW_INDEX_MULTI_AUTO;
}

/* One register write of the game's into the scan's copy. */
static void dc_scan_sets(struct dc_scan *s, const u32 *p) {
  u32 op = PM4_OP(p[0]), n = PM4_BODY(p[0]) - 1, at = p[1] & 0xffff;
  if (op == OP_SET_CONTEXT_REG) {
    for (u32 i = 0; i < n && at + i < CX_REGS; i++)
      s->ctx[at + i] = p[2 + i];
  } else if (op == OP_SET_SH_REG) {
    for (u32 i = 0; i < n && at + i < SH_REGS; i++) {
      s->sh[at + i] = p[2 + i];
      if (at + i >= 0x200 && at + i < 0x250)
        s->cs_set[at + i - 0x200] = 1;
    }
  }
}

/* A shader's own hash (the "OrbShdr" footer the compiler leaves after the code), 0 when there is none. */
static u64 dc_shader_hash(const struct dc_world *w, u64 pgm) {
  if (!pgm || (pgm & 0xff) || !w->readable(pgm, 8))
    return 0;
  const u32 *c = DC_AT(pgm);
  if (c[0] != 0xbeeb03ffu) /* s_mov_b32 vcc_hi, <where the footer is> */
    return 0;
  u64 at = pgm + ((u64)c[1] + 1) * 8;
  if (c[1] > 0x40000 || !w->readable(at, 28) || memcmp(DC_AT(at), "OrbShdr", 7) != 0)
    return 0;
  u64 h;
  memcpy(&h, DC_AT(at + 16), 8);
  return h;
}
static u64 dc_pgm(const struct dc_scan *s, u32 stage) { return ((u64)(s->sh[stage + 1] & 0xff) << 40) | ((u64)s->sh[stage] << 8); }

static u64 dc_target0(const struct dc_scan *s) { return (s->ctx[CX_CB_TARGET_MASK] & 0xf) ? (u64)s->ctx[CX_CB_COLOR(0)] << 8 : 0; }
static int dc_is_display(const struct dc_world *w, u64 at) {
  for (int i = 0; at && i < w->ndisplay; i++)
    if (w->display[i] == at)
      return 1;
  return 0;
}

/* The composite's camera: among its vertex shader's arguments, a buffer of 512 bytes. 1: there is one (s->camera says
 * whether it is one of ours). */
static int dc_scene_camera(struct dc_scan *s, const struct dc_world *w) {
  for (u32 i = 0; i + 4 <= 16; i += 2) {
    const u32 *v = s->sh + SH_VS + 4 + i;
    const u64 base = v[0] | (u64)(v[1] & 0xffff) << 32;
    const u32 stride = (v[1] >> 16) & 0x3fff, bytes = stride ? v[2] * stride : v[2];
    if (bytes != 512 || !base || (base & 3) || !w->readable(base, 512))
      continue;
    float f[128];
    memcpy(f, DC_AT(base), sizeof f);
    const float fwd[3] = {f[3], f[7], f[11]};
    memcpy(s->vp, f, sizeof s->vp), memcpy(s->at, f + 108, sizeof s->at);
    s->camera = dc_match(w->calls, w->now, 500000, f + 108, fwd);
    return 1;
  }
  return 0;
}

/* Is this draw, into a picture of the game's own, the glow's? */
static void dc_glow_draw(struct dc_scan *s, const struct dc_world *w) {
  const u32 *u = s->sh + SH_PS + 4, *v = u + 12; /* the pixel shader's: a T#, an S#, a V# */
  const u32 wide = (u[2] & 0x3fff) + 1, high = (u[2] >> 14 & 0x3fff) + 1, bytes = (v[1] >> 16 & 0x3fff) * v[2];
  if (u[1] >> 20 != 0x1c7 || u[3] >> 28 != 9 || (u[3] >> 16 & 15) < 5 || wide < 64 || wide > 1024 || high < 48 || high > 1024 || bytes != DC_POST_BYTES)
    return; /* (11_11_10 floats, six sizes or more) */
  const u64 at = v[0] | (u64)(v[1] & 0xffff) << 32;
  if (!at || (at & 3) || !w->readable(at, DC_POST_BYTES) || dc_shader_hash(w, dc_pgm(s, SH_VS)) != DC_VS_GLOW)
    return;
  memcpy(s->copies, u, sizeof s->copies);
  s->post = at;
}

/* How many dwords the packet at p[at] of n takes; 0: not a packet (the buffer is not read on). */
static u32 dc_packet_len(const u32 *p, u32 at, u32 n) {
  u32 t = PM4_TYPE(p[at]);
  if (t == 2)
    return 1;
  if (t != 3)
    return 0;
  u32 len = PM4_BODY(p[at]) + 1;
  return at + len <= n ? len : 0;
}

static void dc_scan_on(struct dc_scan *t, const u32 *p, u32 n) { /* a buffer's registers, after those of the ones before */
  for (u32 i = 0, len; i < n && (len = dc_packet_len(p, i, n)) != 0; i += len)
    if (PM4_TYPE(p[i]) == 3)
      dc_scan_sets(t, p + i);
}

/* Is the composite in this buffer? t: the registers before it, as far as they are known. 0 no, 1 yes, 2 there is a draw that may
 * be it: its shader or its target was set by a buffer before this one (the game begins a new one after 64 KB, wherever it is). */
static int dc_has_composite(struct dc_scan *t, const struct dc_world *w, const u32 *p, u32 n) {
  int may = 0;
  for (u32 i = 0, len; i < n && (len = dc_packet_len(p, i, n)) != 0; i += len) {
    if (PM4_TYPE(p[i]) != 3)
      continue;
    dc_scan_sets(t, p + i);
    if (!dc_is_draw(PM4_OP(p[i])) || (t->ctx[CX_CB_BLEND0] >> 30 & 1))
      continue;
    const u64 base = (u64)t->ctx[CX_CB_COLOR(0)] << 8, vs = dc_pgm(t, SH_VS);
    if ((base && !dc_is_display(w, base)) || (vs && dc_shader_hash(w, vs) != DC_VS_COMPOSITE))
      continue;
    if (base && vs)
      return 1;
    may = 2;
  }
  return may;
}

/* The unpacked copy of the scene's depth, when it is in this buffer. */
struct dc_depth {
  u64 base; /* 0: not known */
  u32 z_info, w, h;
};
static int dc_depth_copy(struct dc_scan *t, const u32 *p, u32 n, u32 w, u32 h, struct dc_depth *o) {
  dc_scan_clear(t);
  for (u32 i = 0, len; i < n && (len = dc_packet_len(p, i, n)) != 0; i += len) {
    if (PM4_TYPE(p[i]) != 3)
      continue;
    dc_scan_sets(t, p + i);
    if (!dc_is_draw(PM4_OP(p[i])) || !(t->ctx[CX_DB_RENDER_CONTROL] & DB_UNPACK) || (t->ctx[CX_DB_Z_INFO] & 3) != 3)
      continue; /* (3: 32-bit floats) */
    const u32 size = t->ctx[CX_DB_DEPTH_SIZE], dw = ((size & 0x7ff) + 1) * 8, dh = ((size >> 11 & 0x7ff) + 1) * 8;
    if (dw < w || dh < h || dw >= w + 256 || dh >= h + 256 || !t->ctx[CX_DB_Z_READ_BASE])
      continue; /* (the shadows' is unpacked the same way, 2048x4096: taken for it, an eye was a grid for two seconds) */
    o->base = (u64)t->ctx[CX_DB_Z_READ_BASE] << 8, o->z_info = t->ctx[CX_DB_Z_INFO], o->w = dw, o->h = dh;
    return 1;
  }
  return 0;
}

enum { DC_OTHER, DC_DISPLAY_SCENE, DC_HUD_DRAW }; /* what a packet was */

/* One packet at p: its registers into the scan, and what it is for the frame. */
static int dc_scan_packet(struct dc_scan *s, const struct dc_world *w, const u32 *p) {
  u32 op = PM4_OP(p[0]);
  if (op == OP_SET_CONTEXT_REG || op == OP_SET_SH_REG) {
    dc_scan_sets(s, p);
    return DC_OTHER;
  }
  if (op == OP_INDIRECT_BUFFER) { /* a buffer called from this one: read for its registers, never cut in two */
    u64 at = p[1] | (u64)(p[2] & 0xffff) << 32;
    u32 n = p[3] & 0xfffff, was = s->display_draws;
    if (s->nested || !at || (at & 3) || !w->readable(at, n * 4)) {
      s->bad = 1;
      return DC_OTHER;
    }
    s->nested = 1;
    const u32 *q = DC_AT(at);
    for (u32 i = 0, len; i < n && (len = dc_packet_len(q, i, n)) != 0; i += len)
      if (PM4_TYPE(q[i]) == 3)
        dc_scan_packet(s, w, q + i);
    s->nested = 0;
    if (s->display_draws != was)
      s->bad = 1;
    return DC_OTHER;
  }
  if (op == OP_COND_EXEC || op == OP_PRED_EXEC)
    s->counted = 1;
  if (!dc_is_draw(op))
    return DC_OTHER;
  s->draws++;
  u64 target = dc_target0(s);
  if (!dc_is_display(w, target)) {
    if (!s->hud && !s->scene)
      dc_glow_draw(s, w);
    return s->hud ? DC_HUD_DRAW : DC_OTHER;
  }
  s->display = target;
  s->display_draws++;
  if (!s->hud || !s->scene) {
    const u64 hash = s->display_draws <= 64 ? dc_shader_hash(w, dc_pgm(s, SH_VS)) : 0;
    if (!s->scene && hash == DC_VS_COMPOSITE) { /* it covers whatever was drawn there before */
      s->scene = 1, s->hud = 0;
      dc_scene_camera(s, w);
      return DC_DISPLAY_SCENE;
    }
    if (s->scene && hash == DC_VS_OVERLAY)
      return DC_DISPLAY_SCENE;
  }
  s->hud = 1;
  return DC_HUD_DRAW;
}

/* ---- the HUD drawn apart ---- */
/* A blend control as the HUD's own picture needs it: the colours as the game blends them, the alpha the coverage (1 -
 * the product of what each draw lets through), so the picture is premultiplied and can be put over anything. */
#define BL_ZERO 0u
#define BL_ONE 1u
#define BL_SRC_ALPHA 4u
#define BL_INV_SRC_ALPHA 5u
static u32 dc_hud_blend(u32 b) {
  u32 src = b & 0x1f, dst = b >> 8 & 0x1f;
  if (!(b >> 30 & 1)) /* no blending: the draw covers what is there; its own alpha is the coverage */
    return b;
  u32 as, ad;
  if (dst == BL_INV_SRC_ALPHA)
    as = BL_ONE, ad = BL_INV_SRC_ALPHA;
  else if (dst == BL_ONE) /* adds light: covers nothing */
    as = BL_ZERO, ad = BL_ONE;
  else if (dst == BL_ZERO && src != BL_ZERO)
    as = BL_ONE, ad = BL_ZERO;
  else
    as = BL_ZERO, ad = BL_ONE;
  return (b & ~((0x1fu << 16) | (7u << 21) | (0x1fu << 24))) | as << 16 | ad << 24 | 1u << 29;
}

struct dc_hud {
  u64 display, target; /* the game's display buffer, our picture of the same shape */
  /* the registers as the GPU has them where the copy stands */
  u32 base, info, blend, mask;
  u32 draws;
  u32 into, first_info; /* how many went into the display buffer, and its CB_COLOR0_INFO at the first */
};
static u32 *dc_set_cx(u32 *o, u32 reg, u32 v) {
  o[0] = PM4_3(OP_SET_CONTEXT_REG, 2), o[1] = reg, o[2] = v;
  return o + 3;
}
/* Before a draw: the target, the blend and the write mask it has to have; the game's own when it doesn't draw into the
 * display buffer. The game's display buffer keeps a note of its cleared tiles (CB_FAST); our picture has none. Room for 12
 * dwords. */
static u32 *dc_hud_state(struct dc_hud *h, const struct dc_scan *s, u32 *o) {
  u32 base = s->ctx[CX_CB_COLOR(0)], info = s->ctx[CX_CB_COLOR(0) + CB_INFO], blend = s->ctx[CX_CB_BLEND0], mask = s->ctx[CX_CB_TARGET_MASK];
  if ((u64)base << 8 == h->display) {
    if (!h->into++)
      h->first_info = info;
    base = (u32)(h->target >> 8), info &= ~CB_FAST, blend = dc_hud_blend(blend);
    if (mask & 7)
      mask |= 8;
  }
  if (base != h->base)
    o = dc_set_cx(o, CX_CB_COLOR(0), h->base = base);
  if (info != h->info)
    o = dc_set_cx(o, CX_CB_COLOR(0) + CB_INFO, h->info = info);
  if (blend != h->blend)
    o = dc_set_cx(o, CX_CB_BLEND0, h->blend = blend);
  if (mask != h->mask)
    o = dc_set_cx(o, CX_CB_TARGET_MASK, h->mask = mask);
  return o;
}
/* The packet at p (len dwords; its registers are in the scan already) into the HUD's copy at o; the end of what was
 * written, or 0 when `end` is too near. */
static u32 *dc_hud_packet(struct dc_hud *h, const struct dc_scan *s, const u32 *p, u32 len, u32 *o, const u32 *end) {
  if (o + len + 12 > end)
    return 0;
  u32 op = PM4_TYPE(p[0]) == 3 ? PM4_OP(p[0]) : OP_NOP;
  if (dc_is_draw(op)) {
    if ((u64)s->ctx[CX_CB_COLOR(0)] << 8 == h->display && CB_MODE(s->ctx[CX_CB_CONTROL]) == 2)
      return o; /* the display buffer's cleared tiles written out: ours has none */
    o = dc_hud_state(h, s, o);
    h->draws++;
  } else if (op == OP_SET_CONTEXT_REG) {
    u32 at = p[1] & 0xffff, n = len - 2;
    if (at <= CX_CB_COLOR(0) && CX_CB_COLOR(0) < at + n)
      h->base = p[2 + CX_CB_COLOR(0) - at];
    if (at <= CX_CB_COLOR(0) + CB_INFO && CX_CB_COLOR(0) + CB_INFO < at + n)
      h->info = p[2 + CX_CB_COLOR(0) + CB_INFO - at];
    if (at <= CX_CB_BLEND0 && CX_CB_BLEND0 < at + n)
      h->blend = p[2 + CX_CB_BLEND0 - at];
    if (at <= CX_CB_TARGET_MASK && CX_CB_TARGET_MASK < at + n)
      h->mask = p[2 + CX_CB_TARGET_MASK - at];
  }
  memcpy(o, p, len * 4);
  return o + len;
}

/* A frame begins with the GPU waiting until its display buffer is off the screen (sceGnmInsertWaitFlipDone: a label to
 * become 0, dword 352 of the first buffer): that isn't work. -> the dword after it, 0: not found before the first draw. */
#define DC_WAIT_WITHIN 1024u
#define DC_WAIT_LEN 7u
static u32 dc_after_wait(const u32 *p, u32 n) {
  for (u32 i = 0, len; i < n && i < DC_WAIT_WITHIN && (len = dc_packet_len(p, i, n)) != 0; i += len) {
    const u32 h = p[i], op = PM4_OP(h);
    if (PM4_TYPE(h) != 3)
      continue;
    if (dc_is_draw(op) || op == OP_DISPATCH_DIRECT || op == OP_DISPATCH_INDIRECT || op == OP_INDIRECT_BUFFER || op == OP_COND_EXEC || op == OP_PRED_EXEC)
      return 0;
    if (op == OP_WAIT_REG_MEM && len == DC_WAIT_LEN && (p[i + 1] & 0x17) == 0x13 && !p[i + 4] && p[i + 5] == 0xffffffffu)
      return i + len;
  }
  return 0;
}

/* ---- our own work between the game's packets ---- */
/* Everything drawn and dispatched before is done, its caches written back, `value` at `label`; with clock the GPU's
 * 64-bit clock there instead. */
static u32 *dc_eop(u32 *o, u64 label, u32 value, int clock) {
  o[0] = PM4_3(OP_EVENT_WRITE_EOP, 5);
  o[1] = 0x14u | 5u << 8 | 1u << 15 | 1u << 16 | 1u << 17; /* CACHE_FLUSH_AND_INV_TS, L1 and L2 too */
  o[2] = (u32)label;
  o[3] = (u32)(label >> 32 & 0xffff) | (clock ? 3u : 1u) << 29;
  o[4] = value, o[5] = 0;
  return o + 6;
}
/* the queue goes on once `label` holds `value` */
static u32 *dc_wait(u32 *o, u64 label, u32 value) {
  o[0] = PM4_3(OP_WAIT_REG_MEM, 6);
  o[1] = 3u | 1u << 4; /* equal, in memory */
  o[2] = (u32)label, o[3] = (u32)(label >> 32), o[4] = value, o[5] = 0xffffffffu, o[6] = 10;
  return o + 7;
}
static u32 *dc_acquire(u32 *o) { /* what the CPU or a finished pass wrote is read fresh */
  o[0] = PM4_3(OP_ACQUIRE_MEM, 6);
  o[1] = 1u << 22 | 1u << 23 | 1u << 27 | 1u << 29, o[2] = 0xffffffffu, o[3] = 0xff, o[4] = 0, o[5] = 0, o[6] = 10;
  return o + 7;
}
/* A compute pass of ours: 8x8 groups, its constants' address in the first two user registers. */
struct dc_shader {
  u64 at;
  u32 vgprs, sgprs;
};
static u32 *dc_dispatch(u32 *o, const struct dc_shader *sh, u64 consts, u32 gx, u32 gy) {
  *o++ = PM4_3(OP_SET_SH_REG, 4) | PM4_CS, *o++ = SH_CS_START, *o++ = 0, *o++ = 0, *o++ = 0;
  *o++ = PM4_3(OP_SET_SH_REG, 4) | PM4_CS, *o++ = SH_CS_THREADS, *o++ = 8, *o++ = 8, *o++ = 1;
  *o++ = PM4_3(OP_SET_SH_REG, 3) | PM4_CS, *o++ = SH_CS_PGM, *o++ = (u32)(sh->at >> 8), *o++ = (u32)(sh->at >> 40);
  *o++ = PM4_3(OP_SET_SH_REG, 3) | PM4_CS, *o++ = SH_CS_RSRC;
  *o++ = ((sh->vgprs - 1) / 4) | ((sh->sgprs - 1) / 8) << 6 | 0xc0u << 12 | 1u << 21;
  *o++ = 2u << 1 | 1u << 7 | 1u << 8 | 1u << 11;
  *o++ = PM4_3(OP_SET_SH_REG, 3) | PM4_CS, *o++ = SH_CS_USER, *o++ = (u32)consts, *o++ = (u32)(consts >> 32);
  *o++ = PM4_3(OP_DISPATCH_DIRECT, 4) | PM4_CS, *o++ = gx, *o++ = gy, *o++ = 1, *o++ = 0x41;
  return o;
}
/* The compute registers our passes used, back to what the frame had there (the ones it has set). Room for 40 dwords. */
static u32 *dc_cs_back(u32 *o, const u32 cs[0x50], const u8 set[0x50]) {
  static const u8 k_ours[] = {0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0c, 0x0d, 0x12, 0x13, 0x40, 0x41};
  for (u32 i = 0; i < sizeof k_ours; i++)
    if (set[k_ours[i]])
      *o++ = PM4_3(OP_SET_SH_REG, 2) | PM4_CS, *o++ = 0x200u + k_ours[i], *o++ = cs[k_ours[i]];
  return o;
}
#pragma clang diagnostic pop
