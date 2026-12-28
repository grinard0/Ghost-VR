/* DRIVECLUB 1.28's cameras in VR: the maths of dc128.c, without the game or the console (tests/ps4/test_dc128.c runs
 * the same code on the Mac).
 *
 * Ported from DriveClub Recomp (OverkillLabs3/driveclub-recomp 68ed163, GPL-2.0-or-later): gpu/shim/vr.cpp (the head
 * camera, the vehicle cameras, the culling planes, which frame was drawn from which camera) and
 * src/runtime_horizon_lock.inc (lock to horizon).
 *
 * Axes. The headset: x right, y up, z back, metres. The game's head camera and the car body: rows of four floats, the
 * x, y and z axes and the position; x left, y up, z forward; world up is +y. The scene's camera (Scene::SetCamera,
 * Camera::Set) has its rows right, up and back.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function" /* each file uses its part of this */
#pragma clang diagnostic ignored "-Wunneeded-internal-declaration"

#define DC_PI 3.14159265f
#define DC_DEG (180.0f / DC_PI)

/* ---- small maths (the agent has no libm) ---- */
static inline float dc_sqrt(float x) {
#ifdef __x86_64__
  float r;
  __asm__("sqrtss %1, %0" : "=x"(r) : "x"(x));
  return r;
#else
  return __builtin_sqrtf(x);
#endif
}
static inline float dc_abs(float x) { return x < 0 ? -x : x; }
static inline float dc_min(float a, float b) { return a < b ? a : b; }
static inline float dc_max(float a, float b) { return a > b ? a : b; }
static inline float dc_clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int dc_finite(float x) { return x - x == 0; }
static float dc_atan(float x) { /* to 2e-5 */
  int neg = x < 0;
  if (neg)
    x = -x;
  int inv = x > 1;
  if (inv)
    x = 1 / x;
  float x2 = x * x;
  float r = x * (0.99997726f + x2 * (-0.33262347f + x2 * (0.19354346f + x2 * (-0.11643287f + x2 * (0.05265332f + x2 * -0.01172120f)))));
  if (inv)
    r = 0.5f * DC_PI - r;
  return neg ? -r : r;
}
static float dc_atan2(float y, float x) {
  if (x > 0)
    return dc_atan(y / x);
  if (x < 0)
    return dc_atan(y / x) + (y >= 0 ? DC_PI : -DC_PI);
  return y > 0 ? 0.5f * DC_PI : y < 0 ? -0.5f * DC_PI : 0;
}
static float dc_asin(float s) {
  s = dc_clamp(s, -1, 1);
  return dc_atan2(s, dc_sqrt(1 - s * s));
}
/* An angle to -pi..pi */
static float dc_wrap(float a) {
  while (a > DC_PI)
    a -= 2 * DC_PI;
  while (a < -DC_PI)
    a += 2 * DC_PI;
  return a;
}
static float dc_sin(float x) {
  x = dc_wrap(x);
  if (x > 0.5f * DC_PI)
    x = DC_PI - x;
  if (x < -0.5f * DC_PI)
    x = -DC_PI - x;
  float x2 = x * x;
  return x * (1 + x2 * (-1.0f / 6 + x2 * (1.0f / 120 + x2 * (-1.0f / 5040 + x2 * (1.0f / 362880)))));
}
static float dc_cos(float x) { return dc_sin(dc_wrap(x + 0.5f * DC_PI)); }
static float dc_tan(float x) { return dc_sin(x) / dc_cos(x); }
/* e^x for x <= 0 (filters' steps): 1/(e^(-x/16))^16 by the series */
static float dc_expneg(float x) {
  if (x < -20)
    return 0;
  float t = -x / 16, e = 1 + t * (1 + t * (0.5f + t * (1.0f / 6 + t * (1.0f / 24))));
  e *= e, e *= e, e *= e, e *= e;
  return 1 / e;
}

struct dc_quat {
  float x, y, z, w;
};
static struct dc_quat dc_qmul(struct dc_quat a, struct dc_quat b) {
  return (struct dc_quat){a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                          a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
static void dc_qrot(struct dc_quat q, const float v[3], float o[3]) {
  float tx = 2 * (q.y * v[2] - q.z * v[1]), ty = 2 * (q.z * v[0] - q.x * v[2]), tz = 2 * (q.x * v[1] - q.y * v[0]);
  float r[3] = {v[0] + q.w * tx + (q.y * tz - q.z * ty), v[1] + q.w * ty + (q.z * tx - q.x * tz), v[2] + q.w * tz + (q.x * ty - q.y * tx)};
  o[0] = r[0], o[1] = r[1], o[2] = r[2];
}
static struct dc_quat dc_qunit(struct dc_quat q) {
  float n = dc_sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  if (!(n > 1e-6f))
    return (struct dc_quat){0, 0, 0, 1};
  return (struct dc_quat){q.x / n, q.y / n, q.z / n, q.w / n};
}
/* the turn between two poses, radians */
static float dc_qangle(struct dc_quat a, struct dc_quat b) {
  float d = dc_abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
  /* from the chord, exact for small turns where acos isn't */
  float s = dc_sqrt(dc_max(0, 1 - dc_min(d, 1) * dc_min(d, 1)));
  if (d > 0.999f) { /* 1 - d*d has lost its digits: the vector part of conj(a) * b instead */
    struct dc_quat c = dc_qmul((struct dc_quat){-a.x, -a.y, -a.z, a.w}, b);
    s = dc_sqrt(c.x * c.x + c.y * c.y + c.z * c.z);
  }
  return 2 * dc_atan2(s, d);
}
static struct dc_quat dc_nlerp(struct dc_quat a, struct dc_quat b, float t) {
  float s = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0 ? -1.0f : 1.0f;
  return dc_qunit((struct dc_quat){a.x + (s * b.x - a.x) * t, a.y + (s * b.y - a.y) * t, a.z + (s * b.z - a.z) * t, a.w + (s * b.w - a.w) * t});
}
static float dc_dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static int dc_unit(float *v) {
  float n = dc_sqrt(dc_dot(v, v));
  if (!(n > 1e-6f))
    return 0;
  v[0] /= n, v[1] /= n, v[2] /= n;
  return 1;
}

/* ---- the head, steadied ----
 * A "1 euro" filter (Casiez et al.): its cut-off frequency rises with the speed, so a head holding still is smoothed
 * hard and a turning one passes almost as it is. amount 0: none. */
struct dc_steady {
  int init;
  u64 t;
  struct dc_quat q;
  float p[3], turn, move; /* degrees/s, cm/s, smoothed */
};
static float dc_alpha(float hz, float dt) { return 1 / (1 + 1 / (2 * DC_PI * hz * dt)); }
static void dc_steady_step(struct dc_steady *f, u64 now, const float pos[3], const float rot[4], float amount, float out_p[3], struct dc_quat *out_q) {
  struct dc_quat raw = {rot[0], rot[1], rot[2], rot[3]};
  if (!(amount > 0) || !f->init || now - f->t > 200000 || now < f->t) {
    f->init = 1, f->t = now, f->q = raw, f->turn = f->move = 0;
    memcpy(f->p, pos, 12);
  } else if (now != f->t) {
    float dt = dc_max(0.001f, (float)(now - f->t) * 1e-6f);
    f->t = now;
    float d[3] = {pos[0] - f->p[0], pos[1] - f->p[1], pos[2] - f->p[2]};
    float turn = dc_qangle(f->q, raw) * DC_DEG / dt, move = dc_sqrt(dc_dot(d, d)) * 100 / dt, a = dc_alpha(2, dt);
    f->turn += (turn - f->turn) * a, f->move += (move - f->move) * a;
    float hz = 0.5f / amount;
    f->q = dc_nlerp(f->q, raw, dc_alpha(hz + 0.05f * f->turn, dt));
    float m = dc_alpha(hz + 0.1f * f->move, dt);
    for (int k = 0; k < 3; k++)
      f->p[k] += d[k] * m;
  }
  memcpy(out_p, f->p, 12);
  *out_q = f->q;
}

/* ---- the head ----
 * The head's pose as games get it (vr.c vr_get_pose): counted from the seat, which is at DC_SEAT_Z, up as the world's. */
#define DC_SEAT_Z 1.5f
static void dc_from_seat(const struct pose *h, struct dc_quat *q, float d[3]) {
  *q = (struct dc_quat){h->rot[0], h->rot[1], h->rot[2], h->rot[3]};
  d[0] = h->pos[0], d[1] = h->pos[1], d[2] = h->pos[2] - DC_SEAT_Z;
}
/* where a turn takes each axis, as rows */
static void dc_rows(struct dc_quat q, float r[3][3]) {
  for (int i = 0; i < 3; i++) {
    float e[3] = {i == 0, i == 1, i == 2};
    dc_qrot(q, e, r[i]);
  }
}
/* the headset's axes to the car's (x left, z forward): half a turn about y */
static struct dc_quat dc_to_car(struct dc_quat q) { return (struct dc_quat){-q.x, q.y, -q.z, q.w}; }

/* ---- lock to horizon ----
 * A driver's head steadies the view: it follows the car's slow pitch and roll (hills, crests, banking) and takes out
 * the quick ones (bumps, the dive under braking, the body rocking), all but a little of them. */
#define DC_FOLLOW_PITCH_S 0.8f
#define DC_FOLLOW_ROLL_S 1.2f
#define DC_FOLLOW_JOLT 0.15f
struct dc_level {
  u64 t;
  float pitch, roll;
};
/* x = hand * (y cross z) for these rows: +1 or -1 */
static float dc_hand(float r[3][3]) {
  return (r[1][1] * r[2][2] - r[1][2] * r[2][1]) * r[0][0] + (r[1][2] * r[2][0] - r[1][0] * r[2][2]) * r[0][1] +
                     (r[1][0] * r[2][1] - r[1][1] * r[2][0]) * r[0][2] < 0 ? -1.0f : 1.0f;
}
/* Rows for forward f (unit) with tilt `roll` about it (0: up as near the world's as it can be). */
static void dc_level_rows(const float f[3], float roll, float hand, float out[3][3]) {
  float u0[3] = {-f[1] * f[0], 1 - f[1] * f[1], -f[1] * f[2]};
  dc_unit(u0);
  float l0[3] = {hand * (u0[1] * f[2] - u0[2] * f[1]), hand * (u0[2] * f[0] - u0[0] * f[2]), hand * (u0[0] * f[1] - u0[1] * f[0])};
  float c = dc_cos(roll), s = dc_sin(roll), up[3];
  for (int k = 0; k < 3; k++)
    up[k] = c * u0[k] + s * l0[k], out[2][k] = f[k], out[1][k] = up[k];
  out[0][0] = hand * (up[1] * f[2] - up[2] * f[1]);
  out[0][1] = hand * (up[2] * f[0] - up[0] * f[2]);
  out[0][2] = hand * (up[0] * f[1] - up[1] * f[0]);
}
/* `car` (rows of four) levelled as the head follows it, into `out`; 0: the car points straight up or down, no change */
static int dc_level_car(struct dc_level *st, u64 now, const float *car, float out[3][3]) {
  float row[3][3];
  for (int i = 0; i < 3; i++) {
    memcpy(row[i], car + i * 4, 12);
    if (!dc_unit(row[i]))
      return 0;
  }
  const float *f = row[2];
  if (f[0] * f[0] + f[2] * f[2] < 0.01f || dc_abs(f[1]) > 0.95f)
    return 0;
  float hand = dc_hand(row), flat[3][3];
  dc_level_rows(f, 0, hand, flat);
  float pitch = dc_asin(f[1]), roll = dc_atan2(dc_dot(row[1], flat[0]), dc_dot(row[1], flat[1]));
  float dt = st->t && now >= st->t ? (float)(now - st->t) * 1e-6f : 10;
  st->t = now;
  if (dt > 2) {
    st->pitch = pitch, st->roll = roll; /* the first call, or after a pause */
  } else {
    dt = dc_min(dt, 0.1f); /* a stutter: on from where it was, not a jump */
    st->pitch += (pitch - st->pitch) * (1 - dc_expneg(-dt / DC_FOLLOW_PITCH_S));
    st->roll = dc_wrap(st->roll + dc_wrap(roll - st->roll) * (1 - dc_expneg(-dt / DC_FOLLOW_ROLL_S)));
    pitch = st->pitch + (pitch - st->pitch) * DC_FOLLOW_JOLT;
    roll = dc_wrap(st->roll + dc_wrap(roll - st->roll) * DC_FOLLOW_JOLT);
  }
  float flatlen = dc_sqrt(f[0] * f[0] + f[2] * f[2]), cp = dc_cos(pitch);
  float fw[3] = {f[0] / flatlen * cp, dc_sin(pitch), f[2] / flatlen * cp};
  dc_level_rows(fw, roll, hand, out);
  return 1;
}

/* ---- each driver's head camera ----
 * The game updates one for every car near by: each keeps its own seat, its own eye and its own horizon. */
struct dc_state {
  const float *camera;
  u64 last, seat_t;
  float seat[3]; /* the game's head point in the car's axes, averaged over 2 s */
  int next_eye;
  struct dc_level level;
};
#define DC_STATES 64
static struct dc_state *dc_state_of(struct dc_state *s, const float *camera) {
  struct dc_state *oldest = s;
  for (int i = 0; i < DC_STATES; i++) {
    if (s[i].camera == camera)
      return &s[i];
    if (s[i].last < oldest->last)
      oldest = &s[i];
  }
  memset(oldest, 0, sizeof *oldest);
  oldest->camera = camera;
  return oldest;
}

/* What a camera was set to: a frame drawn from it is found again by it (dc_match). */
struct dc_call {
  u64 t;
  struct pose head;    /* the head it was set from (vr_get_pose) */
  float pos[3];        /* the camera's position in the world */
  float axes[9];       /* its rows: left, up, forward */
  float car[9];        /* the frame the head turns in, the same rows */
  float body[12];      /* what the player sits in: the car's rows as they are, and its place (what is fixed to it) */
  s32 eye;             /* 0 left, 1 right, -1 between them */
  const float *camera; /* the driver's head camera it was, 0: another view of the car */
};
#define DC_CALLS 128 /* a frame has one for every car near by, and three frames can be on their way */

struct dc_want { /* the player's settings and the headset for one update */
  float seat[3];     /* metres left, up, forward of the game's own head point */
  float ipd;         /* metres; 0: the camera stays between the eyes */
  int horizon;       /* the cockpit's horizon levelled */
};
/* The driver's head camera `cam` (the object; the world matrix the scene is drawn from is at +0x270, the car body's at
 * +0x2d0) put where the player's head is: fixed to the car body at the game's head point averaged over 2 s (the game's
 * head sways on springs and lags the car's turns, which the player's doesn't), then the head's turn and movement from
 * the seat, then the eye's side. */
static void dc_drive_head(struct dc_state *st, u64 now, float *cam, struct dc_quat q, const float d[3], const struct dc_want *w, struct dc_call *call) {
  float *m = cam + 0x270 / 4;
  const float *car = cam + 0x2d0 / 4;
  float off[3], rest[3][3], lev[3][3], r[3][3];
  for (int i = 0; i < 3; i++)
    off[i] = (m[12] - car[12]) * car[i * 4] + (m[13] - car[13]) * car[i * 4 + 1] + (m[14] - car[14]) * car[i * 4 + 2];
  if (!st->seat_t || now - st->seat_t > 1000000) {
    memcpy(st->seat, off, 12);
  } else {
    float dt = (float)(now - st->seat_t) * 1e-6f;
    for (int i = 0; i < 3; i++)
      st->seat[i] += (off[i] - st->seat[i]) * dt / (2 + dt);
  }
  st->seat_t = st->last = now;
  for (int i = 0; i < 3; i++)
    memcpy(rest[i], car + i * 4, 12);
  float at[3];
  for (int k = 0; k < 3; k++)
    at[k] = car[12 + k] + (st->seat[0] + w->seat[0]) * car[k] + (st->seat[1] + w->seat[1]) * car[4 + k] + (st->seat[2] + w->seat[2]) * car[8 + k];
  if (w->horizon && dc_level_car(&st->level, now, car, lev))
    memcpy(rest, lev, sizeof rest);
  dc_rows(dc_to_car(q), r);
  float de[3] = {-d[0], d[1], -d[2]};
  for (int i = 0; i < 3; i++)
    for (int k = 0; k < 3; k++)
      m[i * 4 + k] = r[i][0] * rest[0][k] + r[i][1] * rest[1][k] + r[i][2] * rest[2][k];
  for (int k = 0; k < 3; k++)
    m[12 + k] = at[k] + de[0] * rest[0][k] + de[1] * rest[1][k] + de[2] * rest[2][k];
  call->eye = -1;
  if (w->ipd > 0) { /* this frame's eye: the x row points left, the left eye is on its + side */
    call->eye = st->next_eye;
    st->next_eye ^= 1;
    float side = call->eye == 0 ? 0.5f * w->ipd : -0.5f * w->ipd;
    for (int k = 0; k < 3; k++)
      m[12 + k] += side * m[k];
  }
  call->t = now, call->camera = cam;
  memcpy(call->pos, m + 12, 12);
  for (int i = 0; i < 3; i++)
    memcpy(call->axes + i * 3, m + i * 4, 12), memcpy(call->car + i * 3, rest[i], 12), memcpy(call->body + i * 3, car + i * 4, 12);
  memcpy(call->body + 9, car + 12, 12);
}

/* The bonnet, bumper, dash and chase cameras: the scene's camera world matrix `w` (rows right, up, back) turned and
 * moved by the head, `eye` (0, 1; -1 between) to its side. */
static void dc_vehicle_view(float *w, struct dc_quat q, const float d[3], const struct dc_want *want, int eye, u64 now, struct dc_call *call) {
  float from[16], r[3][3];
  memcpy(from, w, sizeof from);
  dc_rows(q, r);
  for (int i = 0; i < 3; i++)
    for (int k = 0; k < 3; k++)
      w[i * 4 + k] = r[i][0] * from[k] + r[i][1] * from[4 + k] + r[i][2] * from[8 + k];
  for (int k = 0; k < 3; k++)
    w[12 + k] = from[12 + k] + (d[0] - want->seat[0]) * from[k] + (d[1] + want->seat[1]) * from[4 + k] + (d[2] - want->seat[2]) * from[8 + k];
  if (eye >= 0 && want->ipd > 0) { /* this x row points right: the left eye is on its - side */
    float side = eye == 0 ? -0.5f * want->ipd : 0.5f * want->ipd;
    for (int k = 0; k < 3; k++)
      w[12 + k] += side * w[k];
  }
  call->t = now, call->eye = eye, call->camera = 0;
  memcpy(call->pos, w + 12, 12);
  for (int k = 0; k < 3; k++) {
    call->axes[k] = -w[k], call->axes[3 + k] = w[4 + k], call->axes[6 + k] = -w[8 + k];
    call->car[k] = -from[k], call->car[3 + k] = from[4 + k], call->car[6 + k] = -from[8 + k];
  }
  memcpy(call->body, call->car, 36), memcpy(call->body + 9, from + 12, 12);
}

/* ---- the field of view ----
 * Each eye is drawn symmetric, as wide on both sides as its wider one: the game's shaders take the projection's centre
 * for the picture's (upstream lost the power lines in one eye with a lopsided one). */
struct dc_view {
  float tx, ty; /* half the picture's extent, as tangents */
};
/* the camera block's projection at p (row vectors), the game's own sub-pixel shift (p[8], p[9]) kept */
static void dc_set_projection(float *p, const struct dc_view *v) { p[0] = 1 / v->tx, p[5] = 1 / v->ty; }

/* The player's view, not a mirror, a reflection's face or a menu's camera: perspective, in the game's own shape, at the
 * angle VR asked for or wider (the buggy's boost widens it). */
static int dc_player_view(const float *p, float aspect, float asked_vfov) {
  if (p[11] != -1.0f || !(p[0] > 0) || !(p[5] > 0) || !(aspect > 0.5f && aspect < 4))
    return 0;
  float ratio = p[5] / p[0] / aspect, vfov = 2 * dc_atan(1 / p[5]) * DC_DEG;
  return ratio >= 0.96f && ratio <= 1.045f && (asked_vfov <= 0 || (vfov > asked_vfov - 3 && vfov < asked_vfov + 60));
}
/* one of the player's by its shape alone (a mirror is narrower); which one its place tells */
static int dc_main_shape(const float *p, float aspect) { return dc_player_view(p, aspect, 0) && p[0] > 0.01f && p[0] < 2.0f; }

/* ---- what the game leaves out ----
 * Camera::Set's block: the projection, then at +0x60 six planes in the view's space with their normals outwards: near,
 * left, right, bottom, top, far. The game leaves out what is outside them. `r`: the head's turn on a vehicle camera
 * (the planes are made before the scene hook turns it); identity rows for the driver's head camera, which has it. */
#define DC_CULL_MARGIN 0.13f /* the eyes' offsets, and the head turning until the frame is shown */
static void dc_plane(float r[3][3], float nx, float ny, float nz, float d, float *o) {
  float n = 1 / dc_sqrt(nx * nx + ny * ny + nz * nz);
  for (int k = 0; k < 3; k++)
    o[k] = (nx * r[0][k] + ny * r[1][k] + nz * r[2][k]) * n;
  o[3] = d * n;
}
static void dc_cull_planes(float *block, float r[3][3], const struct dc_view *v) {
  float x = v->tx + DC_CULL_MARGIN, y = v->ty + DC_CULL_MARGIN, *p = block + 0x60 / 4;
  float near_d = p[3], far_d = p[23];
  dc_plane(r, 0, 0, 1, near_d, p);
  dc_plane(r, -1, 0, x, 0, p + 4);
  dc_plane(r, 1, 0, x, 0, p + 8);
  dc_plane(r, 0, -1, y, 0, p + 12);
  dc_plane(r, 0, 1, y, 0, p + 16);
  dc_plane(r, 0, 0, -1, far_d, p + 20);
}

/* ---- which camera a frame was drawn from ----
 * `pos` and `fwd` (the view direction, any length and sign; 0: not known): the call within 2 mm turned most alike, the
 * newest of equals. A head turning about its own middle hardly moves, so the turn decides too. -1: none. */
static int dc_match(const struct dc_call *h, u64 now, u64 max_age, const float pos[3], const float *fwd) {
  int best = -1;
  float best_score = 0, fl = fwd ? dc_sqrt(dc_dot(fwd, fwd)) : 0;
  for (int i = 0; i < DC_CALLS; i++) {
    const struct dc_call *c = &h[i];
    if (!c->t || c->t > now || now - c->t > max_age)
      continue;
    float d[3] = {pos[0] - c->pos[0], pos[1] - c->pos[1], pos[2] - c->pos[2]};
    if (!(dc_dot(d, d) < 0.002f * 0.002f))
      continue;
    float score = fl > 1e-6f ? 1 - dc_abs(dc_dot(fwd, c->axes + 6)) / fl : 0;
    if (best < 0 || score < best_score - 1e-7f || (score <= best_score + 1e-7f && c->t > h[best].t))
      best = i, best_score = score;
  }
  return best;
}

/* The turn the game gave the camera after the hook (it moves on for a moment, 1-4 degrees seen on PC), put on the head
 * the frame is stated with. `vp`: the frame's view-projection, column-major floats: its rows x, y and w are the view's
 * x, y and z axes in the world, scaled. The turn in degrees, or -1 when the matrix says nothing; past 45 it is another
 * camera's and the head stays as it was. */
static float dc_frame_turn(const struct dc_call *c, const float *vp, struct pose *head) {
  float b[3][3] = {{vp[0], vp[4], vp[8]}, {vp[1], vp[5], vp[9]}, {vp[3], vp[7], vp[11]}};
  for (int i = 0; i < 3; i++)
    for (int k = 0; k < 3; k++)
      if (!dc_finite(b[i][k]))
        return -1;
  if (!dc_unit(b[2]))
    return -1;
  /* x without z, then y without z and x */
  float d = dc_dot(b[0], b[2]);
  for (int k = 0; k < 3; k++)
    b[0][k] -= d * b[2][k];
  if (!dc_unit(b[0]))
    return -1;
  float e = dc_dot(b[1], b[2]), g = dc_dot(b[1], b[0]);
  for (int k = 0; k < 3; k++)
    b[1][k] -= e * b[2][k] + g * b[0][k];
  if (!dc_unit(b[1]))
    return -1;
  static const float flip[3] = {-1, 1, -1}; /* the camera's x and z are the headset's -x and -z */
  float q[3][3];
  for (int i = 0; i < 3; i++)
    if (dc_dot(b[i], c->axes + i * 3) < 0) /* signed like the hook's axes */
      for (int k = 0; k < 3; k++)
        b[i][k] = -b[i][k];
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++)
      q[i][j] = flip[i] * flip[j] * dc_dot(c->axes + i * 3, b[j]);
  float trace = q[0][0] + q[1][1] + q[2][2];
  if (!(trace > 0))
    return 180;
  float s = dc_sqrt(1 + trace) * 2;
  struct dc_quat t = dc_qunit((struct dc_quat){(q[2][1] - q[1][2]) / s, (q[0][2] - q[2][0]) / s, (q[1][0] - q[0][1]) / s, 0.25f * s});
  float deg = dc_qangle(t, (struct dc_quat){0, 0, 0, 1}) * DC_DEG;
  if (deg < 45) {
    struct dc_quat h = dc_qunit(dc_qmul((struct dc_quat){head->rot[0], head->rot[1], head->rot[2], head->rot[3]}, t));
    head->rot[0] = h.x, head->rot[1] = h.y, head->rot[2] = h.z, head->rot[3] = h.w;
  }
  return deg;
}
#pragma clang diagnostic pop
