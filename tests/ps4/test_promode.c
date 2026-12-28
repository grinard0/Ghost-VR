/* A game started once more as on a PS4 Pro (ps4/payload/promode.c), on a simulated console: its list of titles is a real
 * SQLite file with the console's own layout and made-up rows, and its start reads the mark from there as ShellCore does.
 * SPDX-License-Identifier: GPL-3.0-only */
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

static char g_list[512], g_note[512], g_said[8192];
static int g_n, g_bad;
#define CHECK(c) (g_n++, (c) ? 0 : (g_bad++, printf("FAIL %s:%d %s\n%s", __FILE__, __LINE__, #c, g_said)))
__attribute__((format(printf, 1, 2))) void say(const char *fmt, ...) {
  va_list a; va_start(a, fmt);
  const size_t n = strlen(g_said);
  vsnprintf(g_said + n, sizeof g_said - n, fmt, a);
  strncat(g_said, "\n", sizeof g_said - strlen(g_said) - 1);
  va_end(a);
}

/* the console */
static struct {
  int pid, app, next, attr;         /* the game: its process (-1: none), its mark */
  int kills, starts, waits;         /* waits: sleeps so far */
  int ends_after, there_after;      /* sleeps from the close to the end, from the start to the process */
  int end_at, there_at;
  int refuse_kill, refuse_start, deaf /* starts it without looking at the list */, no_user;
  int marked_at_start, busy_until;
  int driver;                       /* the game has a Pro's graphics driver */
} C;
static long long in_list(const char *tid);
static void lock_list(int on);
static void step(void) {
  C.waits++;
  if (C.end_at && C.waits >= C.end_at) C.pid = -1, C.app = -1, C.end_at = 0;
  if (C.there_at && C.waits >= C.there_at) C.pid = C.next++, C.app = 77, C.there_at = 0;
  if (C.busy_until && C.waits >= C.busy_until) lock_list(0), C.busy_until = 0;
}
static int fake_kill(pid_t p, int s) { (void)s; if (p == C.pid) return 0; errno = ESRCH; return -1; }
static int fake_usleep(useconds_t us) { (void)us; step(); return 0; }
static unsigned fake_sleep(unsigned s) { (void)s; step(); return 0; }
int sceKernelGetAppInfo(pid_t pid, void *at) {
  uint8_t *i = at;
  if (pid == 5) { memcpy(i + 0x10, "PPSA99058", 9); return 0; } /* another title's program */
  if (pid != C.pid) return -1;
  memcpy(i + 0x10, "CUSA00003", 9), memcpy(i + 0x28, &C.attr, 4);
  return 0;
}
int kernel_dynlib_handle(pid_t pid, const char *name, uint32_t *h) {
  (void)h;
  return pid == C.pid && C.driver && !strcmp(name, "libSceGnmDriverForNeoMode.sprx") ? 0 : -1;
}
int sceLncUtilGetAppId(const char *t) { return strcmp(t, "CUSA00003") || C.app < 0 ? (int)0x80940005 : C.app; }
int sceLncUtilKillApp(uint32_t a) {
  C.kills++;
  if ((int)a != C.app || C.refuse_kill) return -1;
  C.end_at = C.waits + C.ends_after;
  return 0;
}
struct lnc_param;
int sceLncUtilLaunchApp(const char *t, const char **v, struct lnc_param *p) {
  uint32_t head[2];
  (void)v;
  memcpy(head, p, 8);
  C.starts++;
  if (strcmp(t, "CUSA00003") || head[0] != 32 || head[1] != 0x18bf || C.pid >= 0) return -1;
  if (C.refuse_start-- > 0) return (int)0x80940010;
  C.refuse_start = 0;
  C.marked_at_start = (in_list(t) & 0x800000) != 0;
  C.attr = C.deaf ? 2 : (int)in_list(t);
  C.there_at = C.waits + C.there_after;
  return 77;
}
int sceUserServiceInitialize(void *p) { (void)p; return 0; }
int sceUserServiceGetForegroundUser(int *u) { *u = 0x18bf; return C.no_user ? -1 : 0; }
static int fake_sysctl(int *mib, u_int n, void *out, size_t *size, void *a, size_t b) {
  (void)n, (void)a, (void)b;
  uint8_t *o = out;
  const int pids[3] = {5, C.pid, 9};
  const char *names[3] = {"eboot.bin", "eboot.bin", "SceShellCore"};
  size_t at = 0;
  if (mib[2] != 8) return -1;
  for (int i = 0; i < 3; i++) {
    if (pids[i] < 0) continue;
    const int one = 1088;
    memset(o + at, 0, one), memcpy(o + at, &one, 4), memcpy(o + at + 72, &pids[i], 4), strcpy((char *)o + at + 447, names[i]);
    at += one;
  }
  *size = at;
  return 0;
}

#define PRO_LIST g_list
#define PRO_NOTE g_note
#define kill fake_kill
#define usleep fake_usleep
#define sleep fake_sleep
#define sysctl fake_sysctl
#include "../../ps4/payload/promode.c"
#undef kill
#undef usleep
#undef sleep
#undef sysctl

static sqlite3 *g_other;
static void sql(const char *text) {
  sqlite3 *db;
  char *why = NULL;
  sqlite3_initialize();
  sqlite3_open(g_list, &db);
  if (sqlite3_exec(db, text, NULL, NULL, &why)) printf("sql: %s\n", why), g_bad++;
  sqlite3_close(db);
}
static long long number(const char *text) {
  sqlite3 *db;
  sqlite3_stmt *q;
  long long v = -99;
  sqlite3_open_v2(g_list, &db, SQLITE_OPEN_READONLY, NULL);
  if (sqlite3_prepare_v2(db, text, -1, &q, NULL) == SQLITE_OK && sqlite3_step(q) == SQLITE_ROW) v = sqlite3_column_int64(q, 0);
  sqlite3_finalize(q), sqlite3_close(db);
  return v;
}
static long long in_list(const char *tid) {
  char t[200];
  snprintf(t, sizeof t, "SELECT val FROM tbl_appinfo WHERE titleId='%s' AND key='ATTRIBUTE'", tid);
  return number(t);
}
static void lock_list(int on) { /* the console in the middle of writing */
  if (on) sqlite3_open(g_list, &g_other), sqlite3_exec(g_other, "BEGIN EXCLUSIVE", NULL, NULL, NULL);
  else sqlite3_exec(g_other, "COMMIT", NULL, NULL, NULL), sqlite3_close(g_other), g_other = NULL;
}
static long long sum(void) { return number("SELECT count(*)*1000000007+total(val) FROM tbl_appinfo WHERE typeof(val)='integer'"); }
static int noted(void) { return access(g_note, F_OK) == 0; }

static void console(void) {
  remove(g_list), remove(g_note);
  sql("CREATE TABLE tbl_version(category TEXT NOT NULL,status INT,PRIMARY KEY(category));"
      "CREATE TABLE tbl_appinfo(titleId TEXT NOT NULL,metaDataId TEXT,key INT NOT NULL,val,PRIMARY KEY(titleId, metaDataId, key));"
      "INSERT INTO tbl_appinfo VALUES('CUSA00003','prior:internal:0','ATTRIBUTE',2),('CUSA00003','prior:internal:0','ATTRIBUTE2',0),"
      "('CUSA00003','prior:internal:0','TITLE','A race'),('CUSA08519','prior:internal:0','ATTRIBUTE',545259522);"
      "WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM n WHERE i<4000) INSERT INTO tbl_appinfo SELECT printf('CUSA%05d',20000+i),"
      "'prior:internal:0','ATTRIBUTE',i FROM n;");
  memset(&C, 0, sizeof C);
  C.pid = 100, C.app = 41, C.next = 101, C.attr = 2, C.ends_after = 20, C.there_after = 30;
  g_said[0] = 0;
}

/* what is remembered until TGOVR is loaded anew: a run of its own for each */
static int end(void) { printf("promode: %d checks, %d failed\n", g_n, g_bad); return g_bad != 0; }
static int once(char what) {
  console();
  if (what == 'd') { /* it starts the game without the mark: played like that, and not closed again */
    C.deaf = 1;
    CHECK(pro_restart(100, "CUSA00003") == 1 && C.pid == 101 && pro_is(101) == 0 && in_list("CUSA00003") == 2 && !noted());
    CHECK(pro_restart(101, "CUSA00003") == 0 && C.kills == 1 && C.starts == 1);
    CHECK(pro_restart(101, "CUSA00003") == 0 && C.kills == 1);
  } else if (what == 'c') { /* it can't run like that: closed, and the player's next start is left as it is */
    CHECK(pro_restart(100, "CUSA00003") == 1 && pro_ours(101));
    pro_close(101, "CUSA00003");
    CHECK(C.kills == 2);
    C.pid = 300, C.app = 50, C.attr = 2, C.end_at = 0;
    CHECK(pro_restart(300, "CUSA00003") == 0 && C.kills == 2 && !pro_ours(300) && in_list("CUSA00003") == 2);
  } else { /* the game doesn't close: it goes on, nothing is marked, and it isn't tried again */
    C.refuse_kill = 1;
    CHECK(pro_restart(100, "CUSA00003") == 0 && C.pid == 100 && !C.starts && in_list("CUSA00003") == 2 && !noted());
    CHECK(pro_restart(100, "CUSA00003") == 0 && C.kills == 1);
  }
  return end();
}

int main(int argc, char **argv) {
  snprintf(g_list, sizeof g_list, "%s/appinfo.db", argc > 1 ? argv[1] : ".");
  snprintf(g_note, sizeof g_note, "%s/promode.txt", argc > 1 ? argv[1] : ".");

  if (argc > 2) return once(argv[2][0]);

  /* the usual case: closed, marked, started, unmarked */
  console();
  const long long before = sum();
  CHECK(pro_is(100) == 0 && pro_is(4444) == -1);
  CHECK(pro_restart(100, "CUSA00003") == 1);
  CHECK(C.kills == 1 && C.starts == 1 && C.marked_at_start && C.pid == 101 && pro_is(101) == 1);
  CHECK(in_list("CUSA00003") == 2 && sum() == before && !noted());
  CHECK(number("SELECT count(*) FROM pragma_integrity_check WHERE integrity_check='ok'") == 1);
  CHECK(strstr(g_said, "pid 101") && strstr(g_said, "as on a PS4 Pro\n"));
  CHECK(pro_ours(101) && !pro_ours(100) && !pro_ours(-1));
  C.attr = 2, C.driver = 1; /* the mark isn't where it was looked for, but the game has a Pro's driver */
  CHECK(pro_is(101) == 1 && pro_is(100) == -1);
  C.driver = 0;
  /* the player closes it and starts it again: once more */
  C.pid = 200, C.next = 201, C.app = 42, C.attr = 2;
  CHECK(pro_restart(200, "CUSA00003") == 1 && pro_is(C.pid) == 1 && in_list("CUSA00003") == 2);

  /* the list is busy as it is marked, and as it is put back: the note keeps what it held */
  console();
  C.there_after = 1;
  lock_list(1);
  CHECK(list_set("CUSA00003", 2, 2 | PRO_BIT) == -1 && strstr(g_said, "isn't written"));
  lock_list(0);
  CHECK(note_write("CUSA00003", 2) == 0 && list_set("CUSA00003", 2, 2 | PRO_BIT) == 0 && in_list("CUSA00003") == 0x800002);
  lock_list(1), pro_heal();
  CHECK(noted());
  lock_list(0), pro_heal();
  CHECK(!noted() && in_list("CUSA00003") == 2 && strstr(g_said, "is unmarked again"));
  /* nothing to heal; a note with nonsense; the list changed meanwhile (the game was updated): left alone */
  pro_heal();
  FILE *f = fopen(g_note, "w"); fputs("what", f), fclose(f);
  pro_heal();
  CHECK(!noted() && in_list("CUSA00003") == 2);
  note_write("CUSA00003", 2), sql("UPDATE tbl_appinfo SET val=6 WHERE titleId='CUSA00003' AND key='ATTRIBUTE'"), pro_heal();
  CHECK(!noted() && in_list("CUSA00003") == 6);

  /* no row, two rows, a text, marked already: not touched, not closed */
  console();
  sql("DELETE FROM tbl_appinfo WHERE titleId='CUSA00003' AND key='ATTRIBUTE'");
  CHECK(pro_restart(100, "CUSA00003") == 0 && !C.kills);
  sql("INSERT INTO tbl_appinfo VALUES('CUSA00003','prior:internal:0','ATTRIBUTE','2')");
  CHECK(pro_restart(100, "CUSA00003") == 0 && !C.kills);
  console();
  sql("INSERT INTO tbl_appinfo VALUES('CUSA00003','prior:external:0','ATTRIBUTE',2)");
  CHECK(pro_restart(100, "CUSA00003") == 0 && !C.kills);
  console();
  sql("UPDATE tbl_appinfo SET val=8388610 WHERE titleId='CUSA00003' AND key='ATTRIBUTE'");
  CHECK(pro_restart(100, "CUSA00003") == 0 && !C.kills && !noted() && in_list("CUSA00003") == 8388610);
  /* no list, no player, a note that can't be written */
  console();
  remove(g_list);
  CHECK(pro_restart(100, "CUSA00003") == 0 && !C.kills);
  console();
  C.no_user = 1;
  CHECK(pro_restart(100, "CUSA00003") == 0 && !C.kills);
  console();
  { char keep[512]; strcpy(keep, g_note), strcpy(g_note, "/nowhere/at/all");
    CHECK(pro_restart(100, "CUSA00003") == 0 && !C.kills); strcpy(g_note, keep); }

  /* the console is slow to start it: asked again */
  console();
  C.refuse_start = 2;
  CHECK(pro_restart(100, "CUSA00003") == 1 && C.starts == 3 && pro_is(C.pid) == 1 && in_list("CUSA00003") == 2);
  /* it never starts it: the list is as it was, and the player's own start isn't closed again */
  console();
  C.refuse_start = 9;
  CHECK(pro_restart(100, "CUSA00003") == 1 && C.pid < 0 && in_list("CUSA00003") == 2 && !noted() && strstr(g_said, "not there"));
  C.pid = 300, C.app = 50, C.attr = 2, C.kills = 0;
  CHECK(pro_restart(300, "CUSA00003") == 0 && !C.kills);
  CHECK(pro_restart(300, "CUSA00003") == 0 && !C.kills);

  return end();
}
