/* DRIVECLUB 1.28 in PS VR2: how its picture is set up for the headset. The rules alone, for the Mac's tests; dc128_look.c
 * has the places in the game they come in.
 *  - the exposure by the middle of the view, an idea of DriveClub Recomp's VR (OverkillLabs3/driveclub-recomp 68ed163,
 *    gpu/shim/vr.cpp MeterBox, NoteMeter and FilterExposure, GPL-2.0-or-later); the rule is the PS4 game's own, measured
 *  - the texture filter
 *  - what is drawn far away (the same project's src/probe.c apply_cull_scale found where the game decides that)
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "dc128_cam.h"

static inline float dc_exp2(float x) {
  x = dc_clamp(x, -40, 40);
  int whole = (int)x;
  if ((float)whole > x)
    whole--;
  const float f = (x - (float)whole) * 0.6931472f;
  union {
    int i;
    float f;
  } u = {(whole + 127) << 23};
  return u.f * (1 + f * (1 + f * (0.5f + f * (1.0f / 6 + f * (1.0f / 24 + f * (1.0f / 120 + f * (1.0f / 720)))))));
}

/* ---------------------------------------------------------------- the exposure */
/* The game sets its exposure so that times the mean light of 161 points it is always the same (a plain mean, not one of
 * logarithms). They lie in a round area in the middle of the picture, half its width and 0.4 of its height (12-28, its
 * own counts read in twelve directions of the head: 0.05 stops apart). On a TV that is the road ahead. In the headset's
 * picture, twice as wide and high, it is the windscreen with the dark cabin round it; and a look at the door or down at the
 * wheel makes the game open up by 3 to 5 stops, so the road is white when the player looks up again. So the exposure is set
 * by what a TV would show wherever the head is turned: the same round area ahead of the car. In those directions that stays
 * within half a stop. While it is out of view (some 65 degrees to a side), the last one stays, with one stop to give.
 * (Up to 12-28 it went by the mean logarithm of the whole picture, as DriveClub Recomp's; that isn't what this game
 * measures, and everything was 2.5 stops too dark.)
 * `lum`: log2 of the light in DC_METER_W x DC_METER_H places from the top left, a row of `pitch`; `v` the picture's half
 * extents; `axes` its camera in the world (right, up, forward), `car` the car (left, up, forward). */
#define DC_METER_W 32
#define DC_METER_H 24
/* The copy of the scene that is measured is a quarter of the picture's size, in the middle of a texture that has 16 black
 * ones left and right of it and 57 above and below (12-28, recorded and read back: 480x270 in 512x384). Measured with
 * them, the exposure was 3 stops down, the most there is, in every race. -> the picture's share of the texture, and
 * which of its smaller copies has about two points for each place each way. `t` its T#. */
static inline void dc_meter_part(const u32 *t, u32 wide, u32 high, float *x, float *y, float *level) {
  const u32 tw = (t[2] & 0x3fff) + 1, th = (t[2] >> 14 & 0x3fff) + 1, w = wide / 4, h = high / 4;
  const int fits = w <= tw && h <= th;
  *x = fits ? (float)w / (float)tw : 1, *y = fits ? (float)h / (float)th : 1;
  const u32 a = w / DC_METER_W, b = h / DC_METER_H, least = a < b ? a : b;
  *level = least >= 16 ? 3 : least >= 8 ? 2 : least >= 4 ? 1 : 0;
}
#define DC_TV_TAN 0.5795f /* half the cockpit camera's height on a TV: 60.18 degrees */
#define DC_METER_X 0.5f /* the round area the game measures, as shares of the picture's half width and height */
#define DC_METER_Y 0.4f
static inline float dc_log2(float x) { /* x > 0 */
  union {
    float f;
    int i;
  } u = {x};
  const int e = (u.i >> 23) - 127;
  u.i = (u.i & 0x7fffff) | 127 << 23;
  const float t = (u.f - 1) / (u.f + 1), q = t * t; /* the series of ln((1 + t) / (1 - t)) */
  return (float)e + 2.8853901f * t * (1 + q * (1.0f / 3 + q * (1.0f / 5 + q * (1.0f / 7 + q * (1.0f / 9)))));
}
struct dc_light {
  float here, ahead; /* log2 of the mean light: what the game measures, and what it would on a TV */
  int seen;          /* 0: nothing measured, 1: `here`, 2: both */
};
static inline struct dc_light dc_light_of(const float *lum, int pitch, const struct dc_view *v, const float *axes, const float *car) {
  const float tv_x = DC_METER_X * DC_TV_TAN * 16 / 9, tv_y = DC_METER_Y * DC_TV_TAN;
  const float place = 4 * v->tx * v->ty / (DC_METER_W * DC_METER_H);
  float here = 0, ahead = 0, much = 0, m[3][3];
  int n = 0;
  for (int i = 0; i < 3; i++) /* right, up, forward of the view as the car's right, up, forward */
    for (int k = 0; k < 3; k++)
      m[k][i] = (k ? 1.0f : -1.0f) * dc_dot(axes + i * 3, car + k * 3);
  for (int y = 0; y < DC_METER_H; y++)
    for (int x = 0; x < DC_METER_W; x++) {
      const float l = lum[y * pitch + x];
      if (!(l > -30 && l < 30)) /* (not a number, too) */
        continue;
      const float px = 2 * ((float)x + 0.5f) / DC_METER_W - 1, py = 2 * ((float)y + 0.5f) / DC_METER_H - 1;
      const float ex = px / DC_METER_X, ey = py / DC_METER_Y;
      const float d[3] = {px * v->tx, -py * v->ty, 1};
      const float far = dc_dot(m[2], d), light = dc_exp2(l);
      if (ex * ex + ey * ey <= 1)
        here += light, n++;
      if (far < 0.3f)
        continue;
      const float cx = dc_dot(m[0], d) / far / tv_x, cy = dc_dot(m[1], d) / far / tv_y;
      if (cx * cx + cy * cy > 1)
        continue;
      const float w = place / (far * far * far); /* what this place covers of the TV's picture */
      ahead += light * w, much += w;
    }
  struct dc_light o = {0, 0, 0};
  if (n >= 64) /* of 124 */
    o.here = dc_log2(dc_max(here / (float)n, 1e-9f)), o.seen = 1;
  if (o.seen && much > 0.55f * 3.1415927f * tv_x * tv_y) /* more than half of that area is in view */
    o.ahead = dc_log2(dc_max(ahead / much, 1e-9f)), o.seen = 2;
  return o;
}

/* Two eyes, drawn in turn, see a pillar at different places: what counts is the mean of the last of each. */
struct dc_meter {
  struct dc_light eye[2];
  u64 at[2];       /* when, 0: never */
  float key, want; /* log2: the exposure times the light the game aims at, and what the exposure was to be last */
  u64 used;
};
#define DC_METER_US 1000000u /* older than this: menus, a camera of the game's own */
/* The game's exposure `own` -> the one for the headset, `own` while nothing is measured. Once a frame. What the game aims at
 * is followed slowly: its number and our measure are some frames apart, and the head turns in them. */
static inline float dc_exposure_for(struct dc_meter *m, float own, u64 now) {
  float here = 0, ahead = 0;
  int n = 0, a = 0;
  for (int e = 0; e < 2; e++)
    if (m->at[e] && (now < m->at[e] || now - m->at[e] < DC_METER_US) && m->eye[e].seen) {
      here += m->eye[e].here, n++;
      if (m->eye[e].seen == 2)
        ahead += m->eye[e].ahead, a++;
    }
  if (!n || !(own > 0))
    return own;
  const int first = !m->used || now - m->used > DC_METER_US;
  const float is = dc_log2(own), key = is + here / (float)n;
  m->used = now;
  m->key = first ? key : m->key + (key - m->key) * 0.02f;
  if (a)
    m->want = dc_clamp(m->key - ahead / (float)a, is - 8, is + 1);
  else if (first)
    m->want = is;
  return dc_exp2(a ? m->want : dc_clamp(is, m->want - 1, m->want + 1));
}
/* The game's exposure and the number that goes with it: their product, the brightness it aims at, stays. */
static inline void dc_exposure(float *value, float *other, float k) {
  *value *= k, *other /= k;
}

/* ---------------------------------------------------------------- textures and things far off */
/* How many samples a texture's sampler takes along a steep surface. The game's loader has 2 to 16, 0 and 1 for none; the
 * roads and walls come with none, and only what is filtered between its texels and has smaller copies (its kinds 3
 * and 4) can do with more. */
static inline u32 dc_samples(u32 kind, u32 own, u32 want) { return (kind == 3 || kind == 4) && want >= 2 && want <= 16 && own < want ? want : own; }

/* The game leaves out what is smaller than a share of the picture's height. The headset's picture is higher than a TV's,
 * and the same tree a smaller share of it: gone at less than half the distance. -> what its limits are to be times. `far`
 * the player's setting, 0: the game's own limits. `ty`: half the picture's height as a tangent, 0 on the flat screen. */
struct dc_limits {
  float seen, before; /* what is drawn; what is drawn into the depth before that */
  float shadow;
};
static inline struct dc_limits dc_limits_for(float far, float ty) {
  const float as_tv = ty > DC_TV_TAN ? DC_TV_TAN / ty : 1;
  if (!(far > 0))
    return (struct dc_limits){1, 1, 1};
  return (struct dc_limits){as_tv / far, as_tv, far > 1 ? 1 / far : 1};
}
