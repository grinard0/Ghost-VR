/* The console's own clocks while a PS4 game runs: rules only, tried on the Mac (tests/ps4/test_clocks.c).
 *
 * A PS4 game is run with the graphics at 1800 MHz and seven of the eight cores at 2560 MHz; the console's driver takes
 * 2200 MHz and each core's fastest state from a program that asks (as for its own games). After NeoEnabler (gasb07; the
 * cores by TheaCriminal; github.com/gasb07/NeoEnabler 5d6d155, src/gpu_control.h and cpu_control.h), whose limits these
 * are: never above 2200 MHz for a PS4 game, and asked again only so many times. Temperature and power stay the console's to manage.
 * SPDX-License-Identifier: GPL-3.0-only */
#ifndef GV_CLOCKS_H
#define GV_CLOCKS_H
#include <string.h>

#ifndef CLK_ASK_MHZ
#define CLK_ASK_MHZ 2200 /* a PS4 game; PS5XR (xr_clock.c) asks for the 2230 the console gives a PS5 title while it starts */
#endif
enum { CLK_CORES = 8, CLK_GPU_MHZ = CLK_ASK_MHZ, CLK_GPU_LOW = 400, CLK_GPU_HIGH = 2380, CLK_STATE_MOST = 63 };
#define CLK_AGAIN_MOST 10  /* asked again this often in a row: something else wants it that way, so it is left */
#define CLK_STEADY 10      /* looks (2 s each) without having to: the count begins again */

/* the driver: 0 done, -1 it doesn't answer */
struct clk_io {
  int (*gpu)(unsigned *mhz);
  int (*gpu_set)(unsigned mhz);
  int (*core)(unsigned core, unsigned *state, unsigned *mhz); /* state 0 is the fastest */
  int (*core_set)(unsigned core, unsigned state);
};
struct clk {
  int began, over;         /* over: nothing more is asked for in this game */
  unsigned was_gpu, gpu;   /* before we asked; at the last look */
  int cores;               /* the cores are asked for too */
  unsigned core_mhz;       /* the slowest one's, at the last look */
  int gpu_ours, low;       /* we asked for the graphics; looks in a row that found it back where it was */
  unsigned again, steady;
};
enum { CLK_NOTHING, CLK_FASTER, CLK_ASKED_AGAIN, CLK_LEFT, CLK_BACK, CLK_NO_ANSWER };

static inline int clk_look(struct clk *c, const struct clk_io *io, unsigned slow[1]) {
  unsigned g, least = 0xffffffffu;
  *slow = 0;
  if (io->gpu(&g) != 0 || g < CLK_GPU_LOW || g > CLK_GPU_HIGH)
    return -1;
  for (unsigned i = 0; i < CLK_CORES; i++) {
    unsigned s, m;
    if (io->core(i, &s, &m) != 0 || s > CLK_STATE_MOST || m < 400 || m > 4000)
      return -1;
    if (s)
      *slow |= 1u << i;
    least = m < least ? m : least;
  }
  c->gpu = g, c->core_mhz = least;
  return 0;
}
static inline int clk_cores(const struct clk_io *io, unsigned which) {
  for (unsigned i = 0; i < CLK_CORES; i++)
    if (which >> i & 1 && io->core_set(i, 0) != 0)
      return -1;
  return 0;
}
/* The graphics back where they were. A core's own state can't be asked for again (the driver makes the next slower one of
 * it), so the cores stay fast until the console sets them itself, which it does when the game closes. */
static inline void clk_back(struct clk *c, const struct clk_io *io) {
  if (c->gpu_ours)
    io->gpu_set(c->was_gpu);
  c->gpu_ours = 0;
}

/* One look, every 2 s while the game runs; on: the player's setting. */
static inline int clk_step(struct clk *c, const struct clk_io *io, int on) {
  unsigned slow;
  if (!on) {
    const int had = c->began && !c->over && (c->gpu_ours || c->cores);
    clk_back(c, io);
    memset(c, 0, sizeof *c);
    return had ? CLK_BACK : CLK_NOTHING;
  }
  if (c->over)
    return CLK_NOTHING;
  if (clk_look(c, io, &slow) != 0) {
    if (c->began) /* one bad answer in the middle of a game says nothing */
      return CLK_NOTHING;
    c->over = 1;
    return CLK_NO_ANSWER;
  }
  if (!c->began) {
    c->began = 1, c->was_gpu = c->gpu;
    if (c->gpu < CLK_GPU_MHZ) {
      if (io->gpu_set(CLK_GPU_MHZ) != 0) {
        c->over = 1;
        return CLK_NO_ANSWER;
      }
      c->gpu_ours = 1;
    }
    if (clk_cores(io, slow) != 0) { /* the graphics alone, then: the cores aren't asked for again */
      c->cores = 0;
      return c->gpu_ours ? CLK_FASTER : CLK_NOTHING;
    }
    c->cores = 1;
    return c->gpu_ours || slow ? CLK_FASTER : CLK_NOTHING;
  }
  /* The console puts its own back at times (the PS button's menu, a system window). A little under what was asked for is
   * the console minding its temperature: that is left alone. */
  c->low = c->gpu_ours && c->gpu <= c->was_gpu ? c->low + 1 : 0;
  slow = c->cores ? slow : 0;
  if (c->low < 2 && !slow) {
    if (!c->low && ++c->steady >= CLK_STEADY)
      c->again = c->steady = 0;
    return CLK_NOTHING;
  }
  c->steady = 0;
  if (++c->again > CLK_AGAIN_MOST) {
    c->over = 1;
    return CLK_LEFT;
  }
  int bad = 0;
  if (c->low >= 2)
    bad = io->gpu_set(CLK_GPU_MHZ) != 0, c->low = 0;
  bad |= clk_cores(io, slow) != 0;
  if (bad) {
    c->over = 1;
    return CLK_LEFT;
  }
  return CLK_ASKED_AGAIN;
}
/* The game is gone, or this TGOVR gives it up: what we asked for doesn't outlive it. The console sets the clocks for what
 * comes next by itself; the graphics are put back only where they still stand as we asked. */
static inline int clk_end(struct clk *c, const struct clk_io *io) {
  unsigned g;
  const int ours = c->gpu_ours && io->gpu(&g) == 0 && g > c->was_gpu;
  if (ours)
    clk_back(c, io);
  memset(c, 0, sizeof *c);
  return ours;
}
#endif
