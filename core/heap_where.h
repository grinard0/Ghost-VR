/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * heap_where.h: when a PS4 game's libc refuses a free ("[SceLibc] A heap error is detected"), what TGOVR knows of
 * at that address. The agent notes the buffers it knows (the textures every frame hands it, the game's display buffers,
 * its own memory, the frame labels it zeroes) and, as the game prints its heap report, says which of them holds the
 * freed address or sits nearest to it.
 *
 * Why: Shadow Legend VR 748 (1.4.12) printed the report 0.38 s after its first VR frame, at the game's own render size:
 *   [SceLibc] -- Mspace Name -- / ALLOC_GFX ( 1) / -- Address for free (or delete) -- / 0x0000000227768f40
 *   -- Segments -- / 0x0000000224a00000 - 0x00000002c4a00000, every word printed around the address 0.
 * Unity's deferred free (eboot 0x12ac8b5) handed libc a block whose header is 0. The frames TGOVR had been handed held
 * two 3456x1944 textures in that same heap (0x2340e0200, 0x246049100), and the log can't say whether the freed address
 * was in one of them, in something TGOVR wrote, or in neither. Shadow Legend 401/417 and Darkness Rollercoaster 510
 * ended the same way with the raised render scale (unity_learn.h), so the raise is not the whole story.
 *
 * Plain C over integers, no libc: the agent builds it freestanding, tests/ps4/test_heap_where.c on the Mac. */
#ifndef GV_HEAP_WHERE_H
#define GV_HEAP_WHERE_H

#include <stddef.h>
#include <stdint.h>

#define HW_MAX 48
#define HW_WHAT 64
#define HW_NEAR (16ull << 20) /* a buffer this close to the address is named as its neighbour */

struct hw_range {
  uint64_t lo, hi;
  uint32_t first, last; /* the frames it was seen in (textures, labels) */
  uint32_t keep;        /* not pushed out by newer ones (display buffers, TGOVR's own memory) */
  char what[HW_WHAT];
};
struct hw_table {
  struct hw_range r[HW_MAX];
  uint32_t n;
};

/* GCN buffer data formats (T# dw1[25:20]) as bytes per element */
static inline uint32_t hw_dfmt_bytes(uint32_t dfmt) {
  static const uint8_t k[16] = {4, 1, 2, 2, 4, 4, 4, 4, 4, 4, 4, 8, 8, 12, 16, 4};
  return dfmt < 16 ? k[dfmt] : 4;
}

/* A GCN T#'s memory: base (the CPU's address: the low 40 bits), width, height and its bytes as pitch x height x element.
 * A tiled texture runs a little past that (its tiles are padded), so "past its end" by a few KB can still be inside. */
static inline void hw_tsharp(const uint32_t t[8], uint64_t *lo, uint64_t *bytes, uint32_t *w, uint32_t *h) {
  const uint64_t base = (((uint64_t)t[0] | ((uint64_t)(t[1] & 0xff) << 32)) << 8) & ((1ull << 40) - 1);
  const uint32_t width = (t[2] & 0x3fff) + 1, height = ((t[2] >> 14) & 0x3fff) + 1, pitch = ((t[4] >> 13) & 0x3fff) + 1;
  *lo = base;
  *bytes = (uint64_t)pitch * height * hw_dfmt_bytes((t[1] >> 20) & 0x3f);
  *w = width, *h = height;
}

static inline void hw_copy(char *d, const char *s) {
  size_t i = 0;
  for (; s && s[i] && i + 1 < HW_WHAT; i++)
    d[i] = s[i];
  d[i] = 0;
}

/* The entry for exactly this range, or -1 */
static inline int hw_find(const struct hw_table *t, uint64_t lo, uint64_t hi) {
  for (uint32_t i = 0; i < t->n && i < HW_MAX; i++)
    if (t->r[i].lo == lo && t->r[i].hi == hi)
      return (int)i;
  return -1;
}

/* Seen again in `frame`: 1 when it was known (the caller then needn't make its name) */
static inline int hw_seen(struct hw_table *t, uint64_t lo, uint64_t bytes, uint32_t frame) {
  const int i = hw_find(t, lo, lo + bytes);
  if (i < 0)
    return 0;
  t->r[i].last = frame;
  return 1;
}

/* A new buffer; when the table is full it takes the place of the one seen longest ago (never a kept one) */
static inline void hw_add(struct hw_table *t, uint64_t lo, uint64_t bytes, uint32_t frame, const char *what, int keep) {
  if (!lo || !bytes || hw_seen(t, lo, bytes, frame))
    return;
  uint32_t at = t->n;
  if (at >= HW_MAX) {
    int old = -1;
    for (uint32_t i = 0; i < HW_MAX; i++)
      if (!t->r[i].keep && (old < 0 || t->r[i].last < t->r[old].last))
        old = (int)i;
    if (old < 0)
      return;
    at = (uint32_t)old;
  } else {
    t->n++;
  }
  struct hw_range *r = &t->r[at];
  r->lo = lo, r->hi = lo + bytes, r->first = r->last = frame, r->keep = (uint32_t)keep;
  hw_copy(r->what, what);
}

/* ---- the game's heap report, line by line ([SceLibc] lines as libc prints them) ---- */
struct hw_heap {
  int state; /* 0 none, 1 in a report, 2/3/4: the next line is the mspace / the address / the reason */
  char mspace[32], reason[48];
  uint64_t addr;
};

static inline int hw_starts(const char *p, size_t n, const char *s) {
  size_t i = 0;
  for (; s[i]; i++)
    if (i >= n || p[i] != s[i])
      return 0;
  return 1;
}
static inline int hw_has(const char *p, size_t n, const char *s) {
  for (size_t i = 0; i < n; i++)
    if (hw_starts(p + i, n - i, s))
      return 1;
  return 0;
}

/* One line the game printed (no newline). 1 when it was the freed address: hw_heap holds the mspace and the address. */
static inline int hw_heap_line(struct hw_heap *h, const char *p, size_t n) {
  static const char tag[] = "[SceLibc] ";
  const size_t k = sizeof tag - 1;
  if (!hw_starts(p, n, tag))
    return 0;
  p += k, n -= k;
  if (hw_has(p, n, "A heap error is detected")) {
    h->state = 1, h->mspace[0] = h->reason[0] = 0, h->addr = 0;
    return 0;
  }
  if (!h->state)
    return 0;
  if (hw_starts(p, n, "-- ")) {
    h->state = hw_has(p, n, "Mspace Name") ? 2 : hw_has(p, n, "Address for free") ? 3 : hw_has(p, n, "Error reason") ? 4 : 1;
    return 0;
  }
  const int want = h->state;
  h->state = 1;
  if (want == 2 || want == 4) {
    char *d = want == 2 ? h->mspace : h->reason;
    const size_t cap = want == 2 ? sizeof h->mspace : sizeof h->reason;
    size_t i = 0;
    for (; i < n && i + 1 < cap; i++)
      d[i] = p[i];
    d[i] = 0;
    return 0;
  }
  if (want != 3 || n < 3 || p[0] != '0' || (p[1] != 'x' && p[1] != 'X'))
    return 0;
  uint64_t v = 0;
  size_t i = 2;
  for (; i < n; i++) {
    const char c = p[i];
    const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (d < 0)
      break;
    v = v << 4 | (uint64_t)d;
  }
  if (i == 2)
    return 0;
  h->addr = v;
  return 1;
}

/* ---- what holds the address ---- */
typedef int (*hw_print)(char *out, size_t n, const char *fmt, ...);

static inline size_t hw_len(const char *s) {
  size_t n = 0;
  while (s[n])
    n++;
  return n;
}

static inline void hw_frames(char *out, size_t n, const struct hw_range *r, hw_print pf) {
  if (r->keep)
    out[0] = 0;
  else if (r->first == r->last)
    pf(out, n, ", frame %u", r->first);
  else
    pf(out, n, ", frames %u-%u", r->first, r->last);
}

/* One line about `addr` over a table of `kind` ("buffers TGOVR knows of"): the entries that hold it, else its nearest
 * neighbour on each side (within HW_NEAR). Returns how many hold it. */
static inline int hw_say(char *out, size_t n, const struct hw_table *t, const char *kind, uint64_t addr, hw_print pf) {
  if (!n)
    return 0;
  out[0] = 0;
  int in = 0, below = -1, above = -1;
  size_t used = 0;
  char fr[40];
  for (uint32_t i = 0; i < t->n && i < HW_MAX; i++) {
    const struct hw_range *r = &t->r[i];
    if (addr >= r->lo && addr < r->hi) {
      hw_frames(fr, sizeof fr, r, pf);
      if (used < n)
        pf(out + used, n - used, "%sinside %s (0x%lx-0x%lx%s), 0x%lx into it", in ? "; also " : "", r->what,
           (unsigned long)r->lo, (unsigned long)r->hi, fr, (unsigned long)(addr - r->lo));
      used = hw_len(out);
      in++;
    } else if (r->hi <= addr && addr - r->hi < HW_NEAR && (below < 0 || r->hi > t->r[below].hi)) {
      below = (int)i;
    } else if (r->lo > addr && r->lo - addr < HW_NEAR && (above < 0 || r->lo < t->r[above].lo)) {
      above = (int)i;
    }
  }
  if (in)
    return in;
  pf(out, n, "in none of the %u %s", t->n, kind);
  used = hw_len(out);
  if (below >= 0 && used < n) {
    const struct hw_range *r = &t->r[below];
    hw_frames(fr, sizeof fr, r, pf);
    pf(out + used, n - used, "; %lu KB past the end of %s (0x%lx-0x%lx%s)", (unsigned long)((addr - r->hi) >> 10),
       r->what, (unsigned long)r->lo, (unsigned long)r->hi, fr);
    used = hw_len(out);
  }
  if (above >= 0 && used < n) {
    const struct hw_range *r = &t->r[above];
    hw_frames(fr, sizeof fr, r, pf);
    pf(out + used, n - used, "; %lu KB before %s (0x%lx-0x%lx%s)", (unsigned long)((r->lo - addr) >> 10), r->what,
       (unsigned long)r->lo, (unsigned long)r->hi, fr);
    used = hw_len(out);
  }
  if (below < 0 && above < 0 && used < n)
    pf(out + used, n - used, ", none within %lu MB of it", (unsigned long)(HW_NEAR >> 20));
  return 0;
}

#endif
