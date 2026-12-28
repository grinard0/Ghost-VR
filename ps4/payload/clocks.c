/* The console's clocks for a PS4 game (core/clocks.h has the rules), asked of the console's own driver, /dev/mp1. Its
 * calls are NeoEnabler's finding (gasb07, TheaCriminal; github.com/gasb07/NeoEnabler 5d6d155, src/gpu_control.h and
 * cpu_control.h, GPL-3.0-only). No kernel memory is touched.
 * SPDX-License-Identifier: GPL-3.0-only */
#include "clocks.h"
#include <fcntl.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "../../core/clocks.h"

void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define MP1_STATE 0x406cae01ul    /* 27 words; [21] the graphics in MHz */
#define MP1_GPU 0x8004ae17ul      /* MHz */
#define MP1_CORE 0xc00cae1eul     /* core, its state, MHz */
#define MP1_CORE_SET 0x8008ae1dul /* cores (a bit each), state */

static int g_fd = -1;
static int gpu(unsigned *mhz) {
  uint32_t v[27] = {0};
  if (ioctl(g_fd, MP1_STATE, v) != 0)
    return -1;
  *mhz = v[21];
  return 0;
}
static int gpu_set(unsigned mhz) {
  uint32_t v = mhz;
  return ioctl(g_fd, MP1_GPU, &v) == 0 ? 0 : -1;
}
static int core(unsigned i, unsigned *state, unsigned *mhz) {
  uint32_t v[3] = {i, 0, 0};
  if (ioctl(g_fd, MP1_CORE, v) != 0)
    return -1;
  *state = v[1], *mhz = v[2];
  return 0;
}
static int core_set(unsigned i, unsigned state) {
  uint32_t v[2] = {1u << i, state};
  return ioctl(g_fd, MP1_CORE_SET, v) == 0 ? 0 : -1;
}
static const struct clk_io k_io = {gpu, gpu_set, core, core_set};
static struct clk g_clk;

/* the driver is held open for a look only */
static int opened(void) { return (g_fd = open("/dev/mp1", O_RDWR)) >= 0; }
static void closed(void) {
  if (g_fd >= 0)
    close(g_fd);
  g_fd = -1;
}

int clocks_tick(int on) {
  static int said;
  if (!on && !g_clk.began)
    return 0;
  if (!opened()) {
    if (said++)
      return 0;
    say("clocks: the console's driver doesn't open: the game runs at its usual ones");
    return 1;
  }
  const int what = clk_step(&g_clk, &k_io, on);
  if (what == CLK_FASTER) {
    const unsigned was = g_clk.was_gpu, slowest = g_clk.core_mhz;
    unsigned slow, left = 0;
    clk_look(&g_clk, &k_io, &slow);
    for (unsigned i = 0; i < CLK_CORES; i++)
      left += slow >> i & 1;
    say("clocks: graphics %u -> %u MHz, the slowest core %u -> %u MHz%s", was, g_clk.gpu, slowest, g_clk.core_mhz, left ? " (not every core took it)" : "");
  } else if (what == CLK_ASKED_AGAIN) {
    if (g_clk.again <= 3)
      say("clocks: the console had set its own again (graphics %u MHz, the slowest core %u): asked once more", g_clk.gpu, g_clk.core_mhz);
  } else if (what == CLK_LEFT) {
    say("clocks: the console keeps setting its own (graphics %u MHz): left at those for this game", g_clk.gpu);
  } else if (what == CLK_NO_ANSWER) {
    say("clocks: the console's driver doesn't answer: the game runs at its usual ones");
  } else if (what == CLK_BACK) {
    say("clocks: as the console sets them (the game's setting)");
  }
  closed();
  return what == CLK_LEFT || what == CLK_NO_ANSWER;
}

void clocks_end(void) {
  if (g_clk.began && opened()) {
    if (clk_end(&g_clk, &k_io))
      say("clocks: the graphics back at the console's own");
    closed();
  }
  g_clk = (struct clk){0};
}
