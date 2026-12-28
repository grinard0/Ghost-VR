/* A part of dc128_gpu.c, for checks only (the game's folder has record.txt: g_dc.record): one whole frame of the game's
 * kept as it was handed over, with what its draws read but their textures, so the Mac can go through it again
 * (tools/re/dc128_frame.py, tests/ps4/test_dc128_frames.c). Holding the touch pad for the recentre asks for one. The
 * log says where it lies; the payload's peek.cmd fetches it.
 *
 * The record: "DCFRAME1", then pieces of { u32 what, u32 bytes, u64 where }, each followed by its bytes and starting on
 * 16. What: 1 a command buffer, 2 a constant engine's, 3 a page of memory, 4 the registers before the frame (struct
 * dc_scan's ctx, sh), 5 the display buffers (their attributes, then their addresses), 6 the cameras (struct dc_call),
 * 0 the end.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#define REC_MAX (64u << 20)
#define REC_PAGES 12288
static struct {
  volatile u32 wanted;
  u8 *mem;
  u64 at;
  u64 page[REC_PAGES]; /* the pages kept, by their address (0: none) */
  u32 pages, full;
} g_rec;

void dc_record_next(void) { __atomic_store_n(&g_rec.wanted, 2, __ATOMIC_RELEASE); } /* two in a row: both eyes */

int dc_recording(void) { return __atomic_load_n(&g_rec.wanted, __ATOMIC_ACQUIRE) != 0; }

static void rec_memory(void) {
  g_rec.mem = vr2_dalloc(REC_MAX, 0x10000);
  LOG("dc128: %s", g_rec.mem ? "the touch pad held records two frames" : "no memory to record a frame");
}

static void rec_put(u32 what, u64 where, const void *from, u32 bytes) {
  if (g_rec.at + 16 + bytes + 32 > REC_MAX) {
    g_rec.full = 1;
    return;
  }
  u8 *o = g_rec.mem + g_rec.at;
  memcpy(o, &what, 4), memcpy(o + 4, &bytes, 4), memcpy(o + 8, &where, 8);
  if (bytes)
    memcpy(o + 16, from, bytes);
  g_rec.at += (16 + (u64)bytes + 15) & ~15ull;
}

static int rec_page(u64 at) { /* 1: new */
  const u64 page = at & ~0xfffull;
  u32 k = (u32)((page >> 12) * 2654435761u) % REC_PAGES;
  for (; g_rec.page[k]; k = (k + 1) % REC_PAGES)
    if (g_rec.page[k] == page)
      return 0;
  if (g_rec.pages >= REC_PAGES * 3 / 4 || !readable(page, 4096))
    return 0;
  g_rec.page[k] = page, g_rec.pages++;
  rec_put(3, page, (const void *)page, 4096);
  return 1;
}
static void rec_range(u64 at, u32 bytes) {
  for (u64 p = at & ~0xfffull; p < at + bytes; p += 4096)
    rec_page(p);
}

/* what a table or a shader's user data points to: buffers, and tables again */
static void rec_words(const u32 *u, u32 n, int deeper) {
  for (u32 i = 0; i + 2 <= n; i += 2) {
    const u64 at = u[i] | (u64)(u[i + 1] & 0xffff) << 32;
    const u32 stride = u[i + 1] >> 16 & 0x3fff;
    if (at < 0x100000 || (at & 3) || !readable(at, 64))
      continue;
    if (i + 4 <= n && u[i + 2] && u[i + 2] < 0x100000 && (u[i + 3] >> 30) == 0 && (u[i + 3] & 0xfff)) { /* a V# */
      const u64 size = stride ? (u64)u[i + 2] * stride : u[i + 2];
      if (size <= 0x4000)
        rec_range(at, (u32)size);
      continue;
    }
    if (u[i + 1] >> 16 || !deeper)
      continue;
    rec_range(at, 512);
    if (readable(at, 512))
      rec_words((const u32 *)at, 128, deeper - 1);
  }
}
static void rec_shader(u64 pgm) {
  if (!pgm || !readable(pgm, 8))
    return;
  const u32 *c = (const u32 *)pgm;
  rec_range(pgm, c[0] == 0xbeeb03ffu && c[1] < 0x8000 ? (c[1] + 1) * 8 + 28 : 4096);
}

static void record_frame(u32 count, void **dcb, u32 *bytes, void **ccb, u32 *cbytes, const u32 *attr) {
  if (!__atomic_load_n(&g_rec.wanted, __ATOMIC_ACQUIRE))
    return;
  static struct dc_scan s;
  static struct dc_call calls[DC_CALLS];
  static const u32 *copy[MAX_DCB];
  if (!g_rec.mem) {
    g_rec.wanted = 0;
    return;
  }
  const int first = g_rec.wanted == 2;
  if (first)
    memcpy(g_rec.mem, "DCFRAME1", 8), g_rec.at = 16;
  memset(g_rec.page, 0, sizeof g_rec.page), g_rec.pages = g_rec.full = 0;
  memset(&s, 0, sizeof s);
  rec_put(4, 0, s.ctx, sizeof s.ctx + sizeof s.sh); /* (the game's first buffer begins with everything cleared) */
  _Static_assert(__builtin_offsetof(struct dc_scan, sh) == __builtin_offsetof(struct dc_scan, ctx) + sizeof s.ctx, "record");
  u64 shown[21];
  memcpy(shown, attr, 40);
  memcpy(shown + 5, g_vr.vo_buffers, 128);
  rec_put(5, 0, shown, sizeof shown);
  dc_calls(calls);
  rec_put(6, now_us(), calls, sizeof calls);
  for (u32 i = 0; i < count && !g_rec.full; i++) {
    copy[i] = (const u32 *)(g_rec.mem + g_rec.at + 16);
    rec_put(1, (u64)dcb[i], dcb[i], bytes[i]);
    if (ccb && cbytes && cbytes[i] && ccb[i] && readable((u64)ccb[i], cbytes[i]))
      rec_put(2, (u64)ccb[i], ccb[i], cbytes[i]);
  }
  for (u32 i = 0; i < count && !g_rec.full; i++) {
    const u32 *p = copy[i], n = bytes[i] / 4;
    for (u32 k = 0, len; k < n && (len = dc_packet_len(p, k, n)) != 0; k += len) {
      if (PM4_TYPE(p[k]) != 3)
        continue;
      dc_scan_sets(&s, p + k);
      const u32 op = PM4_OP(p[k]);
      if (op == OP_DISPATCH_DIRECT || op == OP_DISPATCH_INDIRECT) {
        rec_shader(dc_pgm(&s, SH_CS_PGM)), rec_words(s.sh + SH_CS_USER, 16, 2);
      } else if (dc_is_draw(op)) {
        rec_shader(dc_pgm(&s, SH_VS)), rec_words(s.sh + SH_VS + 4, 16, 2);
        rec_shader(dc_pgm(&s, SH_PS)), rec_words(s.sh + SH_PS + 4, 16, 2);
      }
    }
  }
  rec_put(0, 0, 0, 0);
  __atomic_store_n(&g_rec.wanted, first ? 1 : 0, __ATOMIC_RELEASE);
  LOG("dc128: frame recorded: %u buffers, %u pages%s; the record is at 0x%lx, 0x%lx bytes", count, g_rec.pages,
      g_rec.full ? " (not all: full)" : "", (u64)g_rec.mem, g_rec.at);
  LOG("dc128: read from buffer %u on: scene %d, camera %d, cut at %d+%u, %u draws to the screen at 0x%lx, bad %d; depth 0x%lx",
      g_read.from, g_scan.scene, g_scan.camera, g_read.cut_dcb, g_read.cut_at, g_scan.display_draws, g_scan.display, g_scan.bad, g_depth_at.base);
  for (u32 i = 0; first && i < SLOTS; i++)
    LOG("dc128: slot %u: colour %p, 1/distance %p, HUD %p", i, g.slot[i].colour, g.slot[i].near, g.slot[i].hudpic);
}
