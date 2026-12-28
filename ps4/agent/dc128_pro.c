/* DRIVECLUB as on a PS4 Pro: twice the graphics units, for a sharper picture (dc128_sites.h DC_PRO_TABLE has why and
 * from whom; payload/driveclub.c puts the jumps and the changed branches in, payload/promode.c starts the game so).
 *
 *   dc_unpack_hook   a depth picture unpacked in place: nothing is packed, so there is nothing to do but what the function
 *                    ends with. It is also where the scene's depth is, told by the game itself
 *   dc_heaps_hook    more memory for its pictures, when they are larger
 *   dc_vram_hook     the display buffers' memory, padded and aligned as a Pro lays them out
 *   dc_screen_hook   and that layout in the registers the game draws into them with
 *   dc_pro_tick      the size of the picture, where two of the game's shaders have it written in
 * SPDX-License-Identifier: GPL-3.0-only */
#include "dc128.h"

/* The game's threads may be building two frames at once; the submit thread reads it. */
static volatile u32 g_pro_lock;
static struct dc_depth g_pro_depth;
void dc_pro_depth(struct dc_depth *o) {
  dc_lock(&g_pro_lock);
  *o = g_pro_depth;
  dc_unlock(&g_pro_lock);
}

void dc_unpack_hook(struct dc_regs *r) {
  const u64 context = r->rdi, picture = r->rsi;
  const u32 *t = (const u32 *)(picture + 4); /* DB_Z_INFO, stencil's, Z read, stencil's, Z write, stencil's, size */
  const u32 w = ((t[6] & 0x7ff) + 1) * 8, h = ((t[6] >> 11 & 0x7ff) + 1) * 8;
  if ((t[0] & 3) == 3 && t[2] && w >= dc_wide() && h >= dc_high()) { /* 32-bit floats, the screen's size: the scene's copy */
    const struct dc_depth d = {(u64)t[2] << 8, t[0], w, h};
    dc_lock(&g_pro_lock);
    const int other = g_pro_depth.base != d.base || g_pro_depth.w != d.w || g_pro_depth.h != d.h || g_pro_depth.z_info != d.z_info;
    g_pro_depth = d;
    dc_unlock(&g_pro_lock);
    static u32 n;
    if (other)
      LOG_FIRST(n, 6, "dc128: the scene's depth: 0x%lx, %ux%u, info %x (as the game says)", d.base, w, h, d.z_info);
  }
  ((void (*)(u64, u32))(g_dc.base + DC_CTX_STATE_1))(context, 0);
  ((void (*)(u64))(g_dc.base + DC_CTX_STATE_2))(context);
  ((void (*)(u64))(g_dc.base + DC_CTX_STATE_3))(context);
  ((void (*)(u64, u64, u32, u64))(g_dc.base + DC_CTX_SETTLE))(context, picture, 0, 0);
}

static int same(const char *a, const char *b) {
  while (*a && *a == *b)
    a++, b++;
  return *a == *b;
}
void dc_heaps_hook(struct dc_regs *r) {
  static const struct {
    const char *name;
    u32 more;
  } k[] = {{"VideoPrivate", 0x10000000}, {"VRAM_RENDERING", 0x10000000}, {"MagicMemory", 0x1000000}};
  const char *name = (const char *)r->rsi;
  if (!g_dc.shape)
    return;
  for (u32 i = 0; i < sizeof k / sizeof k[0]; i++)
    if (same(name, k[i].name)) {
      static u32 n;
      LOG_FIRST(n, 6, "dc128: %s: %lu MB and %u more", name, (u64)(u32)r->rax >> 20, k[i].more >> 20);
      r->rax += k[i].more;
      return;
    }
}

/* A Pro's display buffer: rows in 128s. The size the game asks for has them in 64s. */
static u32 screen_bytes(void) { return dc_wide() * 4 * ((dc_high() + 127) & ~127u); }
void dc_vram_hook(struct dc_regs *r) {
  const u32 size = (u32)r->rsi, plain = dc_wide() * 4 * dc_high(), most = dc_wide() * 4 * ((dc_high() + 63) & ~63u);
  if (size < plain || size > most)
    return;
  r->rsi = screen_bytes();
  if ((u32)r->rdx < 0x10000)
    r->rdx = 0x10000;
}

void dc_screen_hook(struct dc_regs *r) {
  const u64 at[2] = {*(const u64 *)(r->rbx + 0x28), *(const u64 *)(r->rbx + 0x30)};
  for (int i = 0; i < 2; i++) {
    if (!at[i])
      continue;
    volatile u32 *t = (volatile u32 *)(at[i] + 4); /* CB_COLOR0: base, pitch, slice, view, info, attrib */
    LOG("dc128: display buffer %d at 0x%lx: pitch %x, slice %x -> %x, info %x", i, (u64)t[0] << 8, t[1], t[2], screen_bytes() / 256 - 1, t[4]);
    t[2] = screen_bytes() / 256 - 1; /* in tiles of 8x8, less one */
    t[4] |= 1u << 31;                /* ALT_TILE_MODE */
  }
}

/* Two of its shaders have the screen's size in their code: half of it as two whole numbers, and 1 / 1920 and 1 / 1080.
 * Where they are is as gasb07 found it for 2560x1440 with the memory sizes above. Written only over those numbers. */
static const u64 k_dc_size_at[2] = {0x500010fd1cul, 0x5003db69a0ul}; /* the first number; the second is two words on */
#ifndef DC_SHADER_AT
#define DC_SHADER_AT(i) DC_AT(k_dc_size_at[i])
#endif
void dc_pro_tick(u64 now, int (*mapped)(u64 at, u32 n, s32 prot)) {
  static const u32 was[2][2] = {{960, 540}, {0x3a088889, 0x3a72b9d6}};
  static u32 done;
  static u64 next;
  if (!g_dc.pro || !g_dc.shape || done == 3 || now < next)
    return;
  next = now + 250000;
  const float one[2] = {1.0f / (float)dc_wide(), 1.0f / (float)dc_high()};
  u32 is[2][2] = {{dc_wide() / 2, dc_high() / 2}};
  memcpy(is[1], one, 8);
  for (int i = 0; i < 2; i++) {
    if (done >> i & 1 || !mapped(k_dc_size_at[i], 12, 3))
      continue;
    volatile u32 *p = (volatile u32 *)DC_SHADER_AT(i);
    if (p[0] != was[i][0] || p[2] != was[i][1])
      continue;
    p[0] = is[i][0], p[2] = is[i][1];
    done |= 1u << i;
    LOG("dc128: the shader at 0x%lx has the size %ux%u now", k_dc_size_at[i], dc_wide(), dc_high());
  }
}
