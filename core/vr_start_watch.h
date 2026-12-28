/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * vr_start_watch.h: what the agent says about a PS4 game's frames in the seconds after each VR start, before PS VR2 is up
 * (PS VR2 starts after the run's 120th frame: system.c agent_tick). Called from the vblank thread, which runs whether
 * or not the game hands frames.
 *
 * Why: No Heroes Allowed! VR 772 (1.4.13) started VR twice. The second start (12:46:02.484 "hmd: VR frames start
 * (Start)") was the last line about frames: no "vr2: load" line followed, so the game handed fewer than the 120 frames
 * PS VR2 waits for, and 9.4 s later the system closed it ("tgovr: game gone", "Kill App"). The one stall report
 * ("no frame from the game for 10 s") had already been spent on the loading gap before that start, and would have
 * come too late anyway. Frame lines (hmd.c) were only the run's first three.
 * So, for every VR start: a line at 2 s and at 6 s with the frames since it, and once, the game's waiting threads when
 * its frames stop for 3 s while its reprojection still runs (the game didn't stop it: ReprojectionStop clears that). */
#ifndef GV_VR_START_WATCH_H
#define GV_VR_START_WATCH_H

#include <stdint.h>

#define VSW_STALL_US 3000000ull

enum { VSW_NONE, VSW_FLOW, VSW_STALL };

struct vsw {
  uint32_t start; /* the VR start these flags are for */
  uint32_t said;  /* 1: the 2 s line, 2: the 6 s line, 4: the stall */
};

/* starts: VR starts so far (0: none yet); start_us: the latest one's time; active: its reprojection runs (frames came
 * and no ReprojectionStop/Finalize since). VSW_FLOW sets *at_s to 2 or 6. One answer per call. */
static inline int vsw_tick(struct vsw *w, uint32_t starts, uint64_t start_us, uint64_t last_frame_us, int active,
                           int vr2_up, uint64_t now, uint32_t *at_s) {
  if (starts != w->start)
    w->start = starts, w->said = 0;
  if (!starts || vr2_up || now < start_us)
    return VSW_NONE;
  if (active && last_frame_us && now > last_frame_us && now - last_frame_us > VSW_STALL_US && !(w->said & 4)) {
    w->said |= 4;
    return VSW_STALL;
  }
  const uint64_t since = now - start_us;
  if (since >= 2000000 && !(w->said & 1)) {
    w->said |= 1, *at_s = 2;
    return VSW_FLOW;
  }
  if (since >= 6000000 && !(w->said & 2)) {
    w->said |= 2, *at_s = 6;
    return VSW_FLOW;
  }
  return VSW_NONE;
}

#endif
