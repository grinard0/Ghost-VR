/* screen_view.h: a flat screen as a part of the eyes' whole view (compose.c), for a game with much small print in its menus
 * (DRIVECLUB). A flat screen by itself has a picture of its own, which goes through the eyes' lens tables: those have
 * their middle where each eye looks straight ahead, a third in from the nose's side, and the screen's middle isn't there. So each
 * eye had 7 to 17 pixels a degree on its own outer half of a screen 62 degrees wide, and up to 56 on the other, where PS VR2
 * shows 22. In a part of the view, cut from it evenly, the screen gets them where the lens has them: 13, 26 and 16 at its
 * left, middle and right for the left eye. What is round it is black.
 * Freestanding; tests/ps4/test_dc128.c.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#define SCREEN_FAR_M 3.0f /* how far away the eyes meet on it */

/* how much of the view: inner is the tangent on the nose's side. The whole of it would leave 18 pixels in the middle; a
 * larger screen needs more, and a rim of black for what a turn of the head shows past the picture's edge */
static float screen_view_part(float half, float inner) {
  const float least = (half + 0.04f) / inner;
  return least > 0.7f ? least : 0.7f;
}

/* view tangent (x to the right, y down) -> the screen's u, v: u = x * sx + ox, v = y * sy + oy */
struct screen_view {
  float sx, ox, sy, oy;
};

/* half: half the screen's width as a tangent; w, h: its picture's size; aside: the eye's place to the right, metres */
static struct screen_view screen_view_of(float half, float w, float h, float aside) {
  struct screen_view s = {.sx = 0.5f / half, .sy = 0.5f * w / (half * (h > 1 ? h : 1)), .oy = 0.5f};
  s.ox = 0.5f + aside / SCREEN_FAR_M * s.sx; /* its middle is to the left of an eye that is to the right */
  return s;
}

/* a panel's rows (menu.c) from the screen's u, v to view tangents */
static void screen_view_rows(float row[3][4], const struct screen_view *s) {
  for (int i = 0; i < 3; i++) {
    row[i][2] += row[i][0] * s->ox + row[i][1] * s->oy;
    row[i][0] *= s->sx, row[i][1] *= s->sy;
  }
}
