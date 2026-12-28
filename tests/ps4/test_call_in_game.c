// SPDX-License-Identifier: GPL-3.0-or-later
// The payload's call into a stopped game (main.c call_in_game4, extracted by run.sh) on a simulated process whose threads
// stop as FreeBSD's do: several at the same moment, told one after the other, and what waits untold when the game is let
// go is delivered to it. DRIVECLUB, 12-28: the agent's start made a thread, whose stop came with the return.
// Built twice: OLD is 1.4.1's main.c, which loses the game there.
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int fails, checks;
#define EXPECT(what, cond) do { checks++; if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } } while (0)
static char g_log[1 << 14];
static void say(const char *f, ...) {
  va_list ap;
  size_t n = strlen(g_log);
  va_start(ap, f), vsnprintf(g_log + n, sizeof g_log - n - 2, f, ap), va_end(ap), strcat(g_log, "\n");
}
struct reg { uint64_t r_rax, r_rsi, r_rdx, r_rcx, r_rdi, r_rsp, r_rip; };
static pid_t pt_tid;

#define PID 685
#define ENTRY 0x5f8701b0ull
#define BOOT 0x200d00000ull
enum { MAIN = 101317, OTHER = 101400 };
/* what happens in a round of running: which threads stop in it (the first is told first), and whether the call is over */
struct round { int first, second, over; };
static struct {
  const struct round *k;
  int n, at;
  struct reg r;
  int queue[4], sig[4], waiting; /* stops not told yet */
  int told;                      /* the thread whose stop was told last */
  int hung;
} G;
static void stop(int tid, int sig) { G.queue[G.waiting] = tid, G.sig[G.waiting++] = sig; }
static int pt_getregs(pid_t pid, struct reg *r) { (void)pid; *r = G.r; if (pt_tid == OTHER) r->r_rip = 0x81146587c; return 0; }
static int pt_setregs(pid_t pid, const struct reg *r) { (void)pid; if (pt_tid != OTHER) G.r = *r; return 0; }
static int pt_copyin(pid_t pid, const void *b, uint64_t at, size_t n) { (void)pid, (void)b, (void)at, (void)n; return 0; }
static pid_t pt_event_lwp(pid_t pid) { (void)pid; return G.told; }
static int pt_continue(pid_t pid, int sig) {
  (void)pid, (void)sig;
  if (G.waiting) /* the next one is told at once: nothing has run */
    return 0;
  if (G.at >= G.n) {
    G.hung = 1;
    return 0;
  }
  const struct round k = G.k[G.at++];
  G.r.r_rip = k.over ? 0 : BOOT + (uint64_t)G.at * 16, G.r.r_rax = k.over ? 7 : 99;
  if (k.first)
    stop(k.first, k.over && k.first == MAIN ? SIGSEGV : SIGTRAP);
  if (k.second)
    stop(k.second, k.over && k.second == MAIN ? SIGSEGV : SIGTRAP);
  return 0;
}
static pid_t sim_wait(pid_t pid, int *st, int flags) {
  (void)pid;
  if (!G.waiting) {
    if (flags & WNOHANG)
      return 0;
    G.told = MAIN, *st = W_STOPCODE(SIGSTOP);
    return PID;
  }
  G.told = G.queue[0], *st = W_STOPCODE(G.sig[0]);
  G.waiting--;
  memmove(G.queue, G.queue + 1, sizeof G.queue - 4), memmove(G.sig, G.sig + 1, sizeof G.sig - 4);
  return PID;
}
static int sim_usleep(unsigned us) { (void)us; return 0; }
static int sim_kill(pid_t p, int s) { (void)p, (void)s; return 0; }
#define waitpid sim_wait
#define usleep sim_usleep
#define kill sim_kill
#include "call_in_game_src.inc"

/* let go afterwards: does the game live? */
static long run(const struct round *k, int n, int tid, int *lives) {
  memset(&G, 0, sizeof G), g_log[0] = 0;
  G.k = k, G.n = n, G.told = MAIN, pt_tid = tid;
  G.r.r_rip = ENTRY, G.r.r_rsp = 0x7efa97db8, G.r.r_rax = 5;
  const long rc = call_in_game4(PID, BOOT, 0, 0, 0, 0);
  *lives = 1;
  for (int i = 0; i < G.waiting; i++)
    *lives &= G.sig[i] != SIGSEGV;
  return rc;
}

int main(void) {
  int lives;
  static const struct round plain[] = {{MAIN}, {MAIN}, {MAIN, 0, 1}};
  EXPECT("a plain call returns its value", run(plain, 3, MAIN, &lives) == 7 && lives && G.r.r_rip == ENTRY && G.r.r_rax == 5);
  EXPECT("the same with no thread named", run(plain, 3, 0, &lives) == 7 && lives && G.r.r_rip == ENTRY && pt_tid == 0);
  /* DRIVECLUB's: the new thread stops in the round where the call ends, and is told first */
  static const struct round both[] = {{MAIN}, {OTHER}, {OTHER, MAIN, 1}};
  const long rc = run(both, 3, MAIN, &lives);
#ifdef OLD
  EXPECT("1.4.1 took another thread's stop for the return", !lives);
#else
  EXPECT("another thread's stop with the return: not the return", rc == 7 && lives && G.r.r_rip == ENTRY && pt_tid == MAIN);
  static const struct round after[] = {{MAIN}, {MAIN, OTHER, 1}};
  EXPECT("the return told first", run(after, 2, MAIN, &lives) == 7 && lives && G.r.r_rip == ENTRY);
  static struct round many[401];
  for (int i = 0; i < 400; i++)
    many[i].first = i % 3 ? MAIN : OTHER;
  many[400].first = OTHER, many[400].second = MAIN, many[400].over = 1;
  EXPECT("a start with 400 stops is waited for", run(many, 401, MAIN, &lives) == 7 && lives && G.r.r_rip == ENTRY);
  EXPECT("the log stays short", strlen(g_log) < 500);
  EXPECT("one that never returns: given up, its registers put back", run(plain, 2, MAIN, &lives) == -1 && G.hung && G.r.r_rip == ENTRY);
#endif
  (void)rc;
  printf(fails ? "FAILED: %d of %d\n" : "ok: a call into the stopped game, %2$d checks\n", fails, checks);
  return fails != 0;
}
