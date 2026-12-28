/* dc128_pad.h: the touch pad in DRIVECLUB. The game has two presses on it: the left half puts the car back on the track
 * (in the menus: home), the right half opens photo mode. Holding it for a second centres the view, and that mustn't be a
 * press of the game's too. So a press is held back until it is let go: short, the game gets it then, where the finger was;
 * long, it was ours alone. The Sense controllers have no touch pad: Create is its press without a finger (aim.c), a
 * moment long when pressed and longer when held. Pressed it is the left half, held it is the right one; their view is
 * centred by holding Options (vr.c).
 * R1 is the game's next view, and it is in the buttons that open this port's own menu too (both shoulder buttons with the
 * touch pad or both sticks). So that one is held back as well: let go within a moment, or with L1 beside it, the game gets
 * it then; it never does when the menu opened.
 * Freestanding; tests/ps4/test_dc128.c.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#define DC_TOUCH 0x100000u          /* ScePadData: buttons at 0, fingers at +0x34, the first one's x, y, id at +0x3c */
#define DC_TOUCH_CENTRE_US 1000000u /* held this long: the view is centred */
#define DC_TOUCH_HELD_US 200000u    /* without a finger, longer than aim.c's own press (80 ms): held */
#define DC_TOUCH_PRESS_US 100000u   /* how long the game gets a press that was held back: 6 of its frames */
#define DC_TOUCH_LEFT 480           /* the middle of each half, of 1920 x 943 */
#define DC_TOUCH_RIGHT 1440
#define DC_TOUCH_MIDDLE 471

struct dc_touch {
  u64 since, press; /* it came down; the game's press began. 0: not */
  u16 x, y;
  u8 finger, done; /* a finger was on it; this press has had its use */
};

/* one sample of the pad; 1: centre the view now */
static int dc_touch_step(struct dc_touch *t, u8 *d, u64 now) {
  u32 b = *(u32 *)d;
  int centre = 0;
  if (b & 0x80000000u) { /* the system has the pad: nothing of this is the game's */
    *t = (struct dc_touch){0};
    return 0;
  }
  if (b & DC_TOUCH) {
    if (!t->since)
      *t = (struct dc_touch){.since = now};
    if (d[0x34] && !t->finger)
      t->finger = 1, t->x = *(u16 *)(d + 0x3c), t->y = *(u16 *)(d + 0x3e);
    if (!t->done && t->finger && now - t->since >= DC_TOUCH_CENTRE_US)
      t->done = 1, centre = 1;
    if (!t->done && !t->finger && now - t->since >= DC_TOUCH_HELD_US)
      t->done = 1, t->press = now, t->x = DC_TOUCH_RIGHT, t->y = DC_TOUCH_MIDDLE;
  } else if (t->since) {
    if (!t->done) {
      t->press = now;
      if (!t->finger)
        t->x = DC_TOUCH_LEFT, t->y = DC_TOUCH_MIDDLE;
    }
    t->since = 0;
  }
  b &= ~DC_TOUCH;
  if (t->press && now - t->press < DC_TOUCH_PRESS_US) {
    b |= DC_TOUCH;
    d[0x34] = 1;
    *(u16 *)(d + 0x3c) = t->x, *(u16 *)(d + 0x3e) = t->y;
  } else {
    t->press = 0;
  }
  *(u32 *)d = b;
  return centre;
}

#define DC_PAD_L1 0x400u
#define DC_PAD_R1 0x800u
#define DC_VIEW_HELD_US 250000u /* by itself for this long: held, and the game's from there on */

struct dc_view_button {
  u64 since, press;
  u8 done;
};

/* one sample's buttons; menu: this port's own has the controllers (it hides what is held from the game) */
static void dc_view_button_step(struct dc_view_button *v, u32 *buttons, int menu, u64 now) {
  const u32 b = *buttons;
  if (menu || (b & 0x80000000u)) {
    *v = (struct dc_view_button){0};
    return;
  }
  if (b & DC_PAD_R1) {
    if (!v->since)
      *v = (struct dc_view_button){.since = now};
    if (!v->done && !(b & DC_PAD_L1) && now - v->since >= DC_VIEW_HELD_US)
      v->done = 1;
  } else if (v->since) {
    v->press = v->done ? 0 : now, v->since = 0;
  }
  if (v->press && now - v->press >= DC_TOUCH_PRESS_US)
    v->press = 0;
  if (!(v->since && v->done))
    *buttons = v->press ? b | DC_PAD_R1 : b & ~DC_PAD_R1;
}
