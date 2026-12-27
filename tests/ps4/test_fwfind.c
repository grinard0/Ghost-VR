/* A 14.xx firmware without a profile of its own: its addresses found in the console's own files
 * (ps4/payload/fwfind.c) and the first start with them (prepare.c found_profile, prepare).
 *
 * With decrypted system files as arguments (tests/run.sh passes the ones in GVR_FW_DUMPS, never in the repo):
 *  - a finder must give what that firmware's profile holds, or refuse; from 12.00 on it must find it;
 *  - 14.42's libraries must give 14.23's addresses (their code is the same, only the version stamps differ);
 *  - the same file with a site taken away, or there twice, must be refused;
 *  - what is saved for a profile is decrypted once, not at every start (the 14.23 console went down right after a
 *    test build began this reading, 2026-12-27; TGOVR loads by itself at each start);
 *  - a "14.42 console" made of its real libraries goes through its first and second start. Nobody has sent
 *    14.42's AV control service, so 14.23's stands in for it there.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fself.h"
#include "fwfind.h"
#include "prepare.h"
#include "selfpager.h"

static int g_fail, g_checks, g_decrypts;
static char g_log[65536];
static size_t g_log_len;
static const uint8_t *g_av; /* what the AV service's process holds */

static void check(int ok, const char *fmt, ...) {
  char what[400];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(what, sizeof what, fmt, ap);
  va_end(ap);
  g_checks++, g_fail += !ok;
  printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
}

void say(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(g_log + g_log_len, sizeof g_log - g_log_len, fmt, ap);
  va_end(ap);
  if (n > 0 && g_log_len + (size_t)n + 1 < sizeof g_log)
    g_log_len += (size_t)n, g_log[g_log_len++] = '\n', g_log[g_log_len] = 0;
}

static uint64_t r64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t r32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t r16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }

/* the bytes of a loaded segment at va, with n of them there */
static uint8_t *at_va(const uint8_t *elf, uint64_t va, uint64_t n) {
  for (unsigned i = 0; i < r16(elf + 0x38); i++) {
    const uint8_t *p = elf + r64(elf + 0x20) + i * 56;
    if (r32(p) == 1 && va >= r64(p + 16) && va + n <= r64(p + 16) + r64(p + 32))
      return (uint8_t *)elf + r64(p + 8) + (va - r64(p + 16));
  }
  return 0;
}

int kernel_proc_copyout(pid_t pid, intptr_t addr, void *buf, size_t len) {
  const uint8_t *p = pid == 77 && g_av ? at_va(g_av, (uint64_t)addr, len) : 0;
  if (!p)
    return -1;
  memcpy(buf, p, len);
  return 0;
}

int decrypt_self(int fd, char **out, uint64_t *size) {
  struct stat st;
  g_decrypts++;
  if (fstat(fd, &st) != 0 || st.st_size <= 0)
    return DECRYPT_ERROR_IO;
  char *m = mmap(0, (size_t)st.st_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (m == MAP_FAILED || pread(fd, m, (size_t)st.st_size, 0) != st.st_size)
    return DECRYPT_ERROR_IO;
  *out = m, *size = (uint64_t)st.st_size;
  return 0;
}

struct file {
  const char *path;
  uint8_t *d;
  size_t n;
  unsigned fw; /* the firmware its version stamp names (a library), 0 = none */
};

static uint8_t *read_all(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  rewind(f);
  uint8_t *d = malloc((size_t)len + 1);
  *n = fread(d, 1, (size_t)len, f);
  fclose(f);
  if (*n == (size_t)len && len > 0x1000 && !memcmp(d, "\177ELF", 4))
    return d;
  free(d);
  return 0;
}

static void write_all(const char *path, const void *b, size_t n) {
  FILE *f = fopen(path, "wb");
  if (!f || fwrite(b, 1, n, f) != n) {
    printf("FAIL can't write %s\n", path);
    exit(1);
  }
  fclose(f);
}

static unsigned stamp(const uint8_t *d, size_t n) {
  for (unsigned i = 0; i < r16(d + 0x38); i++) {
    const uint8_t *p = d + r64(d + 0x20) + i * 56;
    if (r32(p) == 0x61000002 && r64(p + 8) + 0x18 <= n)
      return r32(d + r64(p + 8) + 0x14) >> 16;
  }
  return 0;
}

/* the profile whose library this is, by its SHA-256 */
static const struct fw_profile *owner(const struct file *f, int lib) {
  uint8_t dig[32];
  char hex[65];
  fself_sha256(f->d, f->n, dig);
  for (int i = 0; i < 32; i++)
    sprintf(hex + 2 * i, "%02x", dig[i]);
  for (unsigned v = 0x100; v < 0x2000; v++) {
    const struct fw_profile *p = fw_profile(v);
    if (p && p->libs[lib].sha256 && !strcmp(p->libs[lib].sha256, hex))
      return p;
  }
  return f->fw == 0x1442 ? fw_profile(0x1423) : f->fw == 0x1360 ? fw_profile(0x1360) : 0;
}

static int same_hmd2(const struct fw_profile *a, const struct fw_profile *b) {
  return a->hmd_sdk_plt == b->hmd_sdk_plt && a->hmd_shader_va == b->hmd_shader_va && !memcmp(a->hmd_sdk_orig, b->hmd_sdk_orig, 6);
}
static int same_vo(const struct fw_profile *a, const struct fw_profile *b) {
  return a->vo_layout == b->vo_layout && a->vo_lookup == b->vo_lookup && a->vo_release == b->vo_release &&
         !memcmp(a->vo_flags, b->vo_flags, sizeof a->vo_flags);
}
static int same_av(const struct fw_profile *a, const struct fw_profile *b) {
  for (int i = 0; i < 2; i++)
    if (a->av[i].va != b->av[i].va || a->av[i].len != b->av[i].len || memcmp(a->av[i].orig, b->av[i].orig, 8) ||
        memcmp(a->av[i].patch, b->av[i].patch, 8))
      return 0;
  return 1;
}

typedef int (*finder)(struct fw_profile *, const uint8_t *, size_t, const char **);

/* site: n bytes at va that the finder goes by. Changed, it must refuse; copied elsewhere in the code, it must too. */
static void tampered(const struct file *f, finder find, uint64_t va, size_t n, const char *what, int twice) {
  uint8_t *d = malloc(f->n);
  struct fw_profile p;
  const char *why;
  memcpy(d, f->d, f->n);
  at_va(d, va, n)[0] ^= 0x40;
  fw_find_start(&p, 0x1442);
  int gone = find(&p, d, f->n, &why);
  check(gone == -1, "%s changed: refused (%s)", what, gone ? why : "taken");
  if (twice) {
    memcpy(d, f->d, f->n);
    memmove(at_va(d, va + 0x4000, n), at_va(d, va, n), n);
    fw_find_start(&p, 0x1442);
    gone = find(&p, d, f->n, &why);
    check(gone == -1, "%s there twice: refused (%s)", what, gone ? why : "taken");
  }
  free(d);
}

static void one(const struct file *f) {
  const char *base = strrchr(f->path, '/') ? strrchr(f->path, '/') + 1 : f->path, *why = "";
  int hmd2 = strstr(base, "libSceHmd2.sprx") != 0, vo = strstr(base, "libSceVideoOut.sprx") != 0;
  int av = strstr(base, "SceSysAvControl") != 0;
  struct fw_profile p;
  const struct fw_profile *own = 0;
  if (!hmd2 && !vo && !av)
    return;
  fw_find_start(&p, 0x1442);
  int rc = (hmd2 ? fw_find_hmd2 : vo ? fw_find_videoout : fw_find_av)(&p, f->d, f->n, &why);
  if (av) { /* several firmwares share a build: any profile whose sites hold their bytes here */
    for (unsigned v = 0x100; v < 0x2000 && !own; v++) {
      const struct fw_profile *q = fw_profile(v);
      const uint8_t *a = q && q->av[0].va ? at_va(f->d, q->av[0].va, 8) : 0, *b = a ? at_va(f->d, q->av[1].va, 8) : 0;
      if (b && !memcmp(a, q->av[0].orig, q->av[0].len) && !memcmp(b, q->av[1].orig, q->av[1].len))
        own = q;
    }
  } else
    own = owner(f, hmd2 ? 2 : 4);
  if (!own)
    return;
  int same = !rc && (hmd2 ? same_hmd2 : vo ? same_vo : same_av)(&p, own);
  check(rc ? own->version < 0x1200 : same, "%s of %x.%02x: %s%s", base, (f->fw ? f->fw : own->version) >> 8,
        (f->fw ? f->fw : own->version) & 0xff, rc ? "refused: " : same ? "the profile's addresses" : "OTHER addresses", rc ? why : "");
  if ((own->version != 0x1423 && own->version != 0x1400) || rc)
    return;
  if (hmd2)
    tampered(f, fw_find_hmd2, p.hmd_sdk_plt, 6, "Hmd2's SDK stub", 0);
  if (vo)
    tampered(f, fw_find_videoout, p.vo_lookup - 0x101a0 + 0x6817, 10, "VideoOut's first flag", 0);
  if (av) {
    tampered(f, fw_find_av, p.av[0].va - 22, 28, "the AV layout check", 1);
    tampered(f, fw_find_av, p.av[1].va - 8, 30, "the AV video mode check", 1);
    tampered(f, fw_find_av, p.av[1].va + 7 + 0x85, 3, "the AV exit", 0);
  }
}

static const struct file *pick(const struct file *f, int n, unsigned fw, const char *name) {
  for (int i = 0; i < n; i++)
    if (strstr(f[i].path, name) && f[i].fw == fw)
      return &f[i];
  return 0;
}

static int exists(const char *p) { return access(p, F_OK) == 0; }

/* The first and second start of a 14.42 console, on its own libraries. */
static void console(const struct file *f, int n) {
  static const char *const libs[] = {"libSceAgcDriver", "libSceAgc", "libSceHmd2", "libSceVrTracker2", "libSceVideoOut", "libSceVrHand"};
  const struct fw_profile *ref = fw_profile(0x1423), *p;
  char name[64], path[128];
  const struct file *av = 0;
  for (int i = 0; i < n && !av; i++)
    if (strstr(f[i].path, "SceSysAvControl") && at_va(f[i].d, ref->av[0].va, 8) &&
        !memcmp(at_va(f[i].d, ref->av[0].va, 8), ref->av[0].orig, 6) && !memcmp(at_va(f[i].d, ref->av[1].va, 8), ref->av[1].orig, 7))
      av = &f[i];
  mkdir("sys", 0755);
  for (int i = 0; i < 6; i++) {
    snprintf(name, sizeof name, "/%s.sprx", libs[i]);
    const struct file *l = pick(f, n, 0x1442, name);
    if (!l || !av) {
      printf("  --   no 14.42 libraries here: the whole start isn't run\n");
      return;
    }
    snprintf(path, sizeof path, "sys%s", name);
    write_all(path, l->d, l->n);
  }
  uint8_t self[0x20 + 0x40 + 32 * 56] = {0x4f, 0x15, 0x3d, 0x1d}; /* what of the encrypted service's file is plain */
  memcpy(self + 0x20, av->d, 0x40 + r16(av->d + 0x38) * 56u);
  write_all("av.self", self, sizeof self);

  g_av = 0;
  check(!found_profile("out", 0x1442, 77) && !exists("out/found"), "14.42, the AV service can't be read: no profile, nothing kept");
  g_av = av->d;
  check(!found_profile("out", 0x1360, 77) && !found_profile("out", 0x1443, 77) && !found_profile("out", 0x13ff, 77),
        "only 14.00 to 14.42 are looked up");
  g_decrypts = 0, g_log_len = 0;
  p = found_profile("out", 0x1442, 77);
  check(p && !strcmp(p->name, "14.42") && p->version == 0x1442, "14.42: a profile found");
  if (!p)
    return (void)printf("%s", g_log);
  check(same_hmd2(p, ref) && same_vo(p, ref) && same_av(p, ref) && p->shader_src_dwords == ref->shader_src_dwords &&
        p->shader_out_dwords == ref->shader_out_dwords, "14.42: every address is 14.23's");
  check(prepare("out", p) == 0, "14.42: its libraries built");
  int built = exists("out/hmd2_gcn.bin") && exists("out/prepared");
  for (int i = 0; i < 6; i++) {
    snprintf(path, sizeof path, "out/libs/%s.sprx", libs[i]);
    built &= exists(path) == (i != 4);
  }
  check(built, "14.42: four libraries, hand tracking's and the shader are there");
  int first = g_decrypts;
  p = found_profile("out", 0x1442, -1);
  check(p && same_hmd2(p, ref) && same_vo(p, ref) && same_av(p, ref) && prepare("out", p) == 0 && g_decrypts == first,
        "14.42, second start: the same from what was kept, nothing decrypted again (%d the first time)", first);
  p = found_profile("out", 0x1440, 77);
  check(p && !strcmp(p->name, "14.40") && g_decrypts == first + 2, "another firmware than the kept one's: looked up again");
  int six = dump_firmware("out/firmware-14.40", 0x1440, 77), before = g_decrypts;
  unlink("out/found");
  p = found_profile("out", 0x1440, 77);
  check(six == 6 && p && same_hmd2(p, ref) && same_vo(p, ref) && same_av(p, ref) && g_decrypts == before,
        "with that firmware's files saved: found in the saved ones, nothing decrypted");
}

/* A small service for live_elf: an ELF with one code segment, and what is plain in its encrypted file. */
static void small_service(uint8_t *elf, size_t n, uint8_t *self, size_t self_n) {
  memset(elf, 0, n), memset(self, 0, self_n);
  const uint8_t head[] = {0x7f, 'E', 'L', 'F', 2, 1, 1};
  uint64_t seg[] = {0x4000, 0x4000000, 0x4000000, n - 0x4000, n - 0x4000, 0x4000};
  uint32_t load[] = {1, 5};
  uint64_t phoff = 0x40;
  uint16_t exec = 2, ehsize = 0x40, phsize = 56, one = 1;
  memcpy(elf + 0x10, &exec, 2);
  memcpy(elf, head, sizeof head), memcpy(elf + 0x20, &phoff, 8), memcpy(elf + 0x34, &ehsize, 2);
  memcpy(elf + 0x36, &phsize, 2), memcpy(elf + 0x38, &one, 2), memcpy(elf + 0x40, load, 8), memcpy(elf + 0x48, seg, sizeof seg);
  for (size_t i = 0x4000; i < n; i++)
    elf[i] = (uint8_t)(i * 7 + (i >> 8));
  const uint8_t magic[] = {0x4f, 0x15, 0x3d, 0x1d};
  memcpy(self, magic, 4), memcpy(self + 0x20, elf, 0x40 + 56);
}

/* A console of a firmware the finder refuses: TGOVR loads at each start, and must read each library only once, and on
 * 14.x the AV service only from its process. */
static void saved_once(void) {
  static const char *const libs[] = {"libSceAgcDriver", "libSceAgc", "libSceHmd2", "libSceVrTracker2", "libSceVideoOut", "libSceVrHand", "libScePad"};
  static uint8_t av[0x8000], self[0x400];
  char path[128];
  uint8_t d[0x2000] = {0x7f, 'E', 'L', 'F', 2, 1, 1}, *got;
  size_t n;
  mkdir("sys", 0755), mkdir("out", 0755);
  for (int i = 0; i < 7; i++) {
    d[0x1000] = (uint8_t)(i + 1);
    snprintf(path, sizeof path, "sys/%s.sprx", libs[i]);
    write_all(path, d, sizeof d);
  }
  small_service(av, sizeof av, self, sizeof self);
  write_all("av.self", self, sizeof self);
  g_decrypts = 0, g_av = 0;
  check(dump_firmware("out/firmware-14.10", 0x1410, 77) == 5 && g_decrypts == 7 && !exists("out/firmware-14.10/av.self"),
        "14.10, the AV service can't be read: 5 of 6 files, and its own file wasn't decrypted");
  g_av = av;
  check(dump_firmware("out/firmware-14.10", 0x1410, 77) == 6 && g_decrypts == 7, "the next start: the AV service from its process, nothing decrypted");
  got = read_all("out/firmware-14.10/av.self", &n);
  check(got && n == sizeof av && !memcmp(got + 0x4000, av + 0x4000, n - 0x4000), "the service's code is all there");
  free(got);
  int same = 1;
  for (int i = 0; i < 7; i++) {
    snprintf(path, sizeof path, "out/firmware-14.10/%s.sprx", libs[i]);
    got = read_all(path, &n);
    same &= got && n == sizeof d && got[0x1000] == i + 1;
    free(got);
    snprintf(path, sizeof path, "out/firmware-14.10/%s.sprx.new", libs[i]);
    same &= !exists(path);
  }
  check(same, "each library whole, under its own name");
  g_av = 0;
  check(dump_firmware("out/firmware-14.10", 0x1410, -1) == 6 && g_decrypts == 7, "the start after that: 6 files there, nothing read again");
  write_all("out/firmware-14.10/libSceAgc.sprx", d, 0);
  unlink("out/firmware-14.10/libScePad.sprx");
  check(dump_firmware("out/firmware-14.10", 0x1410, -1) == 6 && g_decrypts == 9, "an empty file and a missing one: only those two decrypted");
  got = read_all("out/firmware-14.10/libSceAgc.sprx", &n);
  check(got && n == sizeof d && got[0x1000] == 2, "and the empty one is whole now");
  free(got);
  unlink("sys/libSceVrTracker2.sprx"), unlink("out/firmware-14.10/libSceVrTracker2.sprx");
  check(dump_firmware("out/firmware-14.10", 0x1410, -1) == 5 && g_decrypts == 9, "one that can't be opened: 5 of 6");
  g_decrypts = 0, g_av = av;
  dump_firmware("out/firmware-10.00", 0x1000, 77);
  check(g_decrypts == 7 && exists("out/firmware-10.00/av.self"), "10.00: the service's file is decrypted, as before");
  for (int i = 0; i < 7; i++) {
    snprintf(path, sizeof path, "sys/%s.sprx", libs[i]);
    unlink(path);
  }
  unlink("av.self");
}

static void kept(void) {
  struct fw_profile p, q;
  char line[256];
  fw_find_start(&p, 0x1420);
  const struct fw_profile *ref = fw_profile(0x1423);
  struct fw_profile full = *ref;
  full.name = p.name;
  check(!strcmp(p.name, "14.20") && !p.libs[0].sha256 && !strcmp(p.libs[4].name, "libSceVideoOut"), "an empty profile");
  check(fw_found_write(&full, line, sizeof line) == 0 && fw_found_write(&full, line, 20) == -1, "kept as a line");
  fw_found_write(&full, line, sizeof line);
  fw_find_start(&q, 0x1420);
  check(fw_found_read(&q, line) == 0 && same_hmd2(&q, ref) && same_vo(&q, ref) && same_av(&q, ref), "and read back the same");
  char cut[256];
  int bad = 0;
  for (size_t i = 0; i < strlen(line); i++) {
    memcpy(cut, line, i), cut[i] = 0;
    fw_find_start(&q, 0x1420);
    bad += fw_found_read(&q, cut) == 0;
  }
  check(!bad, "a line cut short anywhere isn't taken");
  fw_find_start(&q, 0x1442);
  check(fw_found_read(&q, line) == -1, "another firmware's line isn't taken");
}

int main(int argc, char **argv) {
  static struct file f[512];
  int n = 0;
  for (int i = 1; i < argc && n < 512; i++) {
    f[n].path = argv[i];
    f[n].d = read_all(argv[i], &f[n].n);
    if (!f[n].d)
      continue;
    int dup = 0;
    for (int k = 0; k < n; k++)
      dup |= f[k].n == f[n].n && !memcmp(f[k].d, f[n].d, f[n].n);
    if (dup) {
      free(f[n].d);
      continue;
    }
    f[n].fw = strstr(argv[i], ".sprx") ? stamp(f[n].d, f[n].n) : 0;
    n++;
  }
  static const uint8_t junk[0x2000] = {0x7f, 'E', 'L', 'F', 2, 1, 1};
  struct fw_profile p;
  const char *why;
  fw_find_start(&p, 0x1400);
  check(fw_find_hmd2(&p, junk, sizeof junk, &why) && fw_find_videoout(&p, junk, sizeof junk, &why) &&
        fw_find_av(&p, junk, sizeof junk, &why) && fw_find_av(&p, junk, 3, &why), "an empty ELF: refused");
  kept();
  for (int i = 0; i < n; i++)
    one(&f[i]);
  char tmp[] = "/tmp/fwfind.XXXXXX", cmd[64];
  if (!mkdtemp(tmp) || chdir(tmp) != 0)
    return 1;
  saved_once();
  console(f, n);
  if (chdir("/") == 0 && snprintf(cmd, sizeof cmd, "rm -rf %s", tmp) > 0 && system(cmd) != 0)
    printf("  --   %s left behind\n", tmp);
  for (int i = 0; i < n; i++)
    free(f[i].d);
  printf(g_fail ? "test_fwfind: %d of %d checks FAILED\n" : "test_fwfind: ok (%2$d checks)\n", g_fail, g_checks);
  return g_fail != 0;
}
