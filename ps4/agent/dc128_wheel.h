/* DRIVECLUB 1.28 in PS VR2: a racing wheel's forces. The rules alone, for the Mac's tests; dc128_wheel.c has the hooks.
 *
 * The game drives a Logitech wheel through its own logiWheel.prx: five effects it changes once a frame (a constant force,
 * a spring that follows the car, a damper, a wave for kerbs and one for the road). The library makes the wheel's own
 * commands of them and gives those to libScePad's scePadOutputReport. The player chooses (vrset.h WHEELFORCE):
 *   0 the game's own, as strong as he wants them
 *   1 improved: the moment the car's front tyres put on its steering, in place of the spring and the constant force. The
 *     tyres' rules and their numbers are DriveClub Recomp's (OverkillLabs3/driveclub-recomp 68ed163,
 *     src/runtime_logiwheel.inc, GPL-2.0-or-later), worked out there on the same program and its cars
 *   2 off
 * And the way out: a console that refuses the game's packets gets them over USB, from the payload (wheel_usb.c).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "dc128_car.h"
#include "dc128_sites.h"

/* logiWheel's parameters of an effect, as the game fills them; levels are 0..255. Which is which, and that a push above 0
 * goes to the left, is from the packets the game's own library makes of them (tests/ps4/test_dc128_wheel.c). */
struct dc_effect {
  u8 type;
  s32 duration, delay;
  u8 flags;
  s32 a, b, c, d, e, f, g, h;
  u8 tail[4];
} __attribute__((packed));
_Static_assert(sizeof(struct dc_effect) == 0x2e, "logiWheel's effect");
enum {
  DC_FX_CONSTANT = 0, /* a the level: above 0 it turns the wheel to the left; b its direction, 90 degrees */
  DC_FX_WAVE = 2,     /* a the size, b as above, c the period in ms: 82 kerbs, 30 the road */
  DC_FX_SPRING = 7,   /* a where it pulls to (-32768 .. 32767, as the steering), c d the most it pulls, e f how stiff */
  DC_FX_DAMPER = 8,   /* c d the most, e f how stiff */
};
#define DC_KERB_MS 45 /* a wave this slow is the kerbs' */
enum { DC_FORCE_GAME, DC_FORCE_TYRES, DC_FORCE_OFF };

static inline s32 dc_level(float v) {
  v = dc_clamp(v, -255, 255);
  return (s32)(v < 0 ? v - 0.5f : v + 0.5f);
}
static inline float dc_smooth(float lo, float hi, float x) {
  x = dc_clamp((x - lo) / (hi - lo), 0, 1);
  return x * x * (3 - 2 * x);
}

/* ---------------------------------------------------------------- the front tyres on the steering */
#define DC_CASTER 0.35f /* the suspension's trail, of the trail a tyre that grips has by itself */
#define DC_NORM 1.18f   /* so that a 1 g corner takes about 60 % of the wheel's force */
#define DC_SCALE 0.78f  /* the peak where a plain brush tyre has it */
struct dc_tyres {
  u64 us;                   /* the last step, 0: none */
  float stiff, grip;        /* learnt: sideways force per load and slip angle, and the most */
  float weight;             /* half the car's, N */
  float held[2], fast[2];   /* each front tyre's load over half a second, over 0.08 s */
  float axle;               /* both, over 3 s */
  float eased[2];
  u8 has;
  float force;              /* on the steering: -1 .. 1 the wheel's whole force, + to the right */
  float slip, hz;           /* a tyre past its grip: how far (0 .. 1), and how fast that shakes */
  float speed;
  float turns;              /* how fast the front wheels are turned, radians a second */
  struct dc_car last;
  u64 moved;                /* when the car's numbers last changed: they stand still in the pause menu */
};
#define DC_STILL_US 120000u
#ifndef DC_OIL
#define DC_OIL 0.5f /* of the wheel's force for each radian a second of the front wheels (about 14 of the steering wheel's) */
#endif
static inline float dc_hypot(float a, float b) { return dc_sqrt(a * a + b * b); }
static inline float dc_soft(float v) { /* as asked up to 70 %, then bent towards the whole force */
  const float a = dc_abs(v), knee = 0.7f;
  if (a <= knee)
    return v;
  const float e = dc_expneg(-2 * (a - knee) / (1 - knee));
  const float r = knee + (1 - knee) * (1 - e) / (1 + e);
  return v < 0 ? -r : r;
}
static inline int dc_same_car(const struct dc_car *a, const struct dc_car *b) {
  for (int i = 0; i < 4; i++)
    if (a->load[i] != b->load[i] || a->side[i] != b->side[i] || a->angle[i] != b->angle[i])
      return 0;
  return a->rpm == b->rpm && a->speed == b->speed;
}

/* One frame of the car. 0: nobody drives, or the race stands still: no force of ours. */
static inline int dc_tyres_step(struct dc_tyres *t, const struct dc_car *c, float power, u64 now) {
  if (!dc_driving(c, now)) {
    t->us = 0, t->force = t->slip = 0;
    return 0;
  }
  if (!t->us || now - t->us > 300000 || t->last.id != c->id) { /* another car, or a new race: learnt again */
    const struct dc_tyres fresh = {.stiff = 24, .grip = 1.3f, .moved = now};
    *t = fresh;
  } else if (!dc_same_car(&t->last, c)) {
    t->moved = now;
  }
  const float dt = t->us ? dc_clamp((float)(now - t->us) * 1e-6f, 0.001f, 0.1f) : 0.016f;
  if (t->us && dc_finite(c->steer))
    t->turns += (dc_clamp((c->steer - t->last.steer) / dt, -4, 4) - t->turns) * (1 - dc_expneg(-dt / 0.012f));
  t->last = *c, t->us = now, t->speed = c->speed;
  if (now - t->moved > DC_STILL_US) {
    t->force = t->slip = 0;
    return 1;
  }
  const float *load = c->load, *side = c->side, *along = c->along, *ratio = c->ratio, *slip = c->angle;
  for (int i = 0; i < 4; i++)
    if (!dc_finite(load[i] + side[i] + along[i] + ratio[i] + slip[i]) || dc_abs(load[i]) > 1e6f)
      return 1; /* the last force stays */
  /* half the car's weight: what its wheels carry at a low speed, before the air presses on it */
  const float half = (load[0] + load[1] + load[2] + load[3]) / 2;
  if (half > 1000 && half < 50000 && (t->weight <= 0 || c->speed < 20))
    t->weight = t->weight > 0 ? t->weight + (half - t->weight) * 0.02f : half;
  if (t->weight <= 0) {
    t->force = t->slip = 0;
    return 1;
  }
  for (int i = 0; i < 2; i++)
    if (c->speed > 10 && load[i] > 1000) {
      const float a = dc_abs(slip[i]);
      if (a > 0.004f && a < 0.02f && dc_abs(along[i]) < 0.1f * load[i])
        t->stiff += (dc_clamp(dc_abs(side[i]) / load[i] / a, 8, 60) - t->stiff) * 0.002f;
      else if (a > 0.12f || dc_abs(ratio[i]) > 0.1f)
        t->grip += (dc_clamp(dc_hypot(side[i], along[i]) / load[i], 0.6f, 2.5f) - t->grip) * 0.01f;
    }
  const float full = 1.6f * t->grip / t->stiff, slides = 3 * t->grip / t->stiff; /* the grip's end; the whole patch slides */
  const float axle = load[0] + load[1];
  for (int i = 0; i < 2; i++) {
    t->held[i] = t->held[i] > 0 ? t->held[i] + (load[i] - t->held[i]) * (1 - dc_expneg(-dt / 0.5f)) : load[i];
    t->fast[i] = t->fast[i] > 0 ? t->fast[i] + (load[i] - t->fast[i]) * (1 - dc_expneg(-dt / 0.08f)) : load[i];
  }
  t->axle = t->axle > 0 ? t->axle + (axle - t->axle) * (1 - dc_expneg(-dt / 3)) : axle;
  /* braking tilts the steering's axis back: heavier; the throttle makes it lighter */
  const float caster = t->axle > 1000 ? dc_clamp(1 + 0.8f * (axle / t->axle - 1), 0.7f, 1.5f) : 1;
  float tyre[2] = {0, 0};
  for (int i = 0; i < 2; i++) {
    if (load[i] < 50) /* in the air */
      continue;
    /* The tyre's own trail goes as its grip is used up, so the wheel is light before the front lets go; a fifth of it
     * goes as the whole patch begins to slide. Past the limit the game's tyres keep their force and real ones don't. */
    const float used = dc_min(1, dc_hypot(side[i], along[i]) / load[i] / t->grip), u2 = used * used;
    const float over = dc_max(0, dc_abs(slip[i]) - full), fall = 1 - 0.3f * dc_min(1, over / 0.25f);
    const float patch = t->held[i] > 500 ? dc_clamp(load[i] / t->held[i], 0.3f, 2) : 1;
    const float kept = 0.2f * dc_smooth(0.75f, 1, used) * (1 - dc_smooth(full, slides, dc_hypot(slip[i], ratio[i])));
    tyre[i] = side[i] * fall * DC_SCALE * (DC_CASTER * caster + (1 - u2 * u2 + kept) * patch);
  }
  const float scrub = 0.4f * DC_SCALE; /* the road pushes beside the steering's axis: one wheel braking harder pulls */
  tyre[0] -= along[0] * scrub, tyre[1] += along[1] * scrub;
  /* a tyre builds its force up over about 0.4 m of road */
  const float k = 1 - dc_expneg(-dt / dc_clamp(0.4f / dc_max(c->speed, 1), 0.003f, 0.05f));
  for (int i = 0; i < 2; i++)
    tyre[i] = t->eased[i] = t->has ? t->eased[i] + (tyre[i] - t->eased[i]) * k : tyre[i];
  t->has = 1;
  const float rolls = dc_smooth(0.3f, 1.4f, c->speed), whole = t->weight * DC_NORM;
  const float centre = -dc_sin(dc_clamp(c->steer, -1.2f, 1.2f)) * axle * 0.8f * DC_SCALE * dc_smooth(0, 1, c->speed);
  const float torque = ((tyre[0] + tyre[1]) * rolls + centre) / whole * power;
  /* a tyre that strikes a kerb's edge turns the wheel to its side for a moment */
  const float hit = dc_max(0, load[0] - t->fast[0]) - dc_max(0, load[1] - t->fast[1]);
  const float kick = dc_clamp(hit * 1.2f * scrub / whole, -0.5f, 0.5f) * rolls * power;
  /* the power steering helps little around the middle: firm there, the corners as they are */
  /* And the steering's own oil: at low speeds the tyres' force comes late, and a wheel let go of would swing for ever. */
  const float oil = dc_clamp(t->turns * DC_OIL, -0.3f, 0.3f) * power * dc_smooth(0, 1, c->speed);
  t->force = dc_soft(torque * (1 + 0.5f * dc_expneg(-dc_abs(torque) / 0.12f)) + kick - oil);
  t->slip = 0, t->hz = 30;
  for (int i = 0; i < 4; i++) {
    if (load[i] < 50)
      continue;
    const float past = dc_smooth(1, 2.5f, dc_hypot(slip[i], ratio[i]) / 0.12f) * (i < 2 ? dc_smooth(1, 3, c->speed) : 0.6f);
    if (past > t->slip)
      t->slip = past, t->hz = dc_min(50, 20 + 2.5f * dc_max(c->speed, 1) * dc_hypot(dc_sin(dc_clamp(slip[i], -1.5f, 1.5f)), ratio[i]));
  }
  return 1;
}

/* ---------------------------------------------------------------- what the library is given */
/* The game's effect as the player wants it. `t`: the tyres, where they are the force now, else 0. `at`: the wheel, as the
 * steering is told to the game (-32768 .. 32767). */
static inline struct dc_effect dc_effect_for(const struct dc_effect *game, int way, float power, const struct dc_tyres *t, s32 at) {
  struct dc_effect p = *game;
  power = way == DC_FORCE_OFF ? 0 : dc_clamp(power, 0, 2);
  if (way == DC_FORCE_TYRES && t) {
    switch (p.type) {
    case DC_FX_CONSTANT:
      p.a = dc_level(-255 * t->force);
      return p;
    case DC_FX_SPRING:
      p.c = p.d = p.e = p.f = 0;
      return p;
    case DC_FX_DAMPER: { /* the steering's own weight, and the tyres turned on the spot */
      const float still = 1 - dc_smooth(0, 12, t->speed), stands = 1 - dc_smooth(0, 1.4f, t->speed);
      p.e = p.f = dc_level(255 * dc_min(1, (0.1f * (0.35f + 0.65f * still) + 0.17f * stands) * power));
      p.c = p.d = 255;
      return p;
    }
    case DC_FX_WAVE:
      p.a = dc_level((float)p.a * power);
      if (p.c < DC_KERB_MS && t->slip > 0) { /* the road's wave is a sliding tyre's, where that is the stronger */
        const s32 shake = dc_level(255 * 0.08f * t->slip * power);
        if (shake > (p.a < 0 ? -p.a : p.a))
          p.a = shake, p.c = (s32)(1000 / dc_max(20, t->hz) + 0.5f);
      }
      return p;
    }
    return p;
  }
  if (power == 1)
    return p;
  switch (p.type) {
  case DC_FX_CONSTANT:
  case DC_FX_WAVE:
    p.a = dc_level((float)p.a * power);
    break;
  case DC_FX_SPRING: {
    /* stiffer as far as the library goes, then by a middle further away from where the wheel is */
    const s32 most = p.e > p.f ? p.e : p.f;
    const float stiff = most > 0 ? dc_min(power, 255.0f / (float)most) : power, rest = power <= 0 ? 0 : dc_max(1, power / dc_max(stiff, 0.01f));
    p.e = dc_level((float)p.e * stiff), p.f = dc_level((float)p.f * stiff);
    p.c = dc_level((float)p.c * power), p.d = dc_level((float)p.d * power);
    if (rest > 1)
      p.a = (s32)dc_clamp((float)at + (float)(p.a - at) * rest, -32768, 32767);
    break;
  }
  case DC_FX_DAMPER:
    p.c = dc_level((float)p.c * power), p.d = dc_level((float)p.d * power);
    p.e = dc_level((float)p.e * power), p.f = dc_level((float)p.f * power);
    break;
  }
  return p;
}

/* ---------------------------------------------------------------- the way to the wheel */
/* libScePad's answers */
#define DC_PAD_ARGS 0x80920001u
#define DC_PAD_HANDLE 0x80920003u
#define DC_PAD_STATE 0x80920005u
#define DC_PAD_GONE 0x80920007u
#define DC_PAD_BUSY 0x80920105u
#define DC_PAD_NEVER 0x80920101u /* this process may not */
#define DC_REFUSED 4         /* this many in a row of an answer not known: the console won't take them */
#define DC_OUT_GAP_US 7500u  /* the library gives a busy wheel its packet again after 8 ms */

struct dc_route {
  u32 refused;
  u64 last;
  u8 len[DC_REFUSED], packet[DC_REFUSED][DC_OUT_BYTES]; /* the ones refused so far: the wheel needs them too */
};
static inline void dc_out_put(struct dc_out *o, const u8 *packet, u32 len) {
  const u32 put = o->put;
  for (u32 i = 0; i < len; i++)
    o->packet[put % DC_OUT_RING][i] = packet[i];
  o->len[put % DC_OUT_RING] = (u8)len;
  __atomic_store_n(&o->put, put + 1, __ATOMIC_RELEASE);
}
/* Is this the console's own way refusing (and not a wheel pulled out, a busy one, or a wrong call)? */
static inline int dc_refusal(s32 rc) {
  const u32 e = (u32)rc;
  return rc < 0 && e != DC_PAD_ARGS && e != DC_PAD_HANDLE && e != DC_PAD_STATE && e != DC_PAD_GONE && e != DC_PAD_BUSY;
}
/* One packet the console answered with rc (the player has the USB way on: `usb`, and the console wasn't asked). -> what
 * the library is told. */
static inline s32 dc_out_step(struct dc_route *r, struct dc_out *o, s32 rc, int usb, const u8 *packet, u32 len, u64 now) {
  const int fits = len && len <= DC_OUT_BYTES;
  if (!usb) {
    if (rc >= 0) {
      r->refused = 0;
      __atomic_store_n(&o->on, 0, __ATOMIC_RELEASE);
      return rc;
    }
    if (!dc_refusal(rc))
      return rc;
    if (r->refused < DC_REFUSED) { /* the library goes on with the next one */
      for (u32 i = 0; fits && i < len; i++)
        r->packet[r->refused][i] = packet[i];
      r->len[r->refused] = (u8)(fits ? len : 0);
      r->refused++;
      if ((u32)rc == DC_PAD_NEVER) /* the library only sends what has changed: no waiting for more */
        for (; r->refused < DC_REFUSED; r->refused++)
          r->len[r->refused] = 0;
      if (r->refused < DC_REFUSED)
        return rc;
      for (u32 i = 0; i < DC_REFUSED; i++)
        if (r->len[i])
          dc_out_put(o, r->packet[i], r->len[i]);
      r->last = now;
      __atomic_store_n(&o->on, 1, __ATOMIC_RELEASE);
      return 0;
    }
  }
  __atomic_store_n(&o->on, 1, __ATOMIC_RELEASE);
  if (!fits)
    return usb ? 0 : rc;
  if (__atomic_load_n(&o->state, __ATOMIC_ACQUIRE) == DC_OUT_FAILED)
    return usb ? 0 : rc;
  const u32 waiting = o->put - __atomic_load_n(&o->taken, __ATOMIC_ACQUIRE);
  if ((r->last && now - r->last < DC_OUT_GAP_US) || waiting >= DC_OUT_RING / 2)
    return (s32)DC_PAD_BUSY;
  r->last = now;
  dc_out_put(o, packet, len);
  return 0;
}
