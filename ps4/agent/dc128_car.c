/* DRIVECLUB 1.28 in PS VR2: the player's car, read as the game reads it for a steering wheel's forces, and what comes of
 * it: the triggers of the DualSense and the Sense controllers (feel.c sends them), and the Sense controllers as a wheel.
 *
 * Every frame the game calls the function at +0xd93790 for each player at the console, whatever the controller. It
 * follows a chain of its own objects to the car; the same steps are taken here, in the same call, so everything on the
 * way is there. Found by DriveClub Recomp (OverkillLabs3/driveclub-recomp 68ed163, src/runtime_telemetry.inc,
 * GPL-2.0-or-later).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "dc128.h"
#include "dc128_car.h"

static volatile u32 g_car_lock;
static struct dc_car g_car;

typedef u64 (*obj_fn)(u64);
typedef u64 (*obj_at_fn)(u64, s32);
typedef s32 (*int_fn)(u64);
typedef float (*float_fn)(u64);
static u64 at(u64 p, u32 off) { return p ? *(const u64 *)(p + off) : 0; }
static u64 method(u64 obj, u32 off) { return at(at(obj, 0), off); }

/* 0: nobody drives. *where: how far the chain went, for the log */
static int car_now(struct dc_car *c, int *where) {
  const u64 manager = at(at(at(g_dc.base + DC_GAME, 0), 0x970), 0xe0);
  *where = 0;
  if (!manager || !method(manager, 0x48))
    return 0;
  *where = 1;
  const u64 player = ((obj_at_fn)method(manager, 0x48))(manager, 0);
  if (!player || !method(player, 0x80))
    return 0;
  *where = 2;
  const u64 control = ((obj_fn)method(player, 0x80))(player);
  if (!control)
    return 0;
  *where = 3;
  const u64 driver = ((obj_fn)(g_dc.base + DC_DRIVER_OF))(control);
  if (!driver)
    return 0;
  *where = 4;
  if (((int_fn)method(control, 0xa8))(control) != 3)
    return 0;
  *where = 5;
  const u64 sim = ((obj_fn)method(driver, 0x350))(driver);
  const u64 state = at(sim, 8), engine = at(at(sim, 0x20), 8);
  if (!state || !engine)
    return 0;
  *where = 6;
  c->id = state, c->speed = ((float_fn)method(driver, 0x180))(driver);
  c->rpm = *(const float *)(state + 0xc), c->gear = *(const s32 *)(state + 0xf8);
  c->limiter = *(const float *)(engine + 0xc), c->most = *(const float *)(engine + 0x40);
  memcpy(c->load, (const void *)(state + 0xa50), 16), memcpy(c->side, (const void *)(state + 0xa60), 16);
  memcpy(c->along, (const void *)(state + 0xa70), 16), c->steer = *(const float *)(state + 0xe4);
  memcpy(c->ratio, (const void *)(state + 0xb30), 16), memcpy(c->angle, (const void *)(state + 0xb50), 16);
  return 1;
}

/* ---------------------------------------------------------------- what page the game shows */
/* After a race the game runs a film behind the results: cameras at the wheels, over the bonnet and beside the track, another one
 * every few seconds. A replay does the same until the player takes the driver's seat. That is for a screen, not for a
 * head in the middle of it. The game says which it is by its page: player 0's stack of them, and the list that has each
 * one's name (hashed) and group. The names are its own ("osd.main", group "MidRace"; read from its memory 12-28).
 * A replay from the results has a race's pages, so whether one runs is asked as the game does (+0x10da30): its replay
 * player is at work, for a player. */
#define PAGES_PRE 7u    /* the wait for the start, the countdown */
#define PAGES_AFTER 9u  /* results, rewards */
#define PAGE_HUD 0xc2916999u        /* osd.main */
#define PAGE_RESTARTING 0xf6738195u /* restarting */
#define PAGE_REPLAY 0xc7af0713u     /* osd.replayoverlay */
static volatile int g_part, g_replay;
int dc_race_part(void) { return g_replay && g_part != DC_AFTER ? DC_REPLAY : g_part; }

static void replay_step(void) {
  const u64 player = at(at(g_dc.base, DC_SESSION), DC_REPLAYER);
  const int now = player && at(player, 0) == g_dc.base + DC_REPLAYER_IS && *(const u8 *)(player + 0x60) && *(const u32 *)(player + 0x74) < 0xff;
  static u32 said;
  if (now != g_replay)
    LOG_FIRST(said, 30, "dc128: a replay %s", now ? "begins: on the screen, but for the driver's seat" : "ends");
  g_replay = now;
}

static void page_step(void) {
  static u64 last;
  const u64 flow = at(g_dc.base, DC_PAGES), stack = at(flow, 0x240), list = at(flow, 0x260);
  const u64 from = at(stack, 0x18), to = at(stack, 0x20);
  if (!list || !from || to < from + 0xb0)
    return;
  const u64 page = at(from + ((to - from) & ~0xfull) - 0xb0, 8);
  if (!page || page == last)
    return;
  /* the list is a tree in order: left 0, up 8, right 0x10, a leaf's end marked at 0x19; name 0x20, page 0x28, group 0xc8 */
#define END(n) (*(const u8 *)((n) + 0x19))
  u64 n = at(list, 0);
  for (int i = 0; n && n != list && i < 2000; i++) {
    if (at(n, 0x28) == page) {
      const u32 name = *(const u32 *)(n + 0x20), group = *(const u32 *)(n + 0xc8);
      const int was = g_part;
      last = page;
      if (group == PAGES_AFTER)
        g_part = DC_AFTER;
      else if (name == PAGE_REPLAY)
        g_part = DC_REPLAY;
      else if (group == PAGES_PRE || name == PAGE_HUD || name == PAGE_RESTARTING)
        g_part = DC_RACING; /* (any other is over what was there: a pause, the settings, photo mode) */
      static u32 said;
      if (g_part != was)
        LOG_FIRST(said, 30, "dc128: %s (page %x, group %u)", g_part == DC_AFTER ? "the race is over: on the screen" : g_part == DC_REPLAY ? "a replay" : "a race", name, group);
      return;
    }
    u64 next = at(n, 0x10);
    if (next && !END(next)) {
      for (n = next; (next = at(n, 0)) && !END(next); n = next)
        ;
    } else {
      for (next = at(n, 8); next && !END(next) && n == at(next, 0x10); next = at(next, 8))
        n = next;
      n = next;
    }
  }
#undef END
  last = page; /* one that isn't in the list */
}

/* the entry of +0xd93790: rcx the player's number */
void dc_car_hook(struct dc_regs *r) {
  if ((u32)r->rcx != 0)
    return;
  page_step(), replay_step();
  struct dc_car c;
  memset(&c, 0, sizeof c);
  int where;
  c.us = car_now(&c, &where) ? now_us() : 0;
  static int was = -1;
  static u32 said;
  if (where != was)
    LOG_FIRST(said, 12, "dc128: the player's car: %s (step %d)", where == 6 ? "read" : "none", where);
  was = where;
  dc_lock(&g_car_lock);
  g_car = c;
  dc_unlock(&g_car_lock);
}

void dc_car_of(struct dc_car *out) {
  dc_lock(&g_car_lock);
  *out = g_car;
  dc_unlock(&g_car_lock);
}

/* feel.c, on the VR thread every 4 ms: the triggers for both kinds of controller. 1: out is the car's. */
int dc128_triggers(const float pull[2], u64 now, hap_fx out[2]) {
  static struct dc_pulls p;
  static hap_fx have[2];
  static u64 since;
  static int on;
  if (!dc_on())
    return 0;
  struct dc_car c;
  hap_fx want[2];
  dc_car_of(&c);
  const u64 kick = p.kick;
  if (!dc_trigger_step(&p, &c, pull, setting(VRSET_CARTRIGGERS), now, want)) {
    on = 0;
    return 0;
  }
  /* each change goes out over the radio: 25 a second at most, a gear change at once */
  if (!on || p.kick != kick || now - since >= 40000) {
    if (!on || !hap_fx_same(&want[0], &have[0]) || !hap_fx_same(&want[1], &have[1]))
      have[0] = want[0], have[1] = want[1], since = now;
    on = 1;
  }
  out[0] = have[0], out[1] = have[1];
  return 1;
}

/* Each sample of the player's pad, the Sense pair in it already: with the player's setting the hands steer while they
 * drive. The stick pushed well over steers as ever. */
void dc_steer(u8 *d, u64 now) {
  static struct dc_hands h;
  struct dc_car c;
  if (setting(VRSET_SENSEWHEEL) < 0.5f)
    return;
  dc_car_of(&c);
  if (!dc_driving(&c, now)) {
    h.held = 0;
    return;
  }
  struct sense_state s[2];
  struct pose p[2];
  int seen = 1;
  for (int i = 0; i < 2; i++) {
    seen &= sense_read(i, 0, &s[i]) && s[i].tracked;
    if (seen)
      vr_tracker_to_game(s[i].pos, s[i].rot, &p[i]);
  }
  float v;
  static u32 said;
  if (!dc_hands_step(&h, now, seen, p[0].pos, p[1].pos, setting(VRSET_WHEELTURN), &v))
    return;
  LOG_FIRST(said, 1, "dc128: the Sense controllers steer, full lock at %d degrees", (int)setting(VRSET_WHEELTURN));
  if (d[4] > 128 + 45 || d[4] < 128 - 45)
    return;
  d[4] = dc_stick_of(v);
}
