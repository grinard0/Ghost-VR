/* The addresses a firmware profile holds, found in the console's own files instead of a table (fwfind.h).
 *
 * These are astrovr/tools/fwprofile's steps, which made the profiles from 9.00 on. 14.00's and 14.42's libraries are
 * 14.23's code with other version stamps, so a SHA-256 per firmware would turn away builds that are the same; the code
 * itself is what gets checked here. tests/ps4/test_fwfind.c runs the finders over every decrypted file on the Mac:
 * each must give the profile's own addresses or refuse.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "fwfind.h"

#include <stdio.h>
#include <string.h>

#define NID_SDK_VERSION "GGeRJk1XdWc" /* sceKernelGetProsperoCompiledSdkVersion */
#define NID_ENHANCED_ATTR "Wu+K43K3ToE" /* VideoOut's enhanced display buffer attribute */

struct image {
  const uint8_t *d;
  size_t size;
  const uint8_t *text; /* the executable segment */
  uint64_t text_va, text_size;
  uint64_t symtab, strtab, strsz, jmprel, jmprelsz, symsz; /* file offsets */
};

static uint64_t r64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t r32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t r16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }

static int has(const struct image *m, uint64_t off, uint64_t n) { return off <= m->size && n <= m->size - off; }

/* the loaded segment holding va: its flags, or -1 */
static int segment_of(const struct image *m, uint64_t va, uint64_t *off) {
  uint64_t ph = r64(m->d + 0x20);
  for (unsigned i = 0, n = r16(m->d + 0x38); i < n; i++) {
    const uint8_t *p = m->d + ph + i * 56;
    uint64_t v = r64(p + 16), filesz = r64(p + 32), memsz = r64(p + 40);
    if (r32(p) != 1 || va < v || va - v >= (off ? filesz : memsz))
      continue;
    if (off)
      *off = r64(p + 8) + va - v;
    return (int)r32(p + 4);
  }
  return -1;
}

static int image_open(struct image *m, const uint8_t *elf, size_t size) {
  memset(m, 0, sizeof *m);
  m->d = elf, m->size = size;
  if (size < 0x40 || memcmp(elf, "\x7f" "ELF\x02\x01", 6) != 0)
    return -1;
  uint64_t ph = r64(elf + 0x20), n = r16(elf + 0x38), dyn = 0, dynsz = 0;
  if (!has(m, ph, n * 56))
    return -1;
  for (unsigned i = 0; i < n; i++) {
    const uint8_t *p = elf + ph + i * 56;
    uint32_t type = r32(p), flags = r32(p + 4);
    uint64_t off = r64(p + 8), filesz = r64(p + 32);
    if ((type == 1 || type == 2) && !has(m, off, filesz))
      return -1;
    if (type == 1 && (flags & 1)) {
      if (m->text)
        return -1; /* every library and the AV service have one */
      m->text = elf + off, m->text_va = r64(p + 16), m->text_size = filesz;
    } else if (type == 2)
      dyn = off, dynsz = filesz;
  }
  for (uint64_t i = 0; i + 16 <= dynsz; i += 16) {
    uint64_t tag = r64(elf + dyn + i), val = r64(elf + dyn + i + 8), at = val;
    if (!tag)
      break;
    segment_of(m, val, &at); /* a table's address, or its file offset when no segment holds it */
    if (tag == 5) m->strtab = at;
    if (tag == 6) m->symtab = at;
    if (tag == 10) m->strsz = val;
    if (tag == 0x17) m->jmprel = at;
    if (tag == 2) m->jmprelsz = val;
    if (tag == 0x6100003f) m->symsz = val;
  }
  return m->text ? 0 : -1;
}

/* symbol i is nid's ("NID#library#module"): its 24 bytes, else 0 */
static const uint8_t *symbol_is(const struct image *m, uint64_t i, const char *nid) {
  if (!has(m, m->symtab, (i + 1) * 24) || !has(m, m->strtab, m->strsz))
    return 0;
  const uint8_t *s = m->d + m->symtab + i * 24;
  uint32_t name = r32(s);
  if (name > m->strsz || m->strsz - name < 12)
    return 0;
  const char *t = (const char *)m->d + m->strtab + name;
  return !memcmp(t, nid, 11) && (t[11] == '#' || !t[11]) ? s : 0;
}

/* text + at holds a rip-relative disp32 that ends its operand; `after` more bytes follow in the instruction */
static uint64_t rip(const struct image *m, uint64_t at, unsigned after) {
  return m->text_va + at + 4 + after + (int64_t)(int32_t)r32(m->text + at);
}

/* The one place in the text where pattern matches; -1 = nowhere, -2 = more than one. In pattern, mask 0 = any. */
static int64_t only(const struct image *m, const uint8_t *pat, const uint8_t *mask, size_t n) {
  int64_t at = -1;
  for (uint64_t i = 0; i + n <= m->text_size; i++) {
    size_t k = 0;
    while (k < n && (!mask[k] || m->text[i + k] == pat[k]))
      k++;
    if (k < n)
      continue;
    if (at >= 0)
      return -2;
    at = (int64_t)i;
  }
  return at;
}

void fw_find_start(struct fw_profile *p, unsigned version) {
  static char name[8];
  static const char *const libs[5] = {"libSceAgcDriver", "libSceAgc", "libSceHmd2", "libSceVrTracker2", "libSceVideoOut"};
  memset(p, 0, sizeof *p);
  snprintf(name, sizeof name, "%x.%02x", version >> 8 & 0xff, version & 0xff);
  p->version = version, p->name = name;
  for (int i = 0; i < 5; i++)
    p->libs[i].name = libs[i];
  p->hand.name = "libSceVrHand";
}

int fw_find_hmd2(struct fw_profile *p, const uint8_t *elf, size_t size, const char **why) {
  struct image m;
  *why = "Hmd2 isn't a library";
  if (image_open(&m, elf, size))
    return -1;

  /* the import stub of the SDK version call: its GOT slot, then the one `jmp [rip+slot]` */
  uint64_t slot = 0;
  *why = "Hmd2's SDK version import";
  if (!has(&m, m.jmprel, m.jmprelsz))
    return -1;
  for (uint64_t i = 0; i + 24 <= m.jmprelsz; i += 24) {
    const uint8_t *r = elf + m.jmprel + i;
    if (!symbol_is(&m, r64(r + 8) >> 32, NID_SDK_VERSION))
      continue;
    if (slot)
      return -1;
    slot = r64(r);
  }
  uint64_t stub = 0;
  *why = "Hmd2's SDK version stub";
  for (uint64_t i = 0; slot && i + 16 <= m.text_size; i++)
    if (m.text[i] == 0xff && m.text[i + 1] == 0x25 && rip(&m, i + 2, 0) == slot) {
      if (stub)
        return -1;
      stub = m.text_va + i;
      memcpy(p->hmd_sdk_orig, m.text + i, 6);
    }
  if (!stub)
    return -1;

  /* cmp qword [rbx+0xa20], 0; jne; lea rsi, [rip+..]; lea rdx, [rip+shader] */
  static const uint8_t cmp[8] = {0x48, 0x83, 0xbb, 0x20, 0x0a, 0, 0, 0};
  uint64_t shader = 0;
  *why = "Hmd2's reprojection shader";
  for (uint64_t i = 0; i + 32 <= m.text_size; i++) {
    const uint8_t *t = m.text + i;
    if (memcmp(t, cmp, 8) != 0)
      continue;
    unsigned j = t[8] == 0x75 ? 10 : t[8] == 0x0f && t[9] == 0x85 ? 14 : 0;
    if (!j || memcmp(t + j, "\x48\x8d\x35", 3) != 0 || memcmp(t + j + 7, "\x48\x8d\x15", 3) != 0)
      continue;
    if (shader)
      return -1;
    shader = rip(&m, i + j + 10, 0);
  }
  uint64_t off;
  if (!shader || (shader & 0xff) || segment_of(&m, shader, &off) < 0)
    return -1;
  p->hmd_sdk_plt = (unsigned)stub, p->hmd_shader_va = (unsigned)shader;
  return 0;
}

int fw_find_videoout(struct fw_profile *p, const uint8_t *elf, size_t size, const char **why) {
  struct image m;
  *why = "VideoOut isn't a library";
  if (image_open(&m, elf, size))
    return -1;

  /* mov ecx, 0x400 (the param.json bit) .. mov [rip+layout], ecx, a few instructions on */
  uint64_t layout = 0;
  *why = "VideoOut's layout flag";
  for (uint64_t i = 0; i + 48 <= m.text_size; i++) {
    if (memcmp(m.text + i, "\xb9\x00\x04\x00\x00", 5) != 0)
      continue;
    for (unsigned k = 5; k < 40; k++) {
      if (m.text[i + k] != 0x89 || m.text[i + k + 1] != 0x0d)
        continue;
      uint64_t to = rip(&m, i + k + 2, 0);
      int fl = segment_of(&m, to, 0);
      if (fl < 0 || !(fl & 2))
        continue;
      if (layout)
        return -1;
      layout = to;
      break;
    }
  }
  if (!layout)
    return -1;

  uint64_t fn = 0, len = 0;
  *why = "VideoOut's buffer attribute call";
  for (uint64_t i = 1; i < m.symsz / 24; i++) {
    const uint8_t *s = symbol_is(&m, i, NID_ENHANCED_ATTR);
    if (s && r16(s + 6) && r64(s + 8))
      fn = r64(s + 8), len = r64(s + 16);
  }
  if (fn < m.text_va || fn - m.text_va >= m.text_size || !len || len > 0x400 || len > m.text_size - (fn - m.text_va))
    return -1;
  uint64_t at = fn - m.text_va, end = at + len;

  /* the five process-wide flags: mov dword [a], 1; mov dword [b], 1; mov byte [c], 0; [d], 1; [e], 1 */
  unsigned flags[5];
  *why = "VideoOut's five flags";
  while (at + 41 <= end && !(m.text[at] == 0xc7 && m.text[at + 1] == 0x05))
    at++;
  if (at + 41 > end)
    return -1;
  for (unsigned i = 0; i < 5; i++) {
    static const uint8_t value[5] = {1, 1, 0, 1, 1};
    unsigned dword = i < 2;
    const uint8_t *t = m.text + at;
    if (t[0] != (dword ? 0xc7 : 0xc6) || t[1] != 0x05 || (dword ? r32(t + 6) : t[6]) != value[i])
      return -1;
    uint64_t to = rip(&m, at + 2, dword ? 4 : 1);
    int fl = segment_of(&m, to, 0);
    if (fl < 0 || !(fl & 2))
      return -1;
    flags[i] = (unsigned)to;
    at += dword ? 10 : 7;
  }

  /* the port is looked up right after them, and released by the function's last call */
  uint64_t lookup = 0, release = 0;
  *why = "VideoOut's port lookup and release";
  for (; at + 5 <= end; at++) {
    if (m.text[at] != 0xe8)
      continue;
    uint64_t to = rip(&m, at + 1, 0);
    if (to < m.text_va || to - m.text_va >= m.text_size || (to & 0xf))
      continue;
    if (!lookup)
      lookup = to;
    release = to;
    at += 4;
  }
  if (!lookup || release == lookup || lookup - release != 0x40) /* side by side in every build so far */
    return -1;
  p->vo_layout = (unsigned)layout, p->vo_lookup = (unsigned)lookup, p->vo_release = (unsigned)release;
  memcpy(p->vo_flags, flags, sizeof flags);
  return 0;
}

/* both sites hold the same instructions in every build the patterns below match: je -> a 6-byte nop, and
 * mov rdi, r12; mov rsi, r15; call -> xor eax, eax; jmp <the function's exit> */
static void av_sites(struct fw_profile *p, uint64_t layout, uint64_t mode, uint32_t jump) {
  memset(p->av, 0, sizeof p->av);
  p->av[0].va = layout, p->av[0].len = 6;
  memcpy(p->av[0].orig, "\x0f\x84\xfd\0\0\0", 6);
  memcpy(p->av[0].patch, "\x66\x0f\x1f\x44\0\0", 6);
  p->av[1].va = mode, p->av[1].len = 7;
  memcpy(p->av[1].orig, "\x4c\x89\xe7\x4c\x89\xfe\xe8", 7);
  memcpy(p->av[1].patch, "\x31\xc0\xe9", 3);
  memcpy(p->av[1].patch + 3, &jump, 4);
}

int fw_find_av(struct fw_profile *p, const uint8_t *elf, size_t size, const char **why) {
  struct image m;
  *why = "the AV service isn't a program";
  if (image_open(&m, elf, size))
    return -1;

  /* 1. cmp r12d, 1; ja; test eax, 0x200000; sete al; test r13d, r13d; setne cl; or cl, al; je <refused> */
  static const uint8_t layout[] = {0x41, 0x83, 0xfc, 0x01, 0x77, 0x16, 0xa9, 0, 0, 0x20, 0, 0x0f, 0x94, 0xc0,
                                   0x45, 0x85, 0xed, 0x0f, 0x95, 0xc1, 0x08, 0xc1, 0x0f, 0x84, 0xfd, 0, 0, 0};
  static const uint8_t all[sizeof layout] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  *why = "the AV service's layout check";
  int64_t a = only(&m, layout, all, sizeof layout);
  if (a < 0)
    return -1;

  /* 2. test eax, eax; js; mov rdi, r12; mov rsi, r15; call; mov ecx, eax; mov eax, 0x802a000e; test r14b, 1 */
  static const uint8_t mode[] = {0x85, 0xc0, 0x0f, 0x88, 0, 0, 0, 0, 0x4c, 0x89, 0xe7, 0x4c, 0x89, 0xfe, 0xe8, 0, 0, 0, 0,
                                 0x89, 0xc1, 0xb8, 0x0e, 0, 0x2a, 0x80, 0x41, 0xf6, 0xc6, 0x01};
  static const uint8_t mode_mask[sizeof mode] = {1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0,
                                                 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  *why = "the AV service's video mode check";
  int64_t b = only(&m, mode, mode_mask, sizeof mode);
  if (b < 0)
    return -1;
  /* the patch returns 0 through the function's exit: the js above it goes to `mov eax, 0x802a0005`, which falls
   * into lea rcx, [rip+..]; mov rcx, [rcx]; cmp rcx, [rbp-0x30] */
  uint64_t site = (uint64_t)b + 8, fail = rip(&m, (uint64_t)b + 4, 0) - m.text_va, exit = fail + 5;
  *why = "the AV service's exit after the video mode check";
  if (exit >= m.text_size || m.text_size - exit < 14 || memcmp(m.text + fail, "\xb8\x05\x00\x2a\x80", 5) != 0 ||
      memcmp(m.text + exit, "\x48\x8d\x0d", 3) != 0 || memcmp(m.text + exit + 7, "\x48\x8b\x09\x48\x3b\x4d\xd0", 7) != 0 ||
      exit <= site + 7 || exit - site - 7 > 0x1000)
    return -1;
  uint32_t jump = (uint32_t)(exit - site - 7);

  av_sites(p, m.text_va + (uint64_t)a + 22, m.text_va + site, jump);
  return 0;
}

#define FOUND "TGOVR found v1 FW %s"
int fw_found_write(const struct fw_profile *p, char *out, size_t cap) {
  int n = snprintf(out, cap, FOUND " %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x\n", p->name, p->hmd_sdk_plt, p->hmd_shader_va,
                   p->shader_src_dwords, p->shader_out_dwords, p->vo_layout, p->vo_lookup, p->vo_release, p->vo_flags[0],
                   p->vo_flags[1], p->vo_flags[2], p->vo_flags[3], p->vo_flags[4], (unsigned)p->av[0].va, (unsigned)p->av[1].va, r32(p->av[1].patch + 3),
                   r32(p->hmd_sdk_orig + 2));
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

int fw_found_read(struct fw_profile *p, const char *text) {
  char head[48];
  unsigned v[16];
  int n = snprintf(head, sizeof head, FOUND " ", p->name);
  if (n <= 0 || strncmp(text, head, (size_t)n) != 0 || !strchr(text, '\n') ||
      sscanf(text + n, "%x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7],
             &v[8], &v[9], &v[10], &v[11], &v[12], &v[13], &v[14], &v[15]) != 16)
    return -1;
  for (int i = 0; i < 16; i++)
    if (!v[i])
      return -1;
  p->hmd_sdk_plt = v[0], p->hmd_shader_va = v[1], p->shader_src_dwords = v[2], p->shader_out_dwords = v[3];
  p->vo_layout = v[4], p->vo_lookup = v[5], p->vo_release = v[6];
  memcpy(p->vo_flags, v + 7, sizeof p->vo_flags);
  memcpy(p->hmd_sdk_orig, "\xff\x25", 2); /* jmp [rip+slot] */
  memcpy(p->hmd_sdk_orig + 2, &v[15], 4);
  av_sites(p, v[12], v[13], v[14]);
  return 0;
}
