/* SPDX-License-Identifier: GPL-3.0-or-later
 * core/heap_where.h and core/vr_start_watch.h over the two reports they were made for.
 * 748 (Shadow Legend VR, 1.4.12): the game's heap report as it printed it, and the buffers its agent.log names (TGOVR's
 * reserve and camera pictures, the display buffers, frame #0's two 3456x1944 textures): the freed address is parsed and
 * placed. 772 (No Heroes Allowed! VR, 1.4.13): its two VR starts on the vblank thread's clock; the old rule (one stall
 * report a run, after 10 s) said nothing about the second start before the system closed the game 9.4 s into it. */
#include "heap_where.h"
#include "vr_start_watch.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { fails++; printf("FAIL %s\n", what); } else printf("ok   %s\n", what); } while (0)

/* a GCN T# as agent.log's "L base 0x... WxH dfmt D nfmt 0 tile T type 9 pitch P" line names it */
static void tsharp(uint32_t t[8], uint64_t base, uint32_t w, uint32_t h, uint32_t dfmt, uint32_t tile, uint32_t pitch) {
  memset(t, 0, 32);
  t[0] = (uint32_t)(base >> 8);
  t[1] = (uint32_t)((base >> 40) & 0xff) | dfmt << 20;
  t[2] = (w - 1) | (h - 1) << 14;
  t[3] = tile << 20 | 9u << 28;
  t[4] = (pitch - 1) << 13;
}

static void texture(struct hw_table *t, const uint32_t ts[8], uint32_t frame, uint32_t layer) {
  uint64_t lo, bytes;
  uint32_t w, h;
  hw_tsharp(ts, &lo, &bytes, &w, &h);
  if (!hw_seen(t, lo, bytes, frame)) {
    char what[HW_WHAT];
    snprintf(what, sizeof what, "the game's layer %u texture L %ux%u", layer, w, h);
    hw_add(t, lo, bytes, frame, what, 0);
  }
}

/* 748 agent.log :320-:333, the "out: " taken off */
static const char *k748[] = {
    "[SceLibc] A heap error is detected.",
    "[SceLibc] -- Mspace Name --",
    "[SceLibc] ALLOC_GFX ( 1)",
    "[SceLibc] -- Address for free (or delete) --",
    "[SceLibc] 0x0000000227768f40",
    "[SceLibc] -- Segments --",
    "[SceLibc] 0x0000000224a00000 - 0x00000002c4a00000 (0x00000000a0000000)",
    "[SceLibc] -- Memory --",
    "[SceLibc] 0x0000000227768e50: 0x0000000000000000 0x0000000000000000",
};

static void heap_748(void) {
  struct hw_heap h;
  memset(&h, 0, sizeof h);
  int got = 0, at = -1;
  EXPECT("a line before the report is no address", !hw_heap_line(&h, "[SceLibc] 0x0000000227768f40", 28));
  for (int i = 0; i < (int)(sizeof k748 / sizeof *k748); i++)
    if (hw_heap_line(&h, k748[i], strlen(k748[i])))
      got++, at = i;
  EXPECT("748: one address, the freed one", got == 1 && at == 4 && h.addr == 0x227768f40ull);
  EXPECT("748: its mspace", !strcmp(h.mspace, "ALLOC_GFX ( 1)"));

  /* the buffers 748's agent.log names before the report */
  static struct hw_table t;
  memset(&t, 0, sizeof t);
  hw_add(&t, 0x210600000ull, 320ull << 20, 0, "TGOVR's reserve, its own buffers", 1);  /* :38 */
  hw_add(&t, 0x223e30000ull, 4ull * 1280 * 800 * 2, 0, "the camera pictures TGOVR draws", 1); /* :205 */
  hw_add(&t, 0x23f880000ull, 1920ull * 1080 * 4, 0, "the game's display buffer 0 (1920x1080)", 1);
  hw_add(&t, 0x240100000ull, 1920ull * 1080 * 4, 0, "the game's display buffer 2 (1920x1080)", 1);
  uint32_t l0[8], l1[8];
  tsharp(l0, 0x400246049100ull, 3456, 1944, 10, 13, 3456); /* :258 */
  tsharp(l1, 0x4002340e0200ull, 3456, 1944, 10, 13, 3456); /* :260 */
  uint64_t lo, bytes;
  uint32_t w, hh;
  hw_tsharp(l0, &lo, &bytes, &w, &hh);
  EXPECT("a T# base is the CPU's address (low 40 bits)", lo == 0x246049100ull && w == 3456 && hh == 1944);
  EXPECT("its bytes: pitch x height x 4", bytes == 3456ull * 1944 * 4);
  for (uint32_t f = 0; f < 23; f++)
    texture(&t, l0, f, 0), texture(&t, l1, f, 1);
  EXPECT("a texture seen each frame is one entry", t.n == 6);

  char out[700];
  int in = hw_say(out, sizeof out, &t, "buffers TGOVR knows of", h.addr, snprintf);
  printf("     748: %s\n", out);
  EXPECT("748: in none of them, and none near", in == 0 && strstr(out, "in none of the 6 buffers") &&
                                                  strstr(out, "none within 16 MB"));
  in = hw_say(out, sizeof out, &t, "buffers TGOVR knows of", 0x2340e0200ull + 0x1000, snprintf);
  printf("     inside: %s\n", out);
  EXPECT("an address in a texture names it and its frames",
         in == 1 && strstr(out, "inside the game's layer 1 texture L 3456x1944 (0x2340e0200-") && strstr(out, "frames 0-22") &&
             strstr(out, "0x1000 into it"));
  in = hw_say(out, sizeof out, &t, "buffers TGOVR knows of", 0x224600000ull + 0x2000, snprintf);
  printf("     past: %s\n", out);
  EXPECT("just past TGOVR's memory: the reserve's end is named", in == 0 && strstr(out, "8 KB past the end of TGOVR's reserve"));

  /* a full table keeps its kept entries and pushes the oldest textures out */
  for (uint32_t i = 0; i < 100; i++) {
    uint32_t x[8];
    tsharp(x, 0x300000000ull + (uint64_t)i * 0x2000000, 1440, 1620, 10, 13, 1440);
    texture(&t, x, 100 + i, 0);
  }
  int kept = 0;
  for (uint32_t i = 0; i < t.n; i++)
    kept += t.r[i].keep && t.r[i].lo == 0x210600000ull;
  EXPECT("a full table: 48 entries, TGOVR's reserve still in", t.n == HW_MAX && kept == 1);
  in = hw_say(out, sizeof out, &t, "buffers TGOVR knows of", 0x300000000ull + 99ull * 0x2000000 + 16, snprintf);
  EXPECT("the newest texture is in", in == 1);
  in = hw_say(out, sizeof out, &t, "buffers TGOVR knows of", 0x300000000ull + 16, snprintf);
  EXPECT("the oldest one went", in == 0);

  /* the other report form ("Error reason"), and lines in between that aren't libc's */
  struct hw_heap h2;
  memset(&h2, 0, sizeof h2);
  const char *v[] = {"[SceLibc] A heap error is detected.", "something else", "[SceLibc] -- Mspace Name --",
                     "[SceLibc] SceLibcInternalHeap (0)", "[SceLibc] -- Error reason --", "[SceLibc] segment out of range",
                     "[SceLibc] -- Address for free (or delete) --", "[SceLibc] 0x00000008001234a0"};
  got = 0;
  for (int i = 0; i < 8; i++)
    got += hw_heap_line(&h2, v[i], strlen(v[i]));
  EXPECT("the reason form: address, mspace and reason", got == 1 && h2.addr == 0x8001234a0ull &&
                                                            !strcmp(h2.mspace, "SceLibcInternalHeap (0)") &&
                                                            !strcmp(h2.reason, "segment out of range"));
}

/* 772's clock in ms from its first frame (12:45:44.047): frames to 0.32 s, ReprojectionStop at 0.484 s, the second
 * start at 18.437 s (12:46:02.484) with one frame, "game gone" at 27.832 s (12:46:11.879). */
static void starts_772(void) {
  const uint64_t ms = 1000, gone = 27832 * ms, second = 18437 * ms;
  struct vsw w = {0, 0};
  int flow_first = 0, stall_first = 0, flow_second = 0, stall_at = -1, old_said = 0, old_second = 0;
  for (uint64_t t = 0; t < gone; t += 8 * ms) { /* the vblank thread's refreshes, more or less */
    uint32_t starts = t < second ? 1 : 2, at_s = 0;
    const uint64_t start = t < second ? 0 : second, last = t < second ? (t < 320 * ms ? t : 320 * ms) : second;
    const int active = t < second ? t < 484 * ms : 1;
    const int a = vsw_tick(&w, starts, start, last, active, 0, t, &at_s);
    if (a == VSW_FLOW)
      *(starts == 1 ? &flow_first : &flow_second) += 1;
    if (a == VSW_STALL) {
      if (starts == 1)
        stall_first++;
      else if (stall_at < 0)
        stall_at = (int)((t - last) / ms);
    }
    /* the old rule: once a run, 10 s after the last frame */
    if (!old_said && t > last && t - last > 10000 * ms)
      old_said = 1, old_second = starts == 2;
  }
  EXPECT("772 before: the one stall report went to the loading gap, none for the second start", old_said && !old_second);
  EXPECT("772: the first start's lines at 2 and 6 s, no stall (its reprojection was stopped)",
         flow_first == 2 && stall_first == 0);
  EXPECT("772: the second start's lines at 2 and 6 s", flow_second == 2);
  EXPECT("772: the second start's stall report 3 s after its last frame, before the game went", stall_at >= 3000 && stall_at < 3100);
  printf("     772: stall report %d ms after the second start's frame, the game gone %lu ms after it\n", stall_at,
         (unsigned long)((gone - second) / ms));
  /* PS VR2 up: nothing from here (vr2.c has its own stall report) */
  struct vsw w2 = {0, 0};
  uint32_t at_s = 0;
  EXPECT("PS VR2 up: silent", vsw_tick(&w2, 1, 0, 1000, 1, 1, 9000000, &at_s) == VSW_NONE);
}

int main(void) {
  heap_748();
  starts_772();
  printf("%s: %d failed\n", fails ? "FAIL" : "ok", fails);
  return fails != 0;
}
