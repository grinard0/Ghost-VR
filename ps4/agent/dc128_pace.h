/* DRIVECLUB 1.28 in PS VR2, the speed guard: rules only, tried on the Mac (tests/ps4/test_dc128.c).
 *
 * At 60 frames a second the game moves its world by a sixtieth of a second a frame: a race that doesn't hold them runs in
 * slow motion, and with two display buffers a frame a little late waits for a whole refresh more. So what this port adds
 * to the console's work goes first, the least seen of it first. What a step saved is measured as it goes, and it comes
 * back when the console has that much to spare. (The sharp upscaling isn't on the list: in strips, strips.h, it takes the
 * GPU less time than the plain one.) First of all goes what the game on a PS4 doesn't do either: there, at 30 frames a
 * second, the views round the car that its paint and glass mirror are drawn 30 times a second, not 60.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "vrset.h"

/* What is given up: how many steps for the GPU in the low byte, for the processor (fewer things drawn) in the next. 0 in
 * every other game. */
__attribute__((weak, visibility("hidden"))) volatile unsigned g_dc_given;
#define DC_GIVEN(gpu, cpu) ((unsigned)(gpu) | (unsigned)(cpu) << 8)
enum { DC_GPU_STEPS = 6, DC_CPU_STEPS = 2 };
#define DC_EYEWAY_PLAIN 3 /* the made eye without its last own picture */

/* what the car mirrors is drawn for every second frame (dc_mirrored_hook) */
static inline int dc_rests(unsigned given) { return (given & 0xff) >= 1; }
/* a setting of the player's as it holds with that much given up */
static inline float dc_given(unsigned given, int id, float set) {
  const unsigned gpu = given & 0xff, cpu = given >> 8 & 0xff, fewer = gpu >= 5 || cpu >= 2 ? 2 : gpu >= 4 || cpu >= 1 ? 1 : 0;
  switch (id) {
  case VRSET_SMOOTH:
  case VRSET_SHARPEN:
  case VRSET_DOUBLE:
    return gpu >= 2 ? 0 : set;
  case VRSET_EYEWAY: /* one made eye, not two; then the plain way */
    return gpu >= 6 ? DC_EYEWAY_PLAIN : gpu >= 3 && set == 1 ? 0 : set;
  case VRSET_FARAWAY: /* as on a TV; then the game's own, which draws the least */
    return fewer >= 2 ? 0 : fewer && set > 1 ? 1 : set;
  }
  return set;
}
/* does the step from a to b change anything, with the player's settings as they are? */
static inline int dc_given_differs(unsigned a, unsigned b, const float *set) {
  static const unsigned char k_id[] = {VRSET_SMOOTH, VRSET_SHARPEN, VRSET_DOUBLE, VRSET_EYEWAY, VRSET_FARAWAY};
  for (unsigned i = 0; i < sizeof k_id; i++)
    if (dc_given(a, k_id[i], set[k_id[i]]) != dc_given(b, k_id[i], set[k_id[i]]))
      return 1;
  return dc_rests(a) != dc_rests(b);
}

#define DC_PACE_US 1000000u      /* it is looked at once a second */
#define DC_PACE_GAP_US 250000u   /* longer without a frame: loading, not a slow race */
#define DC_PACE_WAIT_US 10000000u /* this long with room before a step comes back */
#define DC_PACE_WAIT_MAX_US 160000000u
#define DC_PACE_HEAVY 90         /* % of a frame's time: from here on a frame is late now and then */
#define DC_PACE_FULL 86          /* a step comes back when it leaves the GPU's load under this */
#define DC_PACE_REGRET_US 15000000u /* one that has to go again this soon came back too early: the wait doubles */
struct dc_pace {
  unsigned long from, last; /* the second looked at; the last frame */
  unsigned long room;       /* since when there is room, 0: there isn't */
  unsigned long back;       /* when a step came back last */
  unsigned long gpu_us;
  unsigned frames, timed, slow, wait_us;
  unsigned gpu, cpu;        /* steps given up */
  unsigned load, rate;      /* the last second: % of a frame's time the GPU was at work, frames */
  unsigned held, learn;     /* the load a step was given up at; 1 + the step, until what it saved is known */
  unsigned char cost[DC_GPU_STEPS + 1]; /* % of a frame's time the step up to here saved, 0: not known */
};
/* `n` more frames are done at `now`, the newest one took the GPU gpu_us (0: not known); frame_us: a frame's time.
 * -> 1 when what is given up changed. */
static inline int dc_pace_step(struct dc_pace *p, unsigned long now, unsigned n, unsigned gpu_us, unsigned frame_us, const float *set) {
  if (!p->from || now < p->last || now - p->last > DC_PACE_GAP_US) {
    p->from = p->last = now, p->frames = p->timed = p->slow = 0, p->gpu_us = 0, p->room = 0;
    return 0;
  }
  p->last = now, p->frames += n;
  if (gpu_us)
    p->gpu_us += gpu_us, p->timed++;
  const unsigned long span = now - p->from;
  if (span < DC_PACE_US)
    return 0;
  const unsigned load = p->timed ? (unsigned)(p->gpu_us / p->timed * 100 / frame_us) : 0;
  const int late = (unsigned long)p->frames * frame_us * 100 < span * 97;
  const int heavy = load >= DC_PACE_HEAVY || (late && (load >= 75 || !load)); /* late with a GPU at rest: the processor's */
  p->load = load, p->rate = (unsigned)((p->frames * 1000000ul + span / 2) / span);
  p->from = now, p->frames = p->timed = 0, p->gpu_us = 0;
  if (p->wait_us < DC_PACE_WAIT_US)
    p->wait_us = DC_PACE_WAIT_US;
  if (p->back && now - p->back > 4 * (unsigned long)DC_PACE_REGRET_US)
    p->back = 0, p->wait_us = DC_PACE_WAIT_US;
  if (p->learn && load) { /* the first second without it */
    const unsigned less = p->held > load ? p->held - load : 0;
    p->cost[p->learn - 1] = (unsigned char)(less < 2 ? 2 : less > 40 ? 40 : less), p->learn = 0;
  }
  if (late || heavy) {
    p->room = 0;
    if (++p->slow < (late && load >= DC_PACE_HEAVY ? 1u : 2u)) /* one second with a hitch in it isn't a slow race */
      return 0;
    unsigned *step = heavy ? &p->gpu : &p->cpu;
    const unsigned most = heavy ? DC_GPU_STEPS : DC_CPU_STEPS, was = DC_GIVEN(p->gpu, p->cpu), at = *step;
    while (*step < most && !dc_given_differs(was, DC_GIVEN(p->gpu, p->cpu), set))
      ++*step;
    if (!dc_given_differs(was, DC_GIVEN(p->gpu, p->cpu), set)) { /* nothing of ours is left */
      *step = at;
      return 0;
    }
    p->slow = 0;
    if (p->back && now - p->back < DC_PACE_REGRET_US)
      p->wait_us = p->wait_us * 2 > DC_PACE_WAIT_MAX_US ? DC_PACE_WAIT_MAX_US : p->wait_us * 2;
    p->back = 0;
    if (heavy && load)
      p->held = load, p->learn = 1 + p->gpu;
    return 1;
  }
  p->slow = 0;
  if (!load || !(p->gpu | p->cpu) || load + (p->gpu && p->cost[p->gpu] ? p->cost[p->gpu] : 12u) > DC_PACE_FULL) {
    p->room = 0;
    return 0;
  }
  if (!p->room)
    p->room = now;
  /* (what the processor has left isn't known: its steps come back on trial, six times as seldom) */
  if (now - p->room < (p->gpu ? 1ul : 6ul) * p->wait_us)
    return 0;
  const unsigned was = DC_GIVEN(p->gpu, p->cpu);
  while ((p->gpu | p->cpu) && !dc_given_differs(was, DC_GIVEN(p->gpu, p->cpu), set))
    --*(p->gpu ? &p->gpu : &p->cpu);
  p->room = 0, p->back = now;
  return 1;
}
