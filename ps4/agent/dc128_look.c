/* DRIVECLUB 1.28 in PS VR2: how its picture is set up for the headset (dc128_look.h), where the game does it.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "dc128.h"
#include "dc128_look.h"

/* ---------------------------------------------------------------- the exposure */
static volatile u32 g_meter_lock;
static struct dc_meter g_meter;
static struct { /* for the log */
  volatile float was, now, stops;
  volatile u32 calls, samplers, sharper, views, mirrored, rested;
} g_seen;

/* a frame's measure (dc128_gpu.c, once the GPU is done with it) */
void dc_metered(const float *lum, int pitch, const struct dc_view *v, const float *axes, const float *car, int eye, u64 now) {
  const struct dc_light l = dc_light_of(lum, pitch, v, axes, car);
  dc_lock(&g_meter_lock);
  for (int e = 0; e < 2; e++)
    if (eye < 0 || eye == e)
      g_meter.eye[e] = l, g_meter.at[e] = now;
  dc_unlock(&g_meter_lock);
}

/* Once a frame, in the game's exposure: r13 the object, the exposure it wants now at +0x6c (what it moves towards), the
 * number that goes with it at -0x58 of its frame. */
void dc_exposure_hook(struct dc_regs *r) {
  float *value = (float *)(r->r13 + 0x6c), *other = (float *)(r->rbp - 0x58);
  const float set = setting(VRSET_EXPOSURE);
  const u64 now = now_us();
  if (set > 4 || !dc_in_car(now) || !(*value > 0))
    return;
  dc_lock(&g_meter_lock);
  const float k = dc_exposure_for(&g_meter, *value, now) / *value;
  dc_unlock(&g_meter_lock);
  g_seen.was = *value;
  dc_exposure(value, other, k * dc_exp2(set));
  g_seen.now = *value, g_seen.stops = dc_log2(k), g_seen.calls++;
}

/* ---------------------------------------------------------------- textures, things far off */
/* a texture's sampler as a track or a car is loaded: r13 its filter's kind, rbx how many samples it has */
void dc_sampler_hook(struct dc_regs *r) {
  const u32 own = (u32)r->rbx & 0xff, n = dc_samples((u32)r->r13 & 0xff, own, (u32)setting(VRSET_SURFACES));
  g_seen.samplers++, g_seen.sharper += n != own;
  if (own <= 16)
    r->rbx = n;
}

/* a view's limits, just set: rbx they are in, r15 it is a shadow's */
void dc_limits_hook(struct dc_regs *r) {
  float *limit = (float *)(r->rbx + 0xc);
  struct dc_view v = {0, 0};
  if (dc_in_car(now_us()) && g_dc.record != DC_LOOK)
    dc_view_of(&v);
  const struct dc_limits k = dc_limits_for(setting_now(VRSET_FARAWAY), v.ty);
  g_seen.views++;
  if (r->r15 & 0xff)
    limit[0] *= k.shadow;
  else
    limit[0] *= k.seen, limit[1] *= k.before;
}

/* The six views round the car its paint and glass mirror, a thousand things drawn, about to be asked for: with the speed
 * guard they are drawn for every second frame, 30 times a second as in the game on a PS4, and stay as they are for the
 * one between. The game's own word for "nothing to draw" does it, so all that goes with them (their shadows, their
 * blur) is left out too. */
void dc_mirrored_hook(struct dc_regs *r) {
  volatile u32 *step = (volatile u32 *)(r->rdi + DC_MIRRORED_STEP);
  const int rest = dc_rests(g_dc_given) && g_dc.fps60 && *step && dc_in_car(now_us());
  *step = !rest, r->rax = (u64)rest;
  g_seen.mirrored++, g_seen.rested += (u32)rest;
}

void dc_look_log(void) { /* every 10 s, with the frames' line */
  if (g_seen.calls)
    LOG("dc128:       exposure %d in 1000 (the game's %d, by the road ahead %d hundredths of a stop off); %u textures' filters so far, %u made "
        "sharper; %u views' limits", (int)(g_seen.now * 1000), (int)(g_seen.was * 1000), (int)(g_seen.stops * 100), g_seen.samplers, g_seen.sharper,
        g_seen.views);
  if (g_seen.rested)
    LOG("dc128:       what the car mirrors: drawn for %u frames, left as it was for %u", g_seen.mirrored - g_seen.rested, g_seen.rested);
  g_seen.calls = g_seen.views = g_seen.mirrored = g_seen.rested = 0;
}
