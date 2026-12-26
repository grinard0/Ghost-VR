/* TGOVR's cache of hand tracking's library across a firmware update (ps4/payload/prepare.c prepare_hand).
 * ASTRO BOT 732 (13.60, TGOVR 3ddfd2ce): agent.log:457 staged a libSceVrHand.sprx of 2553584 bytes (what
 * 10.40's build fake-signs to; 13.60's makes 1129008), VrHand asked for handCenter_00 with a 3759606-byte
 * buffer (10.x's model size, 13.60's file holds 3964798), the injector answered -2 (:518) and
 * VrHandInitialize failed with 0x8a8700ff (:540). prepare() rebuilt the four libraries after an update (its
 * "prepared" marker names the firmware) but kept any libSceVrHand.sprx already in the cache.
 *
 * The real prepare() runs here against a folder of stand-ins for /system/common/lib (SYS_LIB_DIR "sys",
 * relative to a fresh temporary folder) and a decrypt_self that hands the stand-in's bytes back as the
 * decrypted ELF. Synthetic libraries always; with real decrypted libSceVrHand dumps as arguments (tests/run.sh
 * passes the ones in GVR_FW_DUMPS), each dump whose SHA-256 a profile names also plays "this console's" with
 * another firmware's build left in the cache.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fself.h"
#include "prepare.h"
#include "selfpager.h"

#define PAID 0x3100000000000002ull

static int g_fail, g_checks;
static char g_log[32768];
static size_t g_log_len;

void say(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(g_log + g_log_len, sizeof g_log - g_log_len, fmt, ap);
  va_end(ap);
  if (n > 0 && g_log_len + (size_t)n + 1 < sizeof g_log) {
    g_log_len += (size_t)n;
    g_log[g_log_len++] = '\n';
    g_log[g_log_len] = 0;
  }
}

int kernel_proc_copyout(pid_t pid, intptr_t addr, void *buf, size_t len) {
  (void)pid, (void)addr, (void)buf, (void)len;
  return -1;
}

/* the stand-in's bytes are the decrypted ELF; prepare() munmaps what it gets */
int decrypt_self(int fd, char **out, uint64_t *size) {
  struct stat st;
  if (fstat(fd, &st) != 0 || st.st_size <= 0)
    return DECRYPT_ERROR_IO;
  char *m = mmap(0, (size_t)st.st_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (m == MAP_FAILED)
    return DECRYPT_ERROR_INTERNAL;
  if (pread(fd, m, (size_t)st.st_size, 0) != st.st_size) {
    munmap(m, (size_t)st.st_size);
    return DECRYPT_ERROR_IO;
  }
  *out = m;
  *size = (uint64_t)st.st_size;
  return 0;
}

static void check(int ok, const char *what) {
  g_checks++;
  if (!ok) {
    g_fail++;
    printf("FAIL %s\n", what);
  }
}

/* ---------------------------------------------------------------- files */
static unsigned char *read_all(const char *path, size_t *len) {
  int fd = open(path, O_RDONLY);
  struct stat st;
  if (fd < 0 || fstat(fd, &st) != 0) {
    if (fd >= 0)
      close(fd);
    return 0;
  }
  unsigned char *b = malloc((size_t)st.st_size + 1);
  ssize_t n = b ? pread(fd, b, (size_t)st.st_size, 0) : -1;
  close(fd);
  if (n != st.st_size) {
    free(b);
    return 0;
  }
  *len = (size_t)st.st_size;
  return b;
}

static void write_all(const char *path, const void *b, size_t len) {
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0 || write(fd, b, len) != (ssize_t)len) {
    printf("FAIL can't write %s (errno %d)\n", path, errno);
    exit(1);
  }
  close(fd);
}

static void write_text(const char *path, const char *s) { write_all(path, s, strlen(s)); }

static int exists(const char *path) { return access(path, F_OK) == 0; }

/* what prepare() makes of a decrypted library: ABI 3, fake-signed */
static unsigned char *fake_signed(const unsigned char *elf, size_t len, size_t *out_len) {
  unsigned char *e = malloc(len);
  memcpy(e, elf, len);
  e[8] = 3;
  size_t need = fself_make(e, len, PAID, FSELF_PTYPE_FAKE, 0, 0);
  unsigned char *out = need ? malloc(need) : 0;
  *out_len = out ? fself_make(e, len, PAID, FSELF_PTYPE_FAKE, out, need) : 0;
  free(e);
  return out;
}

static int same_file(const char *path, const unsigned char *b, size_t len) {
  size_t n = 0;
  unsigned char *f = read_all(path, &n);
  int ok = f && n == len && !memcmp(f, b, len);
  free(f);
  return ok;
}

/* a small ELF: header, one PT_LOAD, n bytes of code that differ by seed */
static unsigned char *synth_elf(size_t n, unsigned seed, size_t *len) {
  *len = 64 + 56 + n;
  unsigned char *e = calloc(1, *len);
  memcpy(e, "\x7f" "ELF\x02\x01\x01", 7);
  e[0x10] = 3; /* ET_DYN */
  e[0x12] = 0x3e;
  *(uint64_t *)(e + 0x20) = 64; /* phoff */
  *(uint16_t *)(e + 0x34) = 64;
  *(uint16_t *)(e + 0x36) = 56;
  *(uint16_t *)(e + 0x38) = 1;
  unsigned char *ph = e + 64;
  *(uint32_t *)ph = 1; /* PT_LOAD */
  *(uint32_t *)(ph + 4) = 5;
  *(uint64_t *)(ph + 8) = 120;
  *(uint64_t *)(ph + 0x20) = n;
  *(uint64_t *)(ph + 0x28) = n;
  *(uint64_t *)(ph + 0x30) = 0x4000;
  for (size_t i = 0; i < n; i++)
    e[120 + i] = (unsigned char)(i * 31 + seed * 7 + (i >> 8));
  return e;
}

static void sha_hex(const unsigned char *b, size_t len, char out[65]) {
  uint8_t d[32];
  fself_sha256(b, len, d);
  for (int i = 0; i < 32; i++)
    snprintf(out + 2 * i, 3, "%02x", d[i]);
}

/* ---------------------------------------------------------------- a console */
/* a fresh folder: sys/ (the console's libraries) and out/ (TGOVR's /data/tgovr), whose four libraries,
 * shader and marker are ready for fw, as on 732's console (no "prepare:" building line in its log) */
static char g_root[] = "/tmp/test_prepare_hand.XXXXXX";

static void console(const struct fw_profile *fw) {
  char cmd[128];
  snprintf(cmd, sizeof cmd, "rm -rf sys out");
  if (system(cmd) != 0)
    exit(1);
  mkdir("sys", 0755);
  mkdir("out", 0755);
  mkdir("out/libs", 0755);
  char path[256], mark[96];
  for (int i = 0; i < 4; i++) {
    snprintf(path, sizeof path, "out/libs/%s.sprx", fw->libs[i].name);
    write_text(path, "built before");
  }
  struct gcn_file h = {GCN_MAGIC, 1, 0, 0};
  unsigned char g[sizeof h + 4] = {0};
  memcpy(g, &h, sizeof h);
  write_all("out/hmd2_gcn.bin", g, sizeof g);
  snprintf(mark, sizeof mark, "TGOVR cache v2 FW %s\n", fw->name);
  write_text("out/prepared", mark);
  g_log_len = 0;
  g_log[0] = 0;
}

static int run(const struct fw_profile *fw) {
  g_log_len = 0;
  g_log[0] = 0;
  return prepare("out", fw);
}

#define HAND "out/libs/libSceVrHand.sprx"

/* ---------------------------------------------------------------- synthetic */
static void synthetic(void) {
  size_t now_len, old_len, other_len;
  unsigned char *now = synth_elf(9000, 1, &now_len);       /* this firmware's libSceVrHand */
  unsigned char *old = synth_elf(21000, 2, &old_len);      /* the 10.x build left in the cache */
  unsigned char *other = synth_elf(9000, 3, &other_len);   /* a console library that isn't the profile's */
  char sha[65];
  sha_hex(now, now_len, sha);
  struct fw_profile fw = {
      .version = 0x1360,
      .name = "13.60",
      .libs = {{"libSceAgcDriver", 1, "x"}, {"libSceAgc", 1, "x"}, {"libSceHmd2", 1, "x"},
               {"libSceVrTracker2", 1, "x"}, {"libSceVideoOut", 1, "x"}},
      .hand = {"libSceVrHand", now_len, sha},
  };
  size_t want_len, stale_len;
  unsigned char *want = fake_signed(now, now_len, &want_len);
  unsigned char *stale = fake_signed(old, old_len, &stale_len);
  check(want && stale && want_len != stale_len, "synthetic builds fake-sign");

  /* 732: the console updated from 10.x, its cache rebuilt for 13.60 but for the hand library */
  console(&fw);
  write_all("sys/libSceVrHand.sprx", now, now_len);
  write_all(HAND, stale, stale_len);
  check(run(&fw) == 0, "732: prepare() ready");
  check(same_file(HAND, want, want_len), "732: the cache holds this firmware's libSceVrHand, not 10.x's");
  check(strstr(g_log, "isn't known as FW 13.60's") != 0, "732: the log says the cached one wasn't 13.60's");
  check(exists("out/libs/libSceVrHand.fw"), "732: the marker is written");

  /* the next start keeps it: nothing is decrypted again (the console's file gone would fail a build) */
  unlink("sys/libSceVrHand.sprx");
  check(run(&fw) == 0 && same_file(HAND, want, want_len), "next start: kept");
  check(!strstr(g_log, "built again") && !strstr(g_log, "no hand tracking"), "next start: nothing said, nothing built");

  /* the library swapped behind its marker (another size): built again */
  write_all("sys/libSceVrHand.sprx", now, now_len);
  write_all(HAND, stale, stale_len);
  check(run(&fw) == 0 && same_file(HAND, want, want_len), "a library swapped behind the marker: built again");

  /* a marker another firmware wrote, same size by chance: built again */
  char m[192];
  snprintf(m, sizeof m, "TGOVR hand v1 FW 10.20 %s %ld\n", sha, (long)want_len);
  write_text("out/libs/libSceVrHand.fw", m);
  check(run(&fw) == 0 && same_file(HAND, want, want_len) && strstr(g_log, "FW 10.20"),
        "another firmware's marker: built again, the log names it");

  /* the console's library isn't the profile's: the old one must not stay to be loaded */
  console(&fw);
  write_all("sys/libSceVrHand.sprx", other, other_len);
  write_all(HAND, stale, stale_len);
  check(run(&fw) == 0, "no build: prepare() still ready (hand tracking is optional)");
  check(!exists(HAND) && !exists("out/libs/libSceVrHand.fw"), "no build: no library left in the cache");
  check(strstr(g_log, "no hand tracking") != 0, "no build: the log says no hand tracking");

  /* updated to a firmware without hand tracking: the old library goes */
  struct fw_profile bare = fw;
  bare.name = "10.60";
  bare.hand.name = 0;
  console(&bare);
  write_all(HAND, stale, stale_len);
  check(run(&bare) == 0 && !exists(HAND), "a firmware without hand tracking: another firmware's library taken out");
  check(strstr(g_log, "FW 10.60 has no hand tracking") != 0, "a firmware without hand tracking: said");

  /* a fresh cache: built once, marked */
  console(&fw);
  write_all("sys/libSceVrHand.sprx", now, now_len);
  check(run(&fw) == 0 && same_file(HAND, want, want_len), "fresh: built");
  check(exists("out/libs/libSceVrHand.fw") && !strstr(g_log, "built again"), "fresh: marked, nothing called stale");

  free(now), free(old), free(other), free(want), free(stale);
}

/* ---------------------------------------------------------------- real dumps */
struct dump {
  const char *path;
  unsigned char *elf;
  size_t len;
  const struct fw_profile *fw;
};

static const struct fw_profile *profile_of(const unsigned char *elf, size_t len) {
  char sha[65];
  sha_hex(elf, len, sha);
  for (unsigned v = 0x100; v < 0x2000; v++) {
    const struct fw_profile *p = fw_profile(v);
    if (p && p->version == v && p->hand.name && p->hand.size == len && !strcmp(p->hand.sha256, sha))
      return p;
  }
  return 0;
}

static void real(int argc, char **argv, const char *cwd) {
  struct dump d[16];
  int n = 0;
  for (int i = 1; i < argc && n < 16; i++) {
    char path[1024];
    snprintf(path, sizeof path, "%s%s%s", argv[i][0] == '/' ? "" : cwd, argv[i][0] == '/' ? "" : "/", argv[i]);
    size_t len = 0;
    unsigned char *e = read_all(path, &len);
    const struct fw_profile *p = e && len > 64 && !memcmp(e, "\x7f" "ELF", 4) ? profile_of(e, len) : 0;
    if (!p) {
      free(e);
      continue;
    }
    /* one dump per hand build */
    int dup = 0;
    for (int k = 0; k < n; k++)
      dup |= d[k].len == len && !memcmp(d[k].elf, e, len);
    if (dup) {
      free(e);
      continue;
    }
    d[n++] = (struct dump){argv[i], e, len, p};
  }
  int pairs = 0;
  for (int i = 0; i < n; i++) {
    /* the build left in the cache: the next dump of another size (10.x on a 13.60 console in 732) */
    int j = -1;
    for (int k = 1; k < n && j < 0; k++)
      if (d[(i + k) % n].len != d[i].len)
        j = (i + k) % n;
    if (j < 0)
      continue;
    size_t want_len, stale_len;
    unsigned char *want = fake_signed(d[i].elf, d[i].len, &want_len);
    unsigned char *stale = fake_signed(d[j].elf, d[j].len, &stale_len);
    console(d[i].fw);
    write_all("sys/libSceVrHand.sprx", d[i].elf, d[i].len);
    write_all(HAND, stale, stale_len);
    char what[160];
    snprintf(what, sizeof what, "FW %s with FW %s's libSceVrHand (%zu bytes) in its cache: its own (%zu bytes) built",
             d[i].fw->name, d[j].fw->name, stale_len, want_len);
    check(run(d[i].fw) == 0 && same_file(HAND, want, want_len), what);
    unlink("sys/libSceVrHand.sprx");
    snprintf(what, sizeof what, "FW %s: its own kept at the next start", d[i].fw->name);
    check(run(d[i].fw) == 0 && same_file(HAND, want, want_len), what);
    printf("real: FW %s's libSceVrHand %zu -> %zu bytes, FW %s's %zu -> %zu\n", d[i].fw->name, d[i].len, want_len,
           d[j].fw->name, d[j].len, stale_len);
    pairs++;
    free(want), free(stale);
  }
  for (int i = 0; i < n; i++)
    free(d[i].elf);
  if (argc > 1)
    printf("real: %d libSceVrHand dumps a profile names, %d updates played\n", n, pairs);
}

int main(int argc, char **argv) {
  char cwd[1024];
  if (!getcwd(cwd, sizeof cwd) || !mkdtemp(g_root) || chdir(g_root) != 0) {
    printf("FAIL no temporary folder\n");
    return 1;
  }
  synthetic();
  real(argc, argv, cwd);
  if (chdir("/") == 0) {
    char cmd[128];
    snprintf(cmd, sizeof cmd, "rm -rf %s", g_root);
    if (system(cmd) != 0)
      printf("note: %s left\n", g_root);
  }
  printf("%s: %d of %d checks failed\n", g_fail ? "FAIL" : "PASS", g_fail, g_checks);
  return g_fail != 0;
}
