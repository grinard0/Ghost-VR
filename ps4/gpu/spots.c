/* Texels of the game's eye picture at even distances, into a small picture the CPU can read: taken before and after the
 * compositor reads the whole of it, the two say where the game drew over it meanwhile (agent/reuse.c).
 * Built for the PS4's GPU (gfx701) by tools/gcn_cc.py into agent/spots_gcn.h; tests/ps4/test_eye_reuse.c runs the same code.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int8 __attribute__((ext_vector_type(8)));

/* agent/reuse.c struct spots_k: the same 96 bytes */
struct sk {
  int8 src, dst;        /* 0, 32: the eye picture, read as UNORM; ours, linear RGBA8 */
  float x0, y0, dx, dy; /* 64: the part of it the eye sees, texels, and the step from one place to the next */
  int cols, rows;       /* 80 */
  int pad[2];
};
_Static_assert(sizeof(struct sk) == 96, "agent/reuse.c struct spots_k");

#ifdef __AMDGPU__
#define K __attribute__((address_space(4))) const struct sk
float4 img_load(int dmask, int x, int y, int8 t, int te, int cp) __asm("llvm.amdgcn.image.load.2d.v4f32.i32");
void img_store(float4 c, int dmask, int x, int y, int8 t, int te, int cp) __asm("llvm.amdgcn.image.store.2d.v4f32.i32");
#define LOAD(t, x, y) img_load(15, (x), (y), (t), 0, 0)
#define STORE(c, t, x, y) img_store((c), 15, (x), (y), (t), 0, 0)
#else
#define K const struct sk
float4 LOAD_host(int8 t, int x, int y);
void STORE_host(float4 c, int8 t, int x, int y);
#define LOAD(t, x, y) LOAD_host((t), (x), (y))
#define STORE(c, t, x, y) STORE_host((c), (t), (x), (y))
#endif

static inline __attribute__((always_inline)) void spot(K *k, int i, int j) {
  if (i >= k->cols || j >= k->rows)
    return;
  const float x = k->x0 + ((float)i + 0.5f) * k->dx, y = k->y0 + ((float)j + 0.5f) * k->dy;
  STORE(LOAD(k->src, (int)x, (int)y), k->dst, i, j);
}

#ifdef __AMDGPU__
__attribute__((always_inline)) void spots_main(K *k, int gx, int gy, int tx, int ty) {
  spot(k, gx * 8 + tx, gy * 8 + ty);
}
#else
void spots_host(K *k, int x, int y) { spot(k, x, y); }
#endif
