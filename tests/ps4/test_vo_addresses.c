// SPDX-License-Identifier: GPL-3.0-or-later
// VideoOut's addresses on their way from TGOVR's payload (main.c fills the agent's header) to the agent (ps5compat.c
// uses them), both extracted by run.sh. For every firmware in core/fw/firmware.h, and for 14.42, which isn't in it and
// goes by what the payload found on the console (fwfind.c): the agent used to look the firmware up in the table itself,
// so there it would have left the layout gate shut and the headset buffers' pitch unread.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include "fw/firmware.h"
typedef unsigned char u8;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
#include "vo_payload_header.inc"
#include "vo_agent_header.inc"
_Static_assert(sizeof(struct a_header) == sizeof(struct agent_header), "one header, two views");

static int fails, checks;
#define EXPECT(cond, ...) do { checks++; if (!(cond)) { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static const struct fw_profile *g_fw;
static void payload_fills(struct a_header *hdr) {
#include "vo_payload_fill.inc"
}

/* the console's VideoOut: an image with the lookup and release functions where this firmware has them */
enum { SIZE = 0x44000, PORT = 0x4e100200 };
static u8 *g_image, g_before[SIZE], g_port[0x1000];
static u8 *g_wrapper = g_port;
static int g_looked, g_released, g_enhanced;
static void *port_lookup(int h) { g_looked += h == PORT; return h == PORT ? (void *)&g_wrapper : 0; }
static void port_release(void *w) { g_released += w == (void *)&g_wrapper; }
static void jump_to(u8 *at, void *fn) { /* mov rax, fn; jmp rax */
  at[0] = 0x48, at[1] = 0xb8, memcpy(at + 2, &fn, 8), at[10] = 0xff, at[11] = 0xe0;
}
static u64 vr2_find_module(const char *name) { return strcmp(name, "libSceVideoOut.sprx") ? 0 : 7; }
static u64 vr2_module_base(u64 h) { return h == 7 ? (u64)(uintptr_t)g_image : 0; }
/* the devkit call: the port's own field, and from 9.00 on five flags for the whole process */
static int enhanced(int h) {
  g_enhanced += h == PORT;
  for (int i = 0; i < 5; i++)
    if (g_fw->vo_flags[i])
      memset(g_image + g_fw->vo_flags[i], 0xee, i < 2 ? 4 : 1);
  return 0;
}
static int (*sceVideoOutEnhancedAttribute)(int) = enhanced;
static int sceVideoOutRegisterBuffers2(int h, int set, int s, void **b, int n, const void *a, int c, const void *o) { return 0; }
static u32 g_display_pitch;
#define LOG(...) ((void)0)
struct agent_header tgovr_hdr;
#include "vo_agent_src.inc"

static void one(const struct fw_profile *p) {
  struct a_header h;
  memset(&h, 0, sizeof h);
  g_fw = p;
  payload_fills(&h);
  memcpy(&tgovr_hdr, &h, sizeof h); /* the bytes the payload writes into the game */

  for (int i = 0; i < SIZE; i++)
    g_image[i] = (u8)(i * 7 + 1);
  jump_to(g_image + p->vo_lookup, (void *)port_lookup);
  jump_to(g_image + p->vo_release, (void *)port_release);
  memcpy(g_before, g_image, SIZE);

  ps5compat_allow_vr_layout();
  u32 one = 1;
  memcpy(g_before + p->vo_layout, &one, 4);
  EXPECT(!memcmp(g_image, g_before, SIZE), "%s: the layout gate opened, and nothing else written", p->name);

  u32 attr[32] = {0, 1};
  u32 *rec = (u32 *)(g_port + 0x248 + 2 * 0x108 + 0xa0);
  rec[3] = 4000, rec[5] = 4096;
  g_looked = g_released = g_enhanced = 0, g_display_pitch = 0;
  EXPECT(register_buffers2(PORT, 2, 0, 0, 3, attr, 0, 0) == 0, "%s: buffers registered", p->name);
  EXPECT(g_enhanced == 1, "%s: the port takes linear buffers", p->name);
  EXPECT(!memcmp(g_image, g_before, SIZE), "%s: the process-wide flags put back", p->name);
  EXPECT(g_looked == 1 && g_released == 1, "%s: port looked up %d, released %d", p->name, g_looked, g_released);
  EXPECT(g_display_pitch == 4096, "%s: pitch %u, VideoOut's is 4096", p->name, g_display_pitch);
}

int main(void) {
  g_image = mmap(0, SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (g_image == MAP_FAILED)
    return printf("FAIL no image\n"), 1;
  int n = 0;
  for (unsigned v = 0x500; v < 0x1500; v++) {
    const struct fw_profile *p = fw_profile(v);
    if (p)
      one(p), n++;
  }
  EXPECT(n >= 32, "%d firmwares in the table", n);
  struct fw_profile found = *fw_profile(0x1423); /* as fwfind.c hands it over */
  found.version = 0x1442, found.name = "14.42 (found)";
  EXPECT(!fw_profile(0x1442), "14.42 isn't in the table");
  one(&found);
  printf("%s: test_vo_addresses, %d firmwares and 14.42 found, %d checks\n", fails ? "FAIL" : "ok", n, checks);
  return fails != 0;
}
