/* What TGOVR knows of at the address a game's libc refuses to free (core/heap_where.h has the why: Shadow Legend VR
 * 748's "[SceLibc] A heap error is detected" in ALLOC_GFX, 0.38 s after its first VR frame).
 *
 * The buffers come from the frames (hmd.c: every layer's textures), the display buffers the game registers (system.c),
 * the frame labels hmd.c zeroes, and as the report comes, TGOVR's own memory (vr2.c's reserve, camera.c's pictures). exitlog.c hands every
 * line the game prints to heap_where_line; when the freed address comes, two lines go to the log:
 *   heap: the game's libc refused to free 0x... (mspace ALLOC_GFX ( 1)): inside ... / in none of the N buffers ...
 *   heap: then: frame N of the run, M since VR start K (X ms before), PS VR2 started / not started yet; labels: ...
 * The libc prints it from the game's thread just before it stops itself, so the lines are written right there.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "heap_where.h"

static struct hw_table g_bufs, g_labels;
static struct hw_heap g_heap;
static volatile u32 g_hw_lock;

static void hw_lock(void) {
  while (__atomic_exchange_n(&g_hw_lock, 1, __ATOMIC_ACQUIRE))
    ;
}
static void hw_unlock(void) { __atomic_store_n(&g_hw_lock, 0, __ATOMIC_RELEASE); }

void heap_where_note(u64 lo, u64 bytes, u32 frame, const char *what, int keep) {
  hw_lock();
  hw_add(&g_bufs, lo, bytes, frame, what, keep);
  hw_unlock();
}

/* A frame's texture: its name is only made the first time it is seen */
void heap_where_texture(const u32 *t, u32 frame, u32 layer, int eye) {
  u64 lo, bytes;
  u32 w, h;
  hw_tsharp(t, &lo, &bytes, &w, &h);
  hw_lock();
  if (!hw_seen(&g_bufs, lo, bytes, frame)) {
    char what[HW_WHAT];
    agent_snprintf(what, sizeof what, "the game's layer %u texture %s %ux%u", layer, eye ? "R" : "L", w, h);
    hw_add(&g_bufs, lo, bytes, frame, what, 0);
  }
  hw_unlock();
}

void heap_where_label(const void *label, u32 frame) {
  hw_lock();
  hw_add(&g_labels, (u64)label, 8, frame, "a frame label TGOVR zeroed", 0);
  hw_unlock();
}

void heap_where_line(const char *p, u64 n) {
  if (!hw_heap_line(&g_heap, p, n))
    return;
  static char out[700];
  u64 size, given, at_res = vr2_reserve_range(&size, &given), cam_bytes, cam = camera_pictures(&cam_bytes);
  hw_lock();
  hw_add(&g_bufs, at_res, size, 0, "TGOVR's reserve, its own buffers", 1);
  if (at_res && given)
    hw_add(&g_bufs, at_res - given, given, 0, "the part of TGOVR's reserve given back to the game", 1);
  hw_add(&g_bufs, cam, cam_bytes, 0, "the camera pictures TGOVR draws", 1);
  hw_say(out, sizeof out, &g_bufs, "buffers TGOVR knows of", g_heap.addr, agent_snprintf);
  hw_unlock();
  LOG("heap: the game's libc refused to free 0x%lx (mspace %s): %s", (unsigned long)g_heap.addr,
      g_heap.mspace[0] ? g_heap.mspace : "not named", out);
  u32 starts, at;
  u64 start_us;
  hmd_vr_start_info(&starts, &start_us, &at);
  const u32 frames = g_vr.frames_in;
  char lab[300];
  hw_lock();
  hw_say(lab, sizeof lab, &g_labels, "frame labels TGOVR zeroed lately", g_heap.addr, agent_snprintf);
  hw_unlock();
  if (starts)
    LOG("heap: then: frame %u of the run, %u since VR start %u (%lu ms before), PS VR2 %s; labels: %s", frames,
        frames - at, starts, (unsigned long)((now_us() - start_us) / 1000),
        g_vr.vr2_started == VR2_BUILD ? "started" : "not started yet (no composing, no mirror)",
        g_labels.n ? lab : "none zeroed yet");
  else
    LOG("heap: then: no VR frame yet (%u handed)", frames);
}
