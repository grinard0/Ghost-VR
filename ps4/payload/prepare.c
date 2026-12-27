/* First run: build, from this console's own system files, what the PS4 game needs to drive
 * PS VR2 - nothing of Sony's ships with TGOVR:
 *  - libSceAgcDriver, libSceAgc, libSceHmd2, libSceVrTracker2 (and libSceVrHand, for hand
 *    tracking), decrypted with the self pager,
 *    marked ELF ABI version 3 (the loader refuses version 2, PS5-only, in a PS4 process), Hmd2's
 *    sceKernelGetProsperoCompiledSdkVersion stub answering for itself (it fails in a PS4
 *    process and Hmd2's start fails with it), and fake-signed;
 *  - Hmd2's reprojection shader translated from RDNA to GCN (the game is a gen1 GPU context).
 * The firmware profiles in core/fw/firmware.h are accepted by their libraries' SHA-256; 14.00 to 14.42 without one
 * have their addresses looked up in the libraries themselves (found_profile). Cached output is
 * tied to the selected firmware so files prepared before an update cannot be reused: the four libraries and
 * the shader by <dir>/prepared, hand tracking's library by its own marker (prepare_hand).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prepare.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ps5/kernel.h>

#include "fself.h"
#include "fwfind.h"
#include "live_elf.h"
#include "rdna2gcn.h"
#include "selfpager.h"

void say(const char *fmt, ...);

#define PAID 0x3100000000000002ull

/* where the console keeps the libraries (a folder of stand-ins in tests/ps4/test_prepare_hand.c) */
#ifndef SYS_LIB_DIR
#define SYS_LIB_DIR "/system/common/lib"
#endif

static void hex(const unsigned char *d, char *out) {
  for (int i = 0; i < 32; i++)
    sprintf(out + 2 * i, "%02x", d[i]);
}

static int write_file(const char *path, const void *data, size_t len) {
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0777);
  if (fd < 0)
    return -1;
  size_t done = 0;
  while (done < len) {
    ssize_t w = write(fd, (const char *)data + done, len - done);
    if (w <= 0) {
      close(fd);
      return -1;
    }
    done += (size_t)w;
  }
  close(fd);
  return 0;
}

/* file offset of a virtual address inside a loaded segment, and how much follows it there */
static long va_to_off(const unsigned char *elf, unsigned long va, unsigned long *avail) {
  unsigned long phoff = *(const unsigned long *)(elf + 0x20);
  unsigned short phnum = *(const unsigned short *)(elf + 0x38);
  for (unsigned i = 0; i < phnum; i++) {
    const unsigned char *ph = elf + phoff + i * 56;
    unsigned type = *(const unsigned *)ph;
    unsigned long off = *(const unsigned long *)(ph + 8), vaddr = *(const unsigned long *)(ph + 16),
                  fsz = *(const unsigned long *)(ph + 32);
    if (type == 1 && va >= vaddr && va < vaddr + fsz) {
      if (avail)
        *avail = vaddr + fsz - va;
      return (long)(off + va - vaddr);
    }
  }
  return -1;
}

static int build_shader(const unsigned char *hmd2, const char *dir, const struct fw_profile *fw) {
  unsigned long avail = 0;
  long off = va_to_off(hmd2, fw->hmd_shader_va, &avail);
  if (off < 0)
    return say("prepare: Hmd2 shader not found"), -1;
  static unsigned code[GCN_MAX_DWORDS];
  struct rdna2gcn_info info;
  if (rdna2gcn((const unsigned *)(hmd2 + off), (unsigned)(avail / 4), code, GCN_MAX_DWORDS, &info)) {
    say("prepare: shader translation failed: %s at dword %u", info.error, info.error_at);
    return -1;
  }
  if (info.src_dwords != fw->shader_src_dwords || info.out_dwords != fw->shader_out_dwords)
    return say("prepare: unexpected shader lengths for FW %s (%u -> %u)", fw->name,
               info.src_dwords, info.out_dwords), -1;
  struct gcn_file h = {GCN_MAGIC, info.out_dwords, info.rsrc1_vgprs, info.rsrc1_sgprs};
  char path[256];
  snprintf(path, sizeof path, "%s/hmd2_gcn.bin", dir);
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0777);
  if (fd < 0 || write(fd, &h, sizeof h) != sizeof h ||
      write(fd, code, info.out_dwords * 4) != (ssize_t)(info.out_dwords * 4)) {
    if (fd >= 0)
      close(fd);
    return say("prepare: can't write %s (errno %d)", path, errno), -1;
  }
  close(fd);
  say("prepare: reprojection shader: %u RDNA dwords -> %u GCN dwords, %u VGPRs %u SGPRs",
      info.src_dwords, info.out_dwords, info.vgprs, info.sgprs);
  return 0;
}

/* One library: decrypted, checked against the profile, ABI 3 (Hmd2: its SDK version stub and
 * the reprojection shader), fake-signed into libdir. VideoOut (fw->libs[4]) is only checked. */
static int build_lib(const struct fw_lib *l, const char *dir, const char *libdir,
                     const struct fw_profile *fw, int check_only) {
  char path[256], tmp[264];
  snprintf(path, sizeof path, SYS_LIB_DIR "/%s.sprx", l->name);
  int fd = open(path, O_RDONLY);
  if (fd < 0)
    return say("prepare: can't open %s (errno %d)", path, errno), -1;
  char *elf = 0;
  uint64_t size = 0;
  int rc = decrypt_self(fd, &elf, &size);
  close(fd);
  if (rc != 0 || !elf)
    return say("prepare: can't decrypt %s (%d)", path, rc), -1;
  unsigned char digest[32];
  char hx[65];
  fself_sha256(elf, size, digest);
  hex(digest, hx);
  if (!l->sha256) /* a found profile: what it needs of the library was looked up in the library itself */
    say("prepare: %s: %lu bytes, sha256 %s", l->name, (unsigned long)size, hx);
  else if (size != l->size || strcmp(hx, l->sha256) != 0) {
    say("prepare: %s is not the FW %s build (size %lu, sha256 %s): unsupported firmware",
        l->name, fw->name, (unsigned long)size, hx);
    munmap(elf, size);
    return -1;
  }
  if (check_only) {
    munmap(elf, size);
    return 0;
  }
  unsigned char *e = (unsigned char *)elf;
  e[8] = 3; /* EI_ABIVERSION */
  if (!strcmp(l->name, "libSceHmd2")) {
    long at = va_to_off(e, fw->hmd_sdk_plt, 0);
    /* mov dword [rdi], 0x08050001 ; xor eax, eax ; ret */
    static const unsigned char stub[16] = {0xc7, 0x07, 0x01, 0x00, 0x05, 0x08, 0x31, 0xc0,
                                           0xc3, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc};
    if (at < 0 || memcmp(e + at, fw->hmd_sdk_orig, 6) != 0) {
      munmap(elf, size);
      return say("prepare: Hmd2's SDK version stub is not where expected"), -1;
    }
    memcpy(e + at, stub, 16);
    if (build_shader(e, dir, fw)) {
      munmap(elf, size);
      return -1;
    }
  }
  size_t need = fself_make(e, size, PAID, FSELF_PTYPE_FAKE, 0, 0);
  unsigned char *out = malloc(need);
  size_t got = out ? fself_make(e, size, PAID, FSELF_PTYPE_FAKE, out, need) : 0;
  munmap(elf, size);
  snprintf(path, sizeof path, "%s/%s.sprx", libdir, l->name);
  snprintf(tmp, sizeof tmp, "%s.new", path);
  if (!got || write_file(tmp, out, got) != 0 || rename(tmp, path) != 0) {
    free(out);
    unlink(tmp);
    return say("prepare: can't write %s (errno %d)", path, errno), -1;
  }
  free(out);
  say("prepare: %s ready (%lu bytes)", path, (unsigned long)got);
  return 0;
}

/* Hand tracking's library: optional, built on its own (also on a console whose cache an older version made),
 * and kept only while <libdir>/libSceVrHand.fw says it is this firmware's build, at its size. The four
 * libraries are rebuilt after a firmware update (the "prepared" marker); this one wasn't, so a console that
 * ran TGOVR on 10.x and was updated to 13.60 kept 10.x's (fake-signed 2553584 bytes, as 10.40's makes; 13.60's
 * makes 1129008). That build asks the tracker for a 3759606-byte handCenter_00 where 13.60's file holds 3964798,
 * the injector answers "buffer too small" and VrHandInitialize fails with 0x8a8700ff (report 732). A
 * firmware without hand tracking gets no library from another one either: the agent loads whatever is there. */
static void prepare_hand(const char *dir, const char *libdir, const struct fw_profile *fw) {
  char path[256], mark[256], want[192], have[192] = {0};
  snprintf(path, sizeof path, "%s/libSceVrHand.sprx", libdir);
  snprintf(mark, sizeof mark, "%s/libSceVrHand.fw", libdir);
  struct stat st;
  int there = stat(path, &st) == 0;
  if (!fw->hand.name) {
    if (there) {
      say("prepare: libSceVrHand.sprx (%ld bytes) taken out of the cache: another firmware's, FW %s has no hand "
          "tracking", (long)st.st_size, fw->name);
      unlink(path);
    }
    unlink(mark);
    return;
  }
  if (there) {
    snprintf(want, sizeof want, "TGOVR hand v1 FW %s %s %ld\n", fw->name, fw->hand.sha256 ? fw->hand.sha256 : "found", (long)st.st_size);
    int mf = open(mark, O_RDONLY);
    ssize_t mn = mf >= 0 ? read(mf, have, sizeof have - 1) : -1;
    if (mf >= 0)
      close(mf);
    if (mn == (ssize_t)strlen(want) && !strcmp(have, want))
      return;
    char *nl = strchr(have, '\n');
    if (nl)
      *nl = 0;
    say("prepare: libSceVrHand.sprx in the cache (%ld bytes) isn't known as FW %s's (%s): built again",
        (long)st.st_size, fw->name, mn > 0 ? have : "no marker, an older TGOVR made it");
  }
  /* gone before the build: a failed build must leave no library at all, never the old one */
  unlink(mark);
  unlink(path);
  if (build_lib(&fw->hand, dir, libdir, fw, 0) != 0) {
    say("prepare: no hand tracking (%s not made)", fw->hand.name);
    return;
  }
  if (stat(path, &st) != 0)
    return;
  snprintf(want, sizeof want, "TGOVR hand v1 FW %s %s %ld\n", fw->name, fw->hand.sha256 ? fw->hand.sha256 : "found", (long)st.st_size);
  if (write_file(mark, want, strlen(want)) != 0)
    say("prepare: can't write %s (errno %d)", mark, errno);
}

int prepare(const char *dir, const struct fw_profile *fw) {
  if (!fw)
    return -1;
  char libdir[256], path[256], gcn[256], marker[256], expected[80], actual[80] = {0};
  snprintf(libdir, sizeof libdir, "%s/libs", dir);
  snprintf(gcn, sizeof gcn, "%s/hmd2_gcn.bin", dir);
  snprintf(marker, sizeof marker, "%s/prepared", dir);
  snprintf(expected, sizeof expected, "TGOVR cache v2 FW %s\n", fw->name);
  mkdir(dir, 0777);
  mkdir(libdir, 0777);
  int mf = open(marker, O_RDONLY);
  ssize_t mn = mf >= 0 ? read(mf, actual, sizeof actual - 1) : -1;
  if (mf >= 0)
    close(mf);
  int have = mn == (ssize_t)strlen(expected) && !strcmp(actual, expected) && access(gcn, R_OK) == 0;
  for (unsigned i = 0; i < 4 && have; i++) {
    snprintf(path, sizeof path, "%s/%s.sprx", libdir, fw->libs[i].name);
    have = access(path, R_OK) == 0;
  }
  if (!have) {
    unlink(marker); /* an interrupted build must never look complete */
    say("prepare: building the PS VR2 libraries and shader from this console's firmware");
    for (unsigned i = 0; i < 5; i++)
      if (fw->libs[i].name && build_lib(&fw->libs[i], dir, libdir, fw, i == 4))
        return -1;
    if (write_file(marker, expected, strlen(expected)) != 0)
      return -1;
  }
  prepare_hand(dir, libdir, fw);
  return 0;
}

/* A file saved for a profile is kept: TGOVR loads at every console start, and each library it decrypts moves a kernel
 * pointer for a moment (selfpager.c), which can take a 14.x console down. So a library is decrypted once and read from
 * its saved copy after that. An empty one doesn't count (a console that went down before the data was on the disk). */
static int is_saved(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && st.st_size > 0;
}

/* Whole or not at all under its own name, and on the disk before the next library is read. */
static int save_file(const char *path, const void *data, size_t len) {
  char tmp[264];
  snprintf(tmp, sizeof tmp, "%s.new", path);
  int fd = write_file(tmp, data, len) == 0 ? open(tmp, O_RDONLY) : -1;
  if (fd >= 0) {
    fsync(fd);
    close(fd);
    if (rename(tmp, path) == 0)
      return 0;
  }
  unlink(tmp);
  return -1;
}

static int read_saved(const char *path, char **out, uint64_t *size) {
  struct stat st;
  int fd = open(path, O_RDONLY);
  if (fd < 0)
    return -1;
  char *m = fstat(fd, &st) == 0 && st.st_size > 0
                ? mmap(0, (size_t)st.st_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0) : MAP_FAILED;
  size_t done = 0;
  ssize_t n = 1;
  while (m != MAP_FAILED && done < (size_t)st.st_size && (n = read(fd, m + done, (size_t)st.st_size - done)) > 0)
    done += (size_t)n;
  close(fd);
  if (m == MAP_FAILED)
    return -1;
  if (done != (size_t)st.st_size)
    return munmap(m, (size_t)st.st_size), -1;
  *out = m;
  *size = done;
  return 0;
}

/* Saves src decrypted as dir/<its name>; 0 when saved, now or at an earlier start. */
static int dump_lib(const char *src, const char *dir) {
  char path[256];
  snprintf(path, sizeof path, "%s/%s", dir, strrchr(src, '/') + 1);
  if (is_saved(path))
    return 0;
  int fd = open(src, O_RDONLY);
  char *elf = 0;
  uint64_t size = 0;
  int rc = fd < 0 ? -1 : decrypt_self(fd, &elf, &size);
  if (fd >= 0)
    close(fd);
  int ok = rc == 0 && elf && save_file(path, elf, size) == 0;
  if (!ok)
    say("dump: %s not saved (%d, errno %d)", src, rc, errno);
  if (elf)
    munmap(elf, size);
  return ok ? 0 : -1;
}

#define VRHAND_LIB SYS_LIB_DIR "/libSceVrHand.sprx"

static int read_proc(void *ctx, uint64_t va, void *buf, size_t n) {
  return kernel_proc_copyout(*(pid_t *)ctx, (intptr_t)va, buf, n);
}

#ifndef AV_SERVICE /* a stand-in in tests/ps4/test_fwfind.c */
#define AV_SERVICE "/SceSysAvControl.elf"
#endif

/* The AV control service from its running process (live_elf.c); 0 when all of its code was saved. With code missing
 * it's saved under another name, so that the next start tries again. */
static int dump_av_live(const char *dir, pid_t pid) {
  char path[256], *elf = NULL;
  uint64_t size = 0;
  struct live_pages pg;
  if (pid <= 0)
    return say("dump: the AV service isn't running"), -1;
  int fd = open(AV_SERVICE, O_RDONLY);
  int rc = fd < 0 ? -1 : live_elf(fd, read_proc, &pid, &elf, &size, &pg);
  if (fd >= 0)
    close(fd);
  if (rc != 0)
    return say("dump: the AV service couldn't be read from pid %d", (int)pid), -1;
  snprintf(path, sizeof path, "%s/%s%s", dir, strrchr(AV_SERVICE, '/') + 1, pg.text_missing ? ".part" : "");
  rc = save_file(path, elf, size);
  free(elf);
  say("dump: %s from the running service (pid %d): %lu bytes, %u of %u pages read, %u code pages missing%s", path,
      (int)pid, (unsigned long)size, pg.total - pg.missing, pg.total, pg.text_missing, rc ? ", not written" : "");
  return rc == 0 && !pg.text_missing ? 0 : -1;
}

static int find_in_lib(struct fw_profile *p, const char *dir, const char *name,
                       int (*find)(struct fw_profile *, const uint8_t *, size_t, const char **)) {
  char path[256];
  char *elf = 0;
  uint64_t size = 0;
  snprintf(path, sizeof path, "%s/firmware-%s/%s.sprx", dir, p->name, name); /* an earlier start's dump_firmware */
  int rc = read_saved(path, &elf, &size);
  if (rc != 0) {
    snprintf(path, sizeof path, SYS_LIB_DIR "/%s.sprx", name);
    int fd = open(path, O_RDONLY);
    rc = fd < 0 ? -1 : decrypt_self(fd, &elf, &size);
    if (fd >= 0)
      close(fd);
  }
  if (rc != 0 || !elf)
    return say("found: can't decrypt %s (%d)", path, rc), -1;
  const char *why = "";
  rc = find(p, (const uint8_t *)elf, size, &why);
  if (rc == 0 && find == fw_find_hmd2) {
    static unsigned code[GCN_MAX_DWORDS];
    struct rdna2gcn_info info;
    unsigned long avail = 0;
    long off = va_to_off((const unsigned char *)elf, p->hmd_shader_va, &avail);
    why = "a reprojection shader that can be translated";
    if (off < 0 || rdna2gcn((const unsigned *)(elf + off), (unsigned)(avail / 4), code, GCN_MAX_DWORDS, &info))
      rc = -1;
    else
      p->shader_src_dwords = info.src_dwords, p->shader_out_dwords = info.out_dwords;
  }
  munmap(elf, size);
  if (rc != 0)
    say("found: FW %s: %s not found in %s", p->name, why, name);
  return rc;
}

static int find_in_av(struct fw_profile *p, pid_t pid) {
  char *elf = 0;
  uint64_t size = 0;
  struct live_pages pg = {0, 0, 0};
  int fd = pid > 0 ? open(AV_SERVICE, O_RDONLY) : -1;
  int rc = fd < 0 ? -1 : live_elf(fd, read_proc, &pid, &elf, &size, &pg);
  if (fd >= 0)
    close(fd);
  if (rc != 0)
    return say("found: the AV service couldn't be read (pid %d)", (int)pid), -1;
  const char *why = "";
  rc = fw_find_av(p, (const uint8_t *)elf, size, &why);
  free(elf);
  if (rc != 0)
    say("found: FW %s: %s not found (%u code pages missing)", p->name, why, pg.text_missing);
  return rc;
}

const struct fw_profile *found_profile(const char *dir, unsigned version, pid_t av_pid) {
  static struct fw_profile p;
  char path[256], line[256] = {0};
  if (!fw_findable(version))
    return 0;
  fw_find_start(&p, version);
  mkdir(dir, 0777);
  snprintf(path, sizeof path, "%s/found", dir);
  int fd = open(path, O_RDONLY);
  if (fd >= 0) {
    ssize_t n = read(fd, line, sizeof line - 1);
    close(fd);
    if (n > 0 && fw_found_read(&p, line) == 0)
      return &p;
    fw_find_start(&p, version);
  }
  say("found: FW %s has no profile of its own: looking its addresses up in this console's files", p.name);
  if (find_in_av(&p, av_pid) || find_in_lib(&p, dir, "libSceHmd2", fw_find_hmd2) || find_in_lib(&p, dir, "libSceVideoOut", fw_find_videoout))
    return 0;
  if (fw_found_write(&p, line, sizeof line) != 0 || write_file(path, line, strlen(line)) != 0)
    say("found: can't write %s (errno %d)", path, errno); /* looked up again at the next start */
  line[strcspn(line, "\n")] = 0;
  say("found: %s", line);
  return &p;
}

int dump_firmware(const char *dir, unsigned version, pid_t av_pid) {
  static const char *const src[] = {
      SYS_LIB_DIR "/libSceAgcDriver.sprx", SYS_LIB_DIR "/libSceAgc.sprx",      SYS_LIB_DIR "/libSceHmd2.sprx",
      SYS_LIB_DIR "/libSceVrTracker2.sprx", SYS_LIB_DIR "/libSceVideoOut.sprx",
  };
  int saved = 0;
  mkdir(dir, 0777);
  for (unsigned i = 0; i < sizeof src / sizeof src[0]; i++)
    saved += dump_lib(src[i], dir) == 0;
  /* On 14.x the service's file is never put through the self-pager: the 14.23 console went down there on 2026-12-27, with
   * the five libraries above just written, and a player's 14.42 set stopped at the same place (five empty libraries). Its
   * running copy moves nothing in the kernel, and had all 234 pages on 14.23. */
  char av[256];
  snprintf(av, sizeof av, "%s/%s", dir, strrchr(AV_SERVICE, '/') + 1);
  saved += is_saved(av) || (version < 0x1400 && dump_lib(AV_SERVICE, dir) == 0) || dump_av_live(dir, av_pid) == 0;
  say("dump: %d of 6 files saved in %s", saved, dir);
  /* not needed for a profile, but hand tracking can be added from it */
  dump_lib(VRHAND_LIB, dir);
  /* nor this, but the Sense controllers come through it: on 10.60 it refused their pads with
   * 0x80920008 where 13.60's opens them (Batman, report 81) */
  dump_lib(SYS_LIB_DIR "/libScePad.sprx", dir);
  return saved;
}

int dump_hand(const char *dir) {
  char path[256];
  struct stat st;
  snprintf(path, sizeof path, "%s/libSceVrHand.sprx", dir);
  if (stat(path, &st) == 0)
    return 1;
  mkdir(dir, 0777);
  if (dump_lib(VRHAND_LIB, dir) != 0)
    return -1;
  say("dump: %s saved for hand tracking", path);
  return 0;
}

int load_gcn(const char *dir, struct gcn_file *h, unsigned *code, unsigned cap) {
  char path[256];
  snprintf(path, sizeof path, "%s/hmd2_gcn.bin", dir);
  int fd = open(path, O_RDONLY);
  if (fd < 0)
    return -1;
  int ok = read(fd, h, sizeof *h) == sizeof *h && h->magic == GCN_MAGIC && h->dwords <= cap &&
           read(fd, code, h->dwords * 4) == (ssize_t)(h->dwords * 4);
  close(fd);
  return ok ? 0 : -1;
}
