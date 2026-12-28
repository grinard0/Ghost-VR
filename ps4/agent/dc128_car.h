/* DRIVECLUB 1.28 in PS VR2: what the car does, in the player's hands. The rules alone, for the Mac's tests; dc128_car.c
 * reads the car and gives these to the controllers.
 *  - the triggers: a gear change, the rev limiter, spinning and locking wheels. The rules and their numbers are
 *    DriveClub Recomp's (OverkillLabs3/driveclub-recomp 68ed163, src/runtime_telemetry.inc, GPL-2.0-or-later)
 *  - the two Sense controllers held as a steering wheel
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "dc128_cam.h"
#include "haptics.h"

/* The player's car, a sample a frame. Wheels in the game's order: right front, left front, right rear, left rear. */
struct dc_car {
  u64 us;                    /* when it was read; 0: no car is driven */
  u64 id;                    /* which car */
  float speed;               /* m/s */
  float rpm, limiter, most;  /* the engine: now, where it cuts out, the scale's end */
  int gear;                  /* 1 and up; -1 reverse; 0 between two */
  float load[4], side[4];    /* newtons: on each wheel, and sideways */
  float along[4];            /* the same along the road: negative it brakes */
  float steer;               /* the front wheels' angle, radians: positive to the right */
  float ratio[4], angle[4];  /* each tyre's slip: along (negative: it locks), and sideways in radians */
};
#define DC_CAR_US 300000u /* older than this: nobody drives */
static inline int dc_driving(const struct dc_car *c, u64 now) { return c->us && (now < c->us || now - c->us < DC_CAR_US); }

/* ---------------------------------------------------------------- the triggers */
#define DC_KICK_US 90000u /* a gear change is felt this long */
struct dc_pulls {
  int gear;
  u64 kick;   /* until then */
  int up;
};
static inline hap_fx dc_fx(u32 mode, int from, int strength, int hz, float power) {
  int s = (int)((float)strength * power + 0.5f);
  s = s < 1 ? 1 : s > 8 ? 8 : s;
  return (hap_fx){mode, {(unsigned char)from, (unsigned char)s, (unsigned char)hz, 0}};
}
/* L2 the brake, R2 the throttle, pulled 0..1. 0: nobody drives, the triggers are as they were. */
static inline int dc_trigger_step(struct dc_pulls *p, const struct dc_car *c, const float pull[2], float power, u64 now, hap_fx out[2]) {
  if (power <= 0 || !dc_driving(c, now)) {
    p->gear = 0, p->kick = 0;
    return 0;
  }
  if (c->gear && p->gear && c->gear != p->gear)
    p->up = c->gear > p->gear && c->gear > 1, p->kick = now + DC_KICK_US;
  if (c->gear)
    p->gear = c->gear;
  const float front = c->ratio[0] < c->ratio[1] ? c->ratio[0] : c->ratio[1];
  const float rear = dc_max(dc_abs(c->ratio[2]), dc_abs(c->ratio[3]));
  const int moving = c->speed > 8, kick = now < p->kick;
  if (kick) /* the shift pushes the trigger back */
    out[1] = dc_fx(HAP_FX_FEEDBACK, 0, 8, 0, power);
  else if (c->limiter > 1000 && c->rpm >= c->limiter * 0.985f && pull[1] > 0.31f)
    out[1] = dc_fx(HAP_FX_VIBRATION, 2, 4, 45, power);
  else if (moving && rear > 0.3f && pull[1] > 0.31f)
    out[1] = dc_fx(HAP_FX_VIBRATION, 2, rear > 0.7f ? 7 : rear > 0.5f ? 5 : 3, 30, power);
  else
    out[1] = dc_fx(HAP_FX_FEEDBACK, 3, 2, 0, power);
  if (kick && !p->up)
    out[0] = dc_fx(HAP_FX_FEEDBACK, 0, 5, 0, power);
  else if (moving && front < -0.3f && pull[0] > 0.31f)
    out[0] = dc_fx(HAP_FX_VIBRATION, 2, 6, 20, power);
  else
    out[0] = dc_fx(HAP_FX_FEEDBACK, 2, 4, 0, power); /* the brake is the firmer pedal */
  return 1;
}

/* ---------------------------------------------------------------- the Sense controllers as a steering wheel */
/* The line from the left hand to the right one, looked at along the wheel's column (its top leans away from the player
 * as a car's does), is how far it is turned. It may go round more than half a turn: each step goes on from the last.
 * Places are the seat's (vr.c): x right, y up, -z ahead, metres. */
#define DC_HOLD_US 400000u   /* a hand the cameras lost: the wheel stays */
#define DC_CENTRE_US 300000u /* then it runs back to the middle */
struct dc_hands {
  int held;
  float angle, last; /* degrees, to the right; as measured last */
  u64 seen, since;
};
static inline float dc_atan2_deg(float y, float x) {
  const float ax = dc_abs(x), ay = dc_abs(y);
  if (ax + ay < 1e-9f)
    return 0;
  float a = ax >= ay ? dc_atan(ay / ax) * DC_DEG : 90 - dc_atan(ax / ay) * DC_DEG;
  a = x < 0 ? 180 - a : a;
  return y < 0 ? -a : a;
}
/* 1: *out is the steering, -1 (left) .. 1. lock: the degrees of a full turn of the front wheels. */
static inline int dc_hands_step(struct dc_hands *h, u64 now, int seen, const float l[3], const float r[3], float lock, float *out) {
  if (seen) {
    const float dx = r[0] - l[0], dy = r[1] - l[1], dz = r[2] - l[2];
    const float wide = dx * dx + dy * dy + dz * dz;
    const float up = dy * 0.9063078f - dz * 0.4226183f; /* 25 degrees */
    if (wide > 0.10f * 0.10f && wide < 0.9f * 0.9f && dx * dx + up * up > 0.08f * 0.08f) {
      const float a = -dc_atan2_deg(up, dx);
      if (!h->held) {
        h->angle = a, h->held = 1, h->since = now;
      } else {
        float by = a - h->last;
        by += by > 180 ? -360 : by < -180 ? 360 : 0;
        h->angle += by;
        h->angle = h->angle > 540 ? 540 : h->angle < -540 ? -540 : h->angle;
      }
      h->last = a, h->seen = now;
    }
  }
  if (!h->held)
    return 0;
  float v = h->angle / (lock > 10 ? lock : 10);
  v = v > 1 ? 1 : v < -1 ? -1 : v;
  if (now > h->seen + DC_HOLD_US) {
    const u64 late = now - h->seen - DC_HOLD_US;
    if (late >= DC_CENTRE_US) {
      h->held = 0;
      return 0;
    }
    v *= 1 - (float)late / (float)DC_CENTRE_US;
  }
  if (now < h->since + 250000) /* taken in hand: no jerk */
    v *= (float)(now - h->since) / 250000;
  *out = v;
  return 1;
}
/* that on a stick (0..255), past the few steps a stick's middle swallows */
static inline u8 dc_stick_of(float v) {
  const float a = dc_abs(v);
  const int by = a < 0.004f ? 0 : (int)(3 + 124 * (a > 1 ? 1 : a) + 0.5f);
  return (u8)(v < 0 ? 128 - by : 128 + by);
}
