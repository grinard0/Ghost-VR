// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/* The Move poses' extra turn the player set on a PS4 game's page, as the one quaternion the agent multiplies every
 * Move pose by (vr.c: the Sense pose, times its 32 degrees up for PROFILE_MOVE_HAND_ANGLE games, times g_move_tilt):
 *   up    handangle.txt, degrees about the hand's own x (Creed 477: gloves 5-8 degrees low)
 *   left  handturn.txt, degrees about the hand's own up after that, right below 0: a hand held level turns left by
 *         exactly that many degrees and keeps its height (VR Worlds w29: "adjust the tilt of the hands, a bit to the
 *         left", where handangle.txt went only up or down). PS5XR turns a PC or Quest game's hands the same way
 *         (xr_session.c hand_pose: the grip, then hand_yaw).
 * tilt = up(up) * turn(left), quaternions as {x, y, z, w} (vr.c qmul's layout). Identity when neither is set. */
#ifndef GV_MOVE_TILT_H
#define GV_MOVE_TILT_H
#include <math.h>

#define MOVE_TILT_MAX 30.0 /* degrees either way, for each */

static inline void move_tilt_quat(double up_deg, double left_deg, float out[4]) {
  const double d = 3.14159265358979 / 360.0;
  const double u = (up_deg != up_deg ? 0 : up_deg < -MOVE_TILT_MAX ? -MOVE_TILT_MAX : up_deg > MOVE_TILT_MAX ? MOVE_TILT_MAX : up_deg) * d;
  const double l = (left_deg != left_deg ? 0 : left_deg < -MOVE_TILT_MAX ? -MOVE_TILT_MAX : left_deg > MOVE_TILT_MAX ? MOVE_TILT_MAX : left_deg) * d;
  /* {sin u, 0, 0, cos u} * {0, sin l, 0, cos l} */
  out[0] = (float)(sin(u) * cos(l));
  out[1] = (float)(cos(u) * sin(l));
  out[2] = (float)(sin(u) * sin(l));
  out[3] = (float)(cos(u) * cos(l));
}
#endif
