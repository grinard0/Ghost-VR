/* A part of dc128_gpu.c, for checks only ("stuck" in the game's dcrecord file: g_dc.stuck): what the graphics chip waits
 * for when no frame ever finishes. The first command buffers are kept as they went out, with the compute queues' calls;
 * if nothing is finished 3 s later, what lies now at every label those commands write or wait for goes in beside them.
 * The log says where the record is, the payload's peek.cmd fetches it, tools/re/dc128_stuck.py reads it.
 *
 * The record: "DCSTUCK1", then pieces as in dc128_rec.h ({ u32 what, u32 bytes, u64 where }, on 16). What: 1 a command
 * buffer, 2 a constant engine's, 3 a page of memory, 8 a submit { u32 its number, buffers, flip, 0; u64 when }, 9 a
 * compute queue rung { u32 queue, up to where; u64 when }, 10 a compute queue { u32 queue, dwords; u64 ring, read
 * pointer's address, read pointer }, 11 one that was found through another, 0 the end.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#define STUCK_MAX (32u << 20)
#define STUCK_SUBMITS 24
#define STUCK_QUEUES 64
static struct {
  u8 *mem;
  u64 at, first;
  u32 submits, full, done, busy;
  struct {
    u64 ring, rptr;
    u32 dw, vqid;
  } q[STUCK_QUEUES];
  u32 nq;
  u64 page[4096];
  u32 pages;
} g_stuck;

static void stuck_put(u32 what, u64 where, const void *from, u32 bytes) {
  while (__atomic_exchange_n(&g_stuck.busy, 1, __ATOMIC_ACQUIRE))
    ;
  if (g_stuck.mem && !g_stuck.done && g_stuck.at + 16 + bytes + 64 <= STUCK_MAX) {
    u8 *o = g_stuck.mem + g_stuck.at;
    memcpy(o, &what, 4), memcpy(o + 4, &bytes, 4), memcpy(o + 8, &where, 8);
    if (bytes)
      memcpy(o + 16, from, bytes);
    g_stuck.at += (16 + (u64)bytes + 15) & ~15ull;
  } else {
    g_stuck.full = 1;
  }
  __atomic_store_n(&g_stuck.busy, 0, __ATOMIC_RELEASE);
}

/* a compute queue of the game's (system.c: mapped, then rung) */
void dc_stuck_queue(u32 vqid, const void *ring, u32 dw, const void *rptr) {
  if (!g_dc.stuck || g_stuck.nq >= STUCK_QUEUES)
    return;
  const u32 k = g_stuck.nq++;
  g_stuck.q[k].vqid = vqid, g_stuck.q[k].ring = (u64)ring, g_stuck.q[k].dw = dw, g_stuck.q[k].rptr = (u64)rptr;
}
void dc_stuck_ding(u32 vqid, u32 next) {
  if (!g_dc.stuck || !g_stuck.mem || g_stuck.done)
    return;
  const u64 now = now_us();
  const u32 w[4] = {vqid, next, (u32)now, (u32)(now >> 32)};
  stuck_put(9, 0, w, sizeof w);
}

static void stuck_submit(u32 count, void *const *dcb, const u32 *bytes, void *const *ccb, const u32 *cbytes, u32 flip) {
  if (!g_dc.stuck || g_stuck.done || g_stuck.submits >= STUCK_SUBMITS)
    return;
  if (!g_stuck.mem) {
    if (g_stuck.submits || !(g_stuck.mem = vr2_dalloc(STUCK_MAX, 0x10000))) {
      LOG("dc128: stuck: no memory to keep the first frames");
      g_dc.stuck = 0;
      return;
    }
    memcpy(g_stuck.mem, "DCSTUCK1", 8), g_stuck.at = 16;
  }
  const u64 now = now_us();
  if (!g_stuck.first)
    g_stuck.first = now;
  const u32 w[6] = {g_stuck.submits++, count, flip, 0, (u32)now, (u32)(now >> 32)};
  stuck_put(8, 0, w, sizeof w);
  for (u32 i = 0; i < count; i++) {
    if (dcb[i] && bytes[i])
      stuck_put(1, (u64)dcb[i], dcb[i], bytes[i]);
    if (ccb && cbytes && ccb[i] && cbytes[i])
      stuck_put(2, (u64)ccb[i], ccb[i], cbytes[i]);
  }
}

static void stuck_page(u64 at) {
  const u64 page = at & ~0xfffull;
  u32 k = (u32)((page >> 12) * 2654435761u) % 4096;
  for (; g_stuck.page[k]; k = (k + 1) % 4096)
    if (g_stuck.page[k] == page)
      return;
  if (g_stuck.pages >= 3000 || !readable(page, 4096))
    return;
  g_stuck.page[k] = page, g_stuck.pages++;
  stuck_put(3, page, (const void *)page, 4096);
}

/* every label these commands write or wait for; what they call is gone through too */
static void stuck_labels(const u32 *p, u32 n, int deeper) {
  for (u32 i = 0, len; i < n && (len = dc_packet_len(p, i, n)) != 0; i += len) {
    if (PM4_TYPE(p[i]) != 3)
      continue;
    const u32 op = PM4_OP(p[i]), *w = p + i + 1;
    u64 at = 0;
    if (op == OP_WAIT_REG_MEM && len >= 7 && (w[0] >> 4 & 3) == 1)
      at = w[1] | (u64)(w[2] & 0xffff) << 32;
    else if ((op == OP_EVENT_WRITE_EOP || op == 0x48) && len >= 5) /* and EVENT_WRITE_EOS */
      at = w[1] | (u64)(w[2] & 0xffff) << 32;
    else if (op == OP_RELEASE_MEM && len >= 7)
      at = w[2] | (u64)(w[3] & 0xffff) << 32;
    else if (op == 0x37 && len >= 5 && (w[0] >> 8 & 15) != 0) /* WRITE_DATA */
      at = w[1] | (u64)(w[2] & 0xffff) << 32;
    else if (op == OP_INDIRECT_BUFFER && len >= 4 && deeper) {
      const u64 ib = (w[0] & ~3u) | (u64)(w[1] & 0xffff) << 32;
      const u32 dw = w[2] & 0xfffff;
      if (dw && readable(ib, dw * 4)) {
        stuck_put(11, ib, (const void *)ib, dw * 4);
        stuck_labels((const u32 *)ib, dw, deeper - 1);
      }
      continue;
    }
    if (at)
      stuck_page(at & ~3ull);
  }
}

static void stuck_step(u64 now) {
  if (!g_dc.stuck || g_stuck.done || !g_stuck.first || now - g_stuck.first < 3000000)
    return;
  if (g_ever) {
    g_dc.stuck = 0;
    LOG("dc128: stuck: frames finish, nothing to look for");
    return;
  }
  const u64 end = g_stuck.at;
  for (u64 at = 16; at + 16 <= end;) {
    u32 what, bytes;
    memcpy(&what, g_stuck.mem + at, 4), memcpy(&bytes, g_stuck.mem + at + 4, 4);
    if (what == 1)
      stuck_labels((const u32 *)(g_stuck.mem + at + 16), bytes / 4, 1);
    at += (16 + (u64)bytes + 15) & ~15ull;
  }
  for (u32 i = 0; i < g_stuck.nq; i++) {
    const u64 ring = g_stuck.q[i].ring, rptr = g_stuck.q[i].rptr;
    const u32 dw = g_stuck.q[i].dw;
    u32 w[8] = {g_stuck.q[i].vqid, dw, (u32)ring, (u32)(ring >> 32), (u32)rptr, (u32)(rptr >> 32), 0, 0};
    if (readable(rptr, 4))
      w[6] = *(const volatile u32 *)rptr;
    stuck_put(10, ring, w, sizeof w);
    if (!dw || dw > 0x40000 || !readable(ring, dw * 4))
      continue;
    stuck_put(11, ring, (const void *)ring, dw * 4);
    stuck_labels((const u32 *)ring, dw, 1);
  }
  stuck_put(0, 0, 0, 0);
  g_stuck.done = 1;
  LOG("dc128: stuck: %u submits, %u queues, %u pages%s; the record is at 0x%lx, 0x%lx bytes", g_stuck.submits, g_stuck.nq, g_stuck.pages,
      g_stuck.full ? " (not all: full)" : "", (u64)g_stuck.mem, g_stuck.at);
}
