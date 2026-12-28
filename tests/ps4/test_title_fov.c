// SPDX-License-Identifier: GPL-3.0-or-later
// The field of view TGOVR tells a PS4 game (sceHmdGetFieldOfView): hmd.c's k_psvr2_fov, vr_title_fov_psvr2 and
// vr_title_fov, extracted from the source by run.sh into title_fov_src.inc. PS VR's by default (research/03 rule 1);
// PS VR2's with PROFILE_PSVR2_FOV, and for Astro Bot 1.00 with its extras once the payload has its water and
// particles changes in at the entry point (g_astro.view), as AstroBotVR2 tells it. Report 758 (extras on) was told
// PS VR's 1.2074 1.1813 1.2629 1.2629 and saw "smaller fov"; compose's PS VR lens mask follows the same choice.
#include "agent.h"
#include "vr2.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

struct vr_state g_vr = {.title_fov = {1.20743f, 1.181346f, 1.262872f, 1.262872f}};
struct astro_cfg g_astro;
static u32 g_profile = 0x7; /* Astro Bot's (/data/tgovr/profiles/CUSA12392, 758) */
u32 vr_profile(void) { return g_profile; }
#include "title_fov_src.inc"

int main(void) {
  const struct hmd_fov *f = vr_title_fov();
  EXPECT("another PS4 game: PS VR's field of view, the lens mask on", f->tan_out < 1.21f && !vr_title_fov_psvr2());
  g_astro.on = 1;
  f = vr_title_fov();
  EXPECT("Astro Bot's extras in, their entry point changes not (the agent in through the traps): PS VR's",
         f->tan_out < 1.21f && !vr_title_fov_psvr2());
  g_astro.view = 1;
  f = vr_title_fov();
  EXPECT("758: Astro Bot 1.00 with the extras and their view changes in: PS VR2's 1.8418 0.9472 1.3290, no mask",
         f->tan_out > 1.84f && f->tan_in < 0.95f && f->tan_top > 1.32f && vr_title_fov_psvr2());
  g_astro.on = 0;
  EXPECT("view set but the module not on (another copy): PS VR's", vr_title_fov()->tan_out < 1.21f);
  g_profile = 0x7 | PROFILE_PSVR2_FOV;
  EXPECT("PROFILE_PSVR2_FOV still gives PS VR2's", vr_title_fov()->tan_out > 1.84f && vr_title_fov_psvr2());
  printf("%s: test_title_fov\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
