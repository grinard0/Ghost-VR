/* A PS4 game without the PS4 Pro mark gets 18 of this console's 36 graphics units. The mark is a bit of ATTRIBUTE in the
 * game's param.sfo; what the console goes by at a start is its copy in its list of titles, appinfo.db (ShellCore's
 * getAppInfoFromDB asks that file at every start, FW 14.23). NeoEnabler sets the bit in ShellCore's answer (gasb07;
 * github.com/gasb07/NeoEnabler, GPL-3.0-only: the bit, and that a game then really runs as on a Pro, are its findings).
 * Here nothing of the system is patched: the bit goes into the list, the game is started, and the list is put back the
 * moment its process is there.
 *
 * A marked title that is started without TGOVR would run in a mode its picture isn't made for. So what the list held is
 * written down first (PRO_NOTE), and taken from there after a start that was cut short.
 * SPDX-License-Identifier: GPL-3.0-only */
#include "promode.h"
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>
#include "sqlite/sqlite3.h"

void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#ifndef PRO_LIST
#define PRO_LIST "/system_data/priv/mms/appinfo.db"
#define PRO_NOTE "/data/tgovr/promode.txt"
#endif
#define PRO_BIT 0x800000ll
#define PRO_WAIT_LIST_MS 3000 /* the console writes in the same file as a game starts or ends */
#define PRO_WAIT_END_MS 30000
#define PRO_WAIT_START_MS 30000
#define PRO_POLL_MS 50

struct lnc_param { uint32_t size, user_id, app_opt; uint64_t crash_report; uint32_t check_flag; };
int sceKernelGetAppInfo(pid_t pid, void *info);
int kernel_dynlib_handle(pid_t pid, const char *name, uint32_t *handle);
int sceLncUtilGetAppId(const char *tid);
int sceLncUtilKillApp(uint32_t app);
int sceLncUtilLaunchApp(const char *tid, const char **argv, struct lnc_param *p);
int sceUserServiceInitialize(void *);
int sceUserServiceGetForegroundUser(int *user);

/* -- the list ---------------------------------------------------------------------------------------------------- */
static sqlite3 *list_open(int how) {
  sqlite3 *db = NULL;
  static int up;
  if (!up && sqlite3_initialize() != SQLITE_OK)
    return NULL;
  up = 1;
  if (sqlite3_open_v2(PRO_LIST, &db, how, NULL) != SQLITE_OK) {
    say("promode: the console's list of titles doesn't open: %s", db ? sqlite3_errmsg(db) : "no memory");
    sqlite3_close(db);
    return NULL;
  }
  sqlite3_busy_timeout(db, PRO_WAIT_LIST_MS);
  return db;
}

/* one number of one title, only when there is exactly one such row and it holds a number: 0, or -1 */
static int list_get(sqlite3 *db, const char *tid, long long *v) {
  sqlite3_stmt *q = NULL;
  int rows = 0, ok = 1;
  if (sqlite3_prepare_v2(db, "SELECT val FROM tbl_appinfo WHERE titleId=?1 AND key='ATTRIBUTE'", -1, &q, NULL) != SQLITE_OK)
    return -1;
  sqlite3_bind_text(q, 1, tid, -1, SQLITE_STATIC);
  int rc;
  while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
    rows++;
    ok &= sqlite3_column_type(q, 0) == SQLITE_INTEGER;
    *v = sqlite3_column_int64(q, 0);
  }
  sqlite3_finalize(q);
  return rc == SQLITE_DONE && rows == 1 && ok ? 0 : -1;
}

/* from `was` to `now`, and only from there: 0 done, 1 it held something else, -1 not written */
static int list_set(const char *tid, long long was, long long now) {
  sqlite3 *db = list_open(SQLITE_OPEN_READWRITE);
  sqlite3_stmt *q = NULL;
  int r = -1;
  if (!db)
    return -1;
  if (sqlite3_prepare_v2(db, "UPDATE tbl_appinfo SET val=?1 WHERE titleId=?2 AND key='ATTRIBUTE' AND val=?3", -1, &q, NULL) ==
      SQLITE_OK) {
    sqlite3_bind_int64(q, 1, now);
    sqlite3_bind_text(q, 2, tid, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 3, was);
    if (sqlite3_step(q) == SQLITE_DONE)
      r = sqlite3_changes(db) == 1 ? 0 : 1;
  }
  if (r < 0)
    say("promode: the console's list of titles isn't written: %s", sqlite3_errmsg(db));
  sqlite3_finalize(q);
  sqlite3_close(db);
  return r;
}

/* -- the note ---------------------------------------------------------------------------------------------------- */
static int note_write(const char *tid, long long was) {
  char part[600];
  snprintf(part, sizeof part, "%s.new", PRO_NOTE);
  FILE *f = fopen(part, "w");
  if (!f)
    return -1;
  const int ok = fprintf(f, "%s %lld\n", tid, was) > 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
  return fclose(f) == 0 && ok && rename(part, PRO_NOTE) == 0 ? 0 : -1;
}

void pro_heal(void) {
  char tid[16] = "";
  long long was = 0;
  FILE *f = fopen(PRO_NOTE, "r");
  if (!f)
    return;
  const int n = fscanf(f, "%15s %lld", tid, &was);
  fclose(f);
  if (n == 2 && strlen(tid) == 9 && !(was & PRO_BIT)) {
    const int r = list_set(tid, was | PRO_BIT, was);
    if (r < 0)
      return; /* the note stays, for the next time */
    if (r == 0)
      say("promode: %s is unmarked again", tid);
  }
  unlink(PRO_NOTE);
}

/* -- the start --------------------------------------------------------------------------------------------------- */
#define PRO_ATTRIBUTE 0x28 /* in the kernel's app info, as NeoEnabler has it (manager.c app_info_t) */
int pro_is(pid_t pid) {
  uint8_t info[0x80] = {0};
  uint32_t a, h = 0;
  if (kernel_dynlib_handle(pid, "libSceGnmDriverForNeoMode.sprx", &h) == 0)
    return 1; /* a Pro's own graphics driver */
  if (sceKernelGetAppInfo(pid, info) != 0)
    return -1;
  memcpy(&a, info + PRO_ATTRIBUTE, 4);
  return (a & PRO_BIT) != 0;
}

static pid_t g_ours = -1;
int pro_ours(pid_t pid) { return pid >= 0 && pid == g_ours; }

/* the title's own program, other than `not`: its process, or -1 */
static pid_t running(const char *tid, pid_t not) {
  static uint8_t buf[1 << 20];
  int mib[4] = {1, 14, 8, 0};
  size_t size = sizeof buf;
  if (sysctl(mib, 4, buf, &size, NULL, 0) != 0)
    return -1;
  for (uint8_t *p = buf; p + 460 < buf + size;) {
    int one;
    pid_t pid;
    uint8_t info[0x80] = {0};
    memcpy(&one, p, 4), memcpy(&pid, p + 72, 4);
    if (one <= 0)
      break;
    if (pid != not && !strcmp((const char *)p + 447, "eboot.bin") && sceKernelGetAppInfo(pid, info) == 0 &&
        !memcmp(info + 0x10, tid, 9))
      return pid;
    p += one;
  }
  return -1;
}

static char never[16]; /* it was tried, and the console started it as before: not again until TGOVR is loaded anew */
void pro_close(pid_t pid, const char *tid) {
  const int app = sceLncUtilGetAppId(tid);
  snprintf(never, sizeof never, "%s", tid);
  if (app < 0 || sceLncUtilKillApp((uint32_t)app) != 0)
    kill(pid, SIGKILL);
}

int pro_restart(pid_t pid, const char *tid) {
  static char tried[16];
  long long was = 0;
  if (!strcmp(never, tid))
    return 0;
  if (!strcmp(tried, tid)) { /* the one started below, and it isn't in Pro mode */
    memcpy(never, tried, sizeof never);
    say("promode: the console started %s as before, so it is played like that", tid);
    return 0;
  }
  sqlite3 *db = list_open(SQLITE_OPEN_READONLY);
  if (!db)
    return 0;
  const int found = list_get(db, tid, &was);
  sqlite3_close(db);
  if (found != 0 || was & PRO_BIT) {
    say("promode: the console's list of titles %s for %s: it is played as it is",
        found != 0 ? "has no one ATTRIBUTE" : "has the mark already", tid);
    return 0;
  }
  const int app = sceLncUtilGetAppId(tid);
  int user = -1;
  sceUserServiceInitialize(NULL);
  if (app < 0 || sceUserServiceGetForegroundUser(&user) != 0) {
    say("promode: the console names no app or no player for %s (0x%x, %d): it is played as it is", tid, (unsigned)app, user);
    return 0;
  }
  if (note_write(tid, was) != 0) {
    say("promode: can't write %s (errno %d): %s is played as it is", PRO_NOTE, errno, tid);
    return 0;
  }
  say("promode: %s starts once more, as on a PS4 Pro", tid);
  const int killed = sceLncUtilKillApp((uint32_t)app);
  int ms = 0;
  while ((kill(pid, 0) == 0 || sceLncUtilGetAppId(tid) >= 0) && ms < PRO_WAIT_END_MS)
    usleep(PRO_POLL_MS * 1000), ms += PRO_POLL_MS;
  if (ms >= PRO_WAIT_END_MS) {
    say("promode: it didn't close (0x%x)", (unsigned)killed);
    memcpy(never, tid, 10);
    unlink(PRO_NOTE);
    return kill(pid, 0) != 0;
  }
  usleep(500000);
  memcpy(tried, tid, 10);
  const int marked = list_set(tid, was, was | PRO_BIT);
  int rc = -1;
  pid_t next = -1;
  for (int k = 0; k < 3 && rc < 0; k++) {
    struct lnc_param p = {sizeof p, (uint32_t)user, 0, 0, 0};
    if (k)
      sleep(2);
    rc = sceLncUtilLaunchApp(tid, NULL, &p);
  }
  for (ms = 0; rc >= 0 && (next = running(tid, pid)) < 0 && ms < PRO_WAIT_START_MS; ms += PRO_POLL_MS)
    usleep(PRO_POLL_MS * 1000);
  pro_heal();
  g_ours = marked == 0 ? next : -1;
  say("promode: marked %d, started 0x%x, pid %d after %d ms: %s", marked, (unsigned)rc, next, ms,
      next < 0 ? "not there" : pro_is(next) == 1 ? "as on a PS4 Pro" : "not as on a PS4 Pro");
  if (next >= 0 && pro_is(next) == 1)
    tried[0] = 0; /* the player's next start may be made one again */
  return 1;
}
