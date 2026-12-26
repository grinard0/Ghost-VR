// SPDX-License-Identifier: GPL-3.0-or-later
// The hand angle on a Move's pose (vr.c vr_move_pose, PROFILE_MOVE_HAND_ANGLE; Beat Saber 338, "hands pointing down"):
// the Sense pose points 32 degrees below the hand, as PS5XR's grip_pitch says. The real quaternion code from vr.c.
#include <math.h>
#include <stdio.h>
#include <string.h>
static float fsqrt(float x) { return sqrtf(x); }
#include "move_angle_src.inc"
#include "../../ps4/payload/move_tilt.h" /* the payload's g_move_tilt for the page's angles */

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
static int near(float a, float b) { return fabsf(a - b) < 0.002f; }

static void aim_of(const float q[4], float out[3]) {
  static const float forward[3] = {0, 0, -1};
  float turned[4], n[4];
  qmul(q, up, turned);
  memcpy(n, turned, sizeof n);
  qnorm(n);
  qrot(n, forward, out);
}

int main(void) {
  float aim[3];
  const float level[4] = {0, 0, 0, 1};
  aim_of(level, aim);
  EXPECT("a level controller aims 32 degrees higher", near(aim[1], sinf(32 * (float)M_PI / 180)) && near(aim[2], -cosf(32 * (float)M_PI / 180)) && near(aim[0], 0));
  /* held 32 degrees down (the hand level): the game gets a level hand */
  const float s = sinf(-16 * (float)M_PI / 180), c = cosf(-16 * (float)M_PI / 180);
  const float down[4] = {s, 0, 0, c};
  aim_of(down, aim);
  EXPECT("the hand held level reads level", near(aim[1], 0) && near(aim[2], -1));
  /* turned 90 degrees to the left first: the angle stays the controller's own, not the room's */
  const float yaw[4] = {0, sinf((float)M_PI / 4), 0, cosf((float)M_PI / 4)};
  aim_of(yaw, aim);
  EXPECT("facing another way it still rises, and keeps its heading", near(aim[1], sinf(32 * (float)M_PI / 180)) && near(aim[0], -cosf(32 * (float)M_PI / 180)) && near(aim[2], 0));
  /* the player's angle for one game (handangle.txt, Creed 477: gloves 5-8 degrees low): the payload's quaternion
   * (sin, 0, 0, cos of half the angle) turns a level controller's aim up by exactly that many degrees, about the
   * controller's own x, whatever way it faces */
  {
    const float deg = 8, half = deg * (float)M_PI / 360;
    const float tilt[4] = {sinf(half), 0, 0, cosf(half)}, forward[3] = {0, 0, -1};
    float q[4], v[3];
    qmul(level, tilt, q);
    qrot(q, forward, v);
    EXPECT("handangle 8: a level controller aims 8 degrees up", near(v[1], sinf(8 * (float)M_PI / 180)) && near(v[2], -cosf(8 * (float)M_PI / 180)));
    qmul(yaw, tilt, q);
    qrot(q, forward, v);
    EXPECT("handangle 8: facing another way, 8 degrees up on its own heading", near(v[1], sinf(8 * (float)M_PI / 180)) && near(v[0], -cosf(8 * (float)M_PI / 180)));
  }
  /* the page's turn (handturn.txt, VR Worlds w29: "adjust the tilt of the hands, a bit to the left"): the payload's
   * quaternion (move_tilt.h) turns a hand held level left or right about its own up by exactly that many degrees and
   * keeps its height, with the 32 degrees of PROFILE_MOVE_HAND_ANGLE games as without, whatever way it faces */
  {
    const float r = (float)M_PI / 180, forward[3] = {0, 0, -1};
    float t[4], q[4], v[3], w[4];
    move_tilt_quat(0, 0, t);
    EXPECT("nothing set: the payload leaves the agent's tilt as it is (identity)", t[0] == 0 && t[1] == 0 && t[2] == 0 && t[3] == 1);
    move_tilt_quat(8, 0, t);
    EXPECT("handangle 8 alone: the quaternion it always was", near(t[0], sinf(4 * r)) && near(t[1], 0) && near(t[2], 0) && near(t[3], cosf(4 * r)));
    /* the Sense pose of a level hand in a PROFILE_MOVE_HAND_ANGLE game: 32 degrees down; times the agent's up */
    const float held[4] = {sinf(-16 * r), 0, 0, cosf(-16 * r)};
    float hand[4];
    qmul(held, up, hand);
    for (int lifted = 0; lifted < 2; lifted++) {
      const float *from = lifted ? hand : level;
      const char *how = lifted ? "the 32 degrees' games" : "the other games";
      move_tilt_quat(0, 8, t);
      qmul(from, t, q);
      qnorm(q);
      qrot(q, forward, v);
      printf("     %s: turn 8 -> forward %.4f %.4f %.4f\n", how, (double)v[0], (double)v[1], (double)v[2]);
      EXPECT(lifted ? "handturn 8, the 32 degrees' games: a level hand points 8 degrees left, still level" : "handturn 8: a level hand points 8 degrees left, still level",
             near(v[0], -sinf(8 * r)) && near(v[1], 0) && near(v[2], -cosf(8 * r)));
      move_tilt_quat(8, -8, t);
      qmul(from, t, q);
      qnorm(q);
      qrot(q, forward, v);
      EXPECT(lifted ? "8 up and 8 right, the 32 degrees' games: right by 8 on its heading, 8 up" : "8 up and 8 right: right by 8 on its heading, 8 up",
             /* 8 from the 8-up hand's forward (0, sin 8, -cos 8), to its right, about its own up (0, cos 8, sin 8) */
             near(v[1] * sinf(8 * r) - v[2] * cosf(8 * r), cosf(8 * r)) && v[0] > 0.1f && near(v[1] * cosf(8 * r) + v[2] * sinf(8 * r), 0));
      /* facing 90 degrees left: still the hand's own left */
      qmul(yaw, from, w);
      move_tilt_quat(0, 8, t);
      qmul(w, t, q);
      qnorm(q);
      qrot(q, forward, v);
      EXPECT(lifted ? "handturn 8 facing another way, the 32 degrees' games: 8 further left on its own heading" : "handturn 8 facing another way: 8 further left on its own heading",
             near(v[1], 0) && near(v[0], -cosf(8 * r)) && near(v[2], sinf(8 * r)));
    }
    move_tilt_quat(0, 99, t);
    EXPECT("a turn past 30 degrees is held to 30", near(t[1], sinf(15 * r)) && near(t[3], cosf(15 * r)));
  }
  printf(fails ? "move angle: %d FAILED\n" : "move angle: all passed\n", fails);
  return fails != 0;
}
