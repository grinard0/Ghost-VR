/* The console's clocks for a PS4 game (core/clocks.h, ps4/payload/clocks.c) on a simulated /dev/mp1 that answers as the
 * real one did on 14.23 (12-28: 1800 MHz, core 0 at 3200 and the others at 2560; 2200 and eight times 3200 after asking).
 * SPDX-License-Identifier: GPL-3.0-only */
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static struct { unsigned gpu, state[8]; int there, opens, sets, core_sets, deny_gpu, deny_core, silent, held; } M;
static char g_said[4096];
static int g_n, g_bad;
#define CHECK(c) (g_n++, (c) ? 0 : (g_bad++, printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c)))

static int fake_open(const char *p, int how) { (void)how; return strcmp(p, "/dev/mp1") || !M.there ? -1 : (M.opens++, M.held++, 7); }
static int fake_close(int fd) { M.held--; return fd == 7 ? 0 : -1; }
static int fake_ioctl(int fd, unsigned long what, void *at) {
  uint32_t *v = at;
  if (fd != 7 || M.silent)
    return -1;
  switch (what) {
  case 0x406cae01ul: memset(v, 0, 27 * 4), v[21] = M.gpu; return 0;
  case 0x8004ae17ul: M.sets++; if (M.deny_gpu) return -1; M.gpu = v[0]; return 0;
  case 0xc00cae1eul: if (v[0] > 7) return -1; v[1] = M.state[v[0]], v[2] = v[1] ? 2560 : 3200; return 0;
  case 0x8008ae1dul:
    M.core_sets++;
    if (M.deny_core) return -1;
    for (int i = 0; i < 8; i++) if (v[0] >> i & 1) M.state[i] = v[1] ? v[1] + 1 : 0; /* as the driver does it */
    return 0;
  }
  return -1;
}
__attribute__((format(printf, 1, 2))) void say(const char *fmt, ...) {
  va_list a; va_start(a, fmt);
  const size_t n = strlen(g_said);
  vsnprintf(g_said + n, sizeof g_said - n, fmt, a);
  strncat(g_said, "\n", sizeof g_said - strlen(g_said) - 1);
  va_end(a);
}
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#define open fake_open
#define close fake_close
#define ioctl fake_ioctl
#include "../../ps4/payload/clocks.c"

static void console(void) { /* a PS4 game has just started */
  memset(&M, 0, sizeof M);
  M.gpu = 1800, M.there = 1;
  for (int i = 1; i < 8; i++) M.state[i] = 1;
  g_said[0] = 0;
}
static int fast(void) { int n = 0; for (int i = 0; i < 8; i++) n += !M.state[i]; return n; }
static int g_kept; /* how often the player would be told that the console keeps its own */
static void ticks(int n, int on) { while (n--) g_kept += clocks_tick(on); }

int main(void) {
  /* a game, start to end */
  console();
  clocks_tick(1);
  CHECK(M.gpu == 2200 && fast() == 8 && M.sets == 1 && M.core_sets == 7 && !M.held);
  CHECK(strstr(g_said, "clocks: graphics 1800 -> 2200 MHz, the slowest core 2560 -> 3200 MHz\n"));
  ticks(500, 1);
  CHECK(M.sets == 1 && M.core_sets == 7); /* asked once, not every 2 s */
  clocks_end();
  CHECK(M.gpu == 1800 && strstr(g_said, "back at the console's own") && !M.held);
  /* the next game begins from what it finds */
  M.gpu = 1800, M.state[3] = 1;
  clocks_tick(1);
  CHECK(M.gpu == 2200 && fast() == 8);
  /* the console sets its own while the game runs: one odd look is nothing, two are */
  M.gpu = 1800, clocks_tick(1);
  CHECK(M.gpu == 1800);
  clocks_tick(1);
  CHECK(M.gpu == 2200);
  M.state[5] = 2, clocks_tick(1);
  CHECK(fast() == 8);
  /* a little less than asked for is the console minding its temperature */
  int sets = M.sets;
  M.gpu = 2090, ticks(50, 1);
  CHECK(M.gpu == 2090 && M.sets == sets);
  /* the console closed the game itself and set the clocks for what comes next: not touched */
  M.gpu = 1500, sets = M.sets, clocks_end();
  CHECK(M.gpu == 1500 && M.sets == sets);

  /* something that wants its own every time: left alone after CLK_AGAIN_MOST */
  console();
  int asked = 0;
  for (int i = 0; i < 200; i++) { M.gpu = 1800; sets = M.sets; g_kept += clocks_tick(1); asked += M.sets != sets; }
  CHECK(asked == 1 + CLK_AGAIN_MOST && g_kept == 1 && strstr(g_said, "left at those"));
  clocks_end();
  /* once in a while (the PS button's menu) is no reason to give up */
  console(), clocks_tick(1);
  for (int k = 0; k < 40; k++) { M.gpu = 1800; ticks(2, 1); CHECK(M.gpu == 2200); ticks(CLK_STEADY + 1, 1); }
  CHECK(!strstr(g_said, "left at those"));
  clocks_end();

  /* the player's setting, off and on in a running game */
  console(), clocks_tick(0);
  CHECK(!M.opens && !M.sets);
  clocks_tick(1), clocks_tick(0);
  CHECK(M.gpu == 1800 && strstr(g_said, "the game's setting"));
  sets = M.sets, ticks(5, 0);
  CHECK(M.sets == sets);
  clocks_tick(1);
  CHECK(M.gpu == 2200);
  clocks_end();

  /* a console that is already as fast (a PS5 Pro, another payload): nothing asked, nothing put back */
  console(), M.gpu = 2350, memset(M.state, 0, sizeof M.state);
  ticks(20, 1), clocks_end();
  CHECK(M.gpu == 2350 && !M.sets && !M.core_sets && !g_said[0]);
  /* only the cores are slow */
  console(), M.gpu = 2300, clocks_tick(1);
  CHECK(M.gpu == 2300 && !M.sets && fast() == 8);
  clocks_end();
  CHECK(M.gpu == 2300 && !M.sets);

  /* no driver, a driver that refuses or talks nonsense: said once, the game runs on */
  g_kept = 0;
  console(), M.there = 0, ticks(30, 1), clocks_end();
  CHECK(!M.held && g_kept == 1 && strstr(g_said, "doesn't open") == strrchr(g_said, '\n') - strlen("doesn't open: the game runs at its usual ones"));
  console(), M.silent = 1, ticks(30, 1), clocks_end();
  CHECK(!M.sets && g_kept == 2 && strstr(g_said, "doesn't answer") && !strchr(strchr(g_said, '\n') + 1, '\n'));
  console(), M.gpu = 9, ticks(30, 1), clocks_end();
  CHECK(!M.sets && M.gpu == 9);
  console(), M.deny_gpu = 1, ticks(30, 1), clocks_end();
  CHECK(M.sets == 1 && fast() == 1 && strstr(g_said, "doesn't answer"));
  console(), M.deny_core = 1, ticks(30, 1);
  CHECK(M.gpu == 2200 && M.core_sets == 1 && strstr(g_said, "not every core took it"));
  clocks_end();
  CHECK(M.gpu == 1800);
  /* a bad answer in the middle of a game */
  console(), clocks_tick(1), M.silent = 1, ticks(3, 1), M.silent = 0, ticks(3, 1);
  CHECK(M.gpu == 2200 && M.sets == 1);
  clocks_end();
  CHECK(g_kept == 4); /* and never for a console that takes them */
  for (unsigned i = 0; i < 1; i++) CHECK(CLK_GPU_MHZ == 2200); /* a standard PS5's limit (NeoEnabler) */
  printf("the console's clocks: %d checks, %d failed\n", g_n, g_bad);
  return g_bad != 0;
}
