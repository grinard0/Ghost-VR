/* DRIVECLUB 1.28 in PS VR2: a racing wheel, plugged into the console.
 *
 * The game finds it by itself: a Logitech wheel through its own logiWheel.prx, the PS4's licensed ones through a library
 * inside its program. Both open the wheel with scePadOpenExt and send its forces with scePadOutputReport, which the
 * PS5's libScePad takes from any process that opened the wheel that way. (VIVR's PS5 game used scePadOpen, and was told
 * 0x80920101.) The steering, the pedals, the steering's own lock and the rev lights are the game's alone. What is added:
 *  - the forces as the player wants them, at the calls the game makes to logiWheel (dc128_wheel.h)
 *  - Options held for a second is a recentre
 *  - packets the console refuses go over USB (the payload's wheel_usb.c)
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "dc128.h"
#include "dc128_wheel.h"
#include "hooks_decl.h"

__attribute__((used)) struct dc_out g_dc_out; /* the payload reads it out of the game (driveclub.c) */

/* ---------------------------------------------------------------- the game's calls to logiWheel */
/* The game makes its five effects once, when it finds the wheel, starts them, and from then on only changes them (its
 * methods from +0xe134b0): the spring each frame of a race, the others when it likes. Nothing ever stops one. So the
 * tyres' force goes out with the spring's change, in the constant force's effect, and the game's own constant force is
 * kept to be put back. All from the game's one thread that reads the wheel. */
static struct dc_tyres g_tyres;
static volatile s32 g_wheel_at; /* the steering as the game was last told, from the middle */
static struct {
  s32 id;            /* the constant force's effect, -1 until the game has made it */
  int ours;          /* the wheel has the tyres' force in it */
  u64 at;            /* when that was last sent */
  struct dc_effect game;
} g_push = {.id = -1};
#define PUSH_US 200000u

static s32 update(s32 id, const struct dc_effect *p) { return CALL_ORIG(s32(*)(s32, const void *), logiWheelUpdateEffect, id, p); }

static void say_way(int way, float power) {
  static int said = -1;
  static u32 n;
  if (way == said)
    return;
  said = way;
  LOG_FIRST(n, 8, "dc128: a wheel's forces: %s, %d%%", way == DC_FORCE_OFF ? "off" : way == DC_FORCE_TYRES ? "from the front tyres" : "the game's own",
            (int)(power * 100 + 0.5f));
}

/* logiWheel's OO6XBeuXhsg: a new effect */
s32 h_logiWheelCreateEffect(s32 *id, const void *params) {
  const s32 rc = CALL_ORIG(s32(*)(s32 *, const void *), logiWheelCreateEffect, id, params);
  static u32 n;
  if (!dc_on() || !id || !params)
    return rc;
  LOG_FIRST(n, 10, "dc128: the wheel's effect of type %u -> 0x%x (number %d)", *(const u8 *)params, rc, *id);
  if (rc == 0 && *(const u8 *)params == DC_FX_CONSTANT) {
    memcpy(&g_push.game, params, sizeof g_push.game);
    g_push.id = *id, g_push.ours = 0;
  }
  return rc;
}

s32 h_logiWheelUpdateEffect(s32 id, const void *params) {
  if (!dc_on() || !params)
    return CALL_ORIG(s32(*)(s32, const void *), logiWheelUpdateEffect, id, params);
  const int way = (int)setting(VRSET_WHEELFORCE);
  const float power = setting(VRSET_WHEELPOWER);
  const u64 now = now_us();
  const struct dc_tyres *t = 0;
  struct dc_effect p;
  memcpy(&p, params, sizeof p);
  say_way(way, power);
  if (p.type == DC_FX_CONSTANT)
    g_push.game = p, g_push.id = id;
  if (way == DC_FORCE_TYRES) {
    static int live;
    if (p.type == DC_FX_SPRING) { /* once a frame */
      struct dc_car c;
      dc_car_of(&c);
      live = dc_tyres_step(&g_tyres, &c, power, now);
    }
    t = live && now - g_tyres.us < PUSH_US ? &g_tyres : 0;
  }
  if (p.type == DC_FX_SPRING && g_push.id >= 0 && (t || g_push.ours)) {
    const struct dc_effect push = dc_effect_for(&g_push.game, way, power, t, g_wheel_at);
    update(g_push.id, &push);
    g_push.ours = t != 0, g_push.at = now;
  }
  p = dc_effect_for(&p, way, power, t, g_wheel_at);
  const s32 rc = update(id, &p);
  static s32 was;
  static u32 n;
  if (rc != was)
    LOG_FIRST(n, 10, "dc128: a change of the wheel's effect %d (type %u) -> 0x%x", id, p.type, rc);
  was = rc;
  return rc;
}

/* the wheel as the game sees it: the steering at +8 (0 .. 65535), the buttons at +0x11 as a pad's */
s32 h_logiWheelReadState(u8 *state) {
  const s32 rc = CALL_ORIG(s32(*)(u8 *), logiWheelReadState, state);
  if (!dc_on() || !state)
    return rc;
  static s32 was = -1;
  static u32 n;
  if (rc != was)
    LOG_FIRST(n, 10, "dc128: logiWheel: %s (0x%x)", rc == 0 ? "a Logitech wheel is there" : "no Logitech wheel", rc);
  was = rc;
  if (rc == 0) {
    u16 at;
    memcpy(&at, state + 8, 2);
    g_wheel_at = (s32)at - 32768;
    /* The game's spring may stay as it is when the game stops changing it (the pause menu, a race's end). A push must
     * not: it would turn the wheel by itself. */
    if (g_push.ours && now_us() - g_push.at > PUSH_US) {
      struct dc_effect none = g_push.game;
      none.a = 0, g_push.ours = 0;
      update(g_push.id, &none);
    }
  }
  return rc;
}

/* ---------------------------------------------------------------- the wheel's handles */
/* logiWheel tries every signed-in player's port, the game's own library one. A handle opened this way is a wheel's and
 * nothing else's, so its samples are the game's as they come (system.c). */
static volatile s32 g_ext[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
int dc_wheel_handle(s32 h) {
  if (h < 0 || !dc_on())
    return 0;
  for (int i = 0; i < 8; i++)
    if (g_ext[i] == h)
      return 1;
  return 0;
}
s32 h_scePadOpenExt(s32 user, s32 type, s32 index, const void *param) {
  const s32 h = CALL_ORIG(s32(*)(s32, s32, s32, const void *), scePadOpenExt, user, type, index, param);
  if (tgovr_hdr.module != MODULE_DC128)
    return h;
  static u32 n;
  const u16 *which = param;
  LOG_FIRST(n, 8, "dc128: a wheel's port (user 0x%x, type %d, maker %04x, %04x to %04x) -> 0x%x", user, type, which ? which[0] : 0,
            which ? which[1] : 0, which ? which[2] : 0, h);
  if (h >= 0 && type == 2 && !dc_wheel_handle(h))
    for (int i = 0; i < 8; i++) {
      s32 none = -1;
      if (__atomic_compare_exchange_n(&g_ext[i], &none, h, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
        break;
    }
  return h;
}
void dc_wheel_closed(s32 h) {
  for (int i = 0; h >= 0 && i < 8; i++)
    if (g_ext[i] == h)
      g_ext[i] = -1;
}

/* A sample of the wheel's: Options held for a second is a recentre. Nothing in it is changed. */
void dc_wheel_sample(const u8 *d) {
  if (dc_on() && d && d[0x4c])
    vr_options_held(3, (*(const u32 *)d & 8) != 0, "Options held on the wheel");
}

/* ---------------------------------------------------------------- the packets */
/* which wheel hangs on a handle: the payload looks for that one */
static u32 wheel_model(s32 h) {
  static s32 of = -1;
  static u32 model;
  static u64 next;
  const u64 now = now_us();
  if (of == h && now < next)
    return model;
  u8 info[0x80];
  memset(info, 0, sizeof info);
  if (orig_scePadGetExtControllerInformation &&
      CALL_ORIG(s32(*)(s32, u8 *), scePadGetExtControllerInformation, h, info) == 0 && info[0xc])
    memcpy(&model, info + 0x1c, 4);
  of = h, next = now + 1000000;
  return model;
}

s32 h_scePadGetExtControllerInformation(s32 h, u8 *info) {
  const s32 rc = CALL_ORIG(s32(*)(s32, u8 *), scePadGetExtControllerInformation, h, info);
  if (!dc_on() || rc != 0 || !info)
    return rc;
  static u32 was, n;
  u32 model = 0;
  if (info[0xc])
    memcpy(&model, info + 0x1c, 4);
  if (model && model != was) {
    LOG_FIRST(n, 8, "dc128: a wheel is there: maker %04x, model %04x", model & 0xffff, model >> 16);
    was = model;
  }
  return rc;
}

s32 h_scePadOutputReport(s32 h, u32 id, const u8 *packet, u32 len) {
  if (!dc_on() || !dc_wheel_handle(h))
    return CALL_ORIG(s32(*)(s32, u32, const u8 *, u32), scePadOutputReport, h, id, packet, len);
  static volatile u32 lock;
  static struct dc_route route;
  static u64 asked;
  const int usb = setting(VRSET_WHEELWAY) >= 0.5f;
  const u64 now = now_us();
  /* once the console has refused for good it is asked again every 2 s: another wheel may be another matter */
  const int skip = usb || (route.refused >= DC_REFUSED && now - asked < 2000000);
  s32 rc = (s32)0x80920101;
  if (!skip) {
    rc = CALL_ORIG(s32(*)(s32, u32, const u8 *, u32), scePadOutputReport, h, id, packet, len);
    asked = now;
    static s32 was = 1;
    static u32 n;
    if (rc != was && (u32)rc != DC_PAD_BUSY) {
      LOG_FIRST(n, 12, "dc128: the wheel's packet (report 0x%x, %u bytes) -> 0x%x", id, len, rc);
      was = rc;
    }
  }
  const u32 model = skip || dc_refusal(rc) ? wheel_model(h) : 0;
  dc_lock(&lock);
  const u32 on = g_dc_out.on;
  if (model)
    g_dc_out.wheel = model;
  rc = dc_out_step(&route, &g_dc_out, rc, usb, packet, packet ? len : 0, now);
  const u32 is = g_dc_out.on;
  dc_unlock(&lock);
  static u32 said;
  if (on != is)
    LOG_FIRST(said, 6, "dc128: the wheel's forces go %s", is ? usb ? "over USB, as the player wants it" : "over USB: the console refuses them" : "through the console again");
  return rc;
}
