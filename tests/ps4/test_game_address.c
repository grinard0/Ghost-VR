// SPDX-License-Identifier: GPL-3.0-or-later
// Where the payload looks for a game (main.c's own functions, extracted by run.sh) on a simulated console. Up to 13.60 a
// PS4 game's eboot is at 0x400000. On 14.x the console puts it somewhere else at every start: Blood & Truth on 14.23,
// 12-26, agent.log "game module 0 /app0/eboot.bin: base 0x56e04000", and TGOVR looked at 0x400000 all the same ("imports
// not bound", "eboot code range not readable", "no breakpoint possible (entry 0x65e940)"), so it never got in and the
// game showed "Connect PlayStation VR". Built twice: OLD is the main.c of that run (8eb5c88).
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* <elf.h>, as far as main.c's functions use it (a Mac has none) */
typedef struct { uint8_t e_ident[16]; uint16_t e_type, e_machine; uint32_t e_version; uint64_t e_entry, e_phoff, e_shoff; uint32_t e_flags;
                 uint16_t e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx; } Elf64_Ehdr;
typedef struct { uint32_t p_type, p_flags; uint64_t p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align; } Elf64_Phdr;
typedef struct { uint32_t st_name; uint8_t st_info, st_other; uint16_t st_shndx; uint64_t st_value, st_size; } Elf64_Sym;
typedef struct { uint64_t r_offset, r_info; int64_t r_addend; } Elf64_Rela;
#define ELF64_R_SYM(i) ((i) >> 32)
#define PT_LOAD 1

static int fails, checks;
#define EXPECT(what, cond) do { checks++; if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } } while (0)
static char g_log[1 << 14];
static void say(const char *f, ...) {
  va_list ap;
  size_t n = strlen(g_log);
  va_start(ap, f), vsnprintf(g_log + n, sizeof g_log - n - 2, f, ap), va_end(ap), strcat(g_log, "\n");
}
static char g_title[16] = "CUSA11098";
static char g_eboot_file[512];
static int sim_open(const char *path, int how) { return strstr(path, "patch0-union") ? open(g_eboot_file, how) : -1; }

/* -- the console: the kernel's records of the game's modules, and the game's memory -------------------------------- */
#define K 0xffff800000000000ull
#define CODE 0x2000000ull  /* the eboot's code, 32 MB */
#define SLOT 0x2100010ull  /* where sceKernelUsleep's import is, from the image's start */
#define PLUGIN 0x81c000000ull
#define ENTRY 0x25e940ull  /* Blood & Truth 1.10's: 0x65e940 in that log */
static uint64_t g_at;      /* where the eboot is */
static uint8_t g_kernel[0x10000], g_probe; /* the byte at the entry point */
static uint64_t g_import = 0x800012340ull;
static intptr_t kernel_get_proc(pid_t pid) { return (intptr_t)K; }
static int kernel_copyout(uint64_t a, void *b, size_t n) {
  if (a < K || a + n > K + sizeof g_kernel) return -1;
  return memcpy(b, g_kernel + (a - K), n), 0;
}
static int pt_copyout(pid_t pid, uint64_t a, void *b, size_t n) {
  if (a == g_at + SLOT && n == 8) return memcpy(b, &g_import, 8), 0;
  if (a == g_at + ENTRY && n == 1) return *(uint8_t *)b = g_probe, 0;
  return -1; /* nothing mapped there */
}
static int pt_vm_entry_at(pid_t pid, uint64_t a, uint64_t *s, uint64_t *e, unsigned *prot) {
  if (a < g_at || a >= g_at + CODE) return -1;
  return *s = g_at, *e = g_at + CODE, *prot = 5, 0;
}
static uint64_t g_unresolved = 0x7ff000000ull;
static void find_unresolved(pid_t pid) {}
static void put(uint64_t at, const void *b, size_t n) { memcpy(g_kernel + at, b, n); }
static void put64(uint64_t at, uint64_t v) { put(at, &v, 8); }
static void module(uint64_t at, uint64_t next, uint64_t handle, uint64_t base, const char *path, uint64_t dyn) {
  put64(at, next ? K + next : 0), put64(at + 8, K + at + 0x200), put64(at + 0x28, handle), put64(at + 0x30, base);
  put64(at + 0x40, 0x3000000), put64(at + 0x148, dyn ? K + dyn : 0), put(at + 0x200, path, strlen(path) + 1);
}
static void console(uint64_t at) {
  memset(g_kernel, 0, sizeof g_kernel), g_log[0] = 0, g_at = at, g_probe = 0x55;
  put64(0x3e8, K + 0x1000);
  module(0x1000, 0x2000, 0, at, "/app0/eboot.bin", 0x4000);
  module(0x2000, 0x3000, 0x40, PLUGIN, "/app0/prx/plugin.prx", 0x4000);
  module(0x3000, 0, 1, 0x800000000ull, "/libkernel.sprx", 0);
  const char names[] = "\0" "1jfXLRVzisc#A#B";
  Elf64_Sym sym[2] = {{0}, {.st_name = 1}};
  Elf64_Rela rel = {.r_offset = SLOT, .r_info = 1ull << 32 | 7};
  put64(0x4028, K + 0x5000), put64(0x4030, sizeof sym), put64(0x4038, K + 0x6000), put64(0x4040, sizeof names);
  put64(0x4048, K + 0x7000), put64(0x4050, sizeof rel);
  put(0x5000, sym, sizeof sym), put(0x6000, names, sizeof names), put(0x7000, &rel, sizeof rel);
}
#define open sim_open
#include "game_address_src.inc"
#undef open

static void eboot_file(const char *dir) { /* a fake-signed file's start: its segment table, then the ELF header */
  uint8_t b[0x1000] = {0};
  *(uint32_t *)b = 0x1D3D154F, *(uint16_t *)&b[0x18] = 2;
  Elf64_Ehdr *eh = (void *)(b + 0x20 + 64);
  memcpy(eh->e_ident, "\x7f" "ELF", 4), eh->e_phoff = sizeof *eh, eh->e_phnum = 1, eh->e_entry = ENTRY;
  Elf64_Phdr *ph = (void *)(eh + 1);
  ph->p_type = PT_LOAD, ph->p_vaddr = 0, ph->p_filesz = CODE;
  snprintf(g_eboot_file, sizeof g_eboot_file, "%s/eboot.bin", dir);
  int fd = open(g_eboot_file, O_CREAT | O_TRUNC | O_WRONLY, 0644);
  if (fd < 0 || write(fd, b, sizeof b) != sizeof b) puts("FAIL can't write the stand-in eboot"), fails++;
  close(fd);
}

static void game_at(uint64_t at) {
  char what[96];
#define SAY(t) (snprintf(what, sizeof what, "game at 0x%lx: %s", (unsigned long)at, t), what)
  console(at), g_eboot_end = 0;
  EXPECT(SAY("its modules are read"), read_game_imports(1) == 2);
  EXPECT(SAY("its imports are found where they are"), slot_of("1jfXLRVzisc") == at + SLOT);
  EXPECT(SAY("its plugin's too"), g_nslots == 2 && g_slots[1].slot == PLUGIN + SLOT);
  EXPECT(SAY("the imports read as bound"), slots_bound(1));
  uint64_t entry = eboot_entry();
  uint8_t b = 0;
  EXPECT(SAY("the entry point"), entry == at + ENTRY && pt_copyout(1, entry, &b, 1) == 0 && b == 0x55);
  find_eboot_text(1);
  EXPECT(SAY("the end of its code"), g_eboot_end == at + CODE && !strstr(g_log, "not readable"));
  EXPECT(SAY("an address in its code is the game's"), game_code_at(1, at + 0x1234) == 1);
  EXPECT(SAY("one in its plugin too"), game_code_at(1, PLUGIN + 0x1234) == 1);
  EXPECT(SAY("one in a system library isn't"), game_code_at(1, 0x800001234ull) == 0);
  EXPECT(SAY("one below the game isn't"), game_code_at(1, at - 0x4000) == 0);
}

int main(int argc, char **argv) {
  eboot_file(argc > 1 ? argv[1] : ".");
  game_at(0x400000);    /* 13.60 and older */
  game_at(0x56e04000);  /* 14.23, the run above */
  game_at(0x400000);    /* and nothing of the last game stays */
  game_at(0x4cde0000);  /* another start, another place */
#ifdef NEW
  console(0), read_game_imports(1); /* a record without the address: as before */
  EXPECT("a record without its address: 0x400000", slot_of("1jfXLRVzisc") == 0x400000 + SLOT);
#endif
  printf("test_game_address: %d checks, %s\n", checks, fails ? "FAILED" : "all ok");
  return fails != 0;
}
