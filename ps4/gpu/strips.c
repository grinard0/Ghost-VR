/* The compositor's Lanczos-3 (compose.c) for whole frames, at a fraction of its reads.
 *
 * compose.c reads 6x6 texels for every pixel of every layer. Blood & Truth hands over two full layers (the
 * scene and an overlay), 72 reads a pixel, and a pass took 7.5 ms of its 16.7 ms frames (console, 12-26),
 * time the game's own dynamic resolution then didn't have. But the eye picture's columns and rows are
 * each spread by their own formula (core/warp.h): the texel columns under a pixel depend only on its
 * column, the texel rows only on its row, and the eye picture has 2 to 3 pixels to a texel. So here a
 * thread goes down one column of STRIP_H pixels: each texel row it comes to is filtered across once (6
 * reads), the last six such rows are kept, and every pixel is those six weighted. About 3 reads a pixel
 * and layer instead of 36.
 *
 * The threads of a group are STRIP_W columns side by side, so they all are on the same row: the weights
 * down come from a table the agent makes (agent/compose.c rows_build) into scalar registers, and the
 * loops are the same for the whole group. The weights across are each thread's own, worked out once.
 *
 * Kept from ringing in both directions: a filtered row between the two nearest texels, a pixel between the
 * two nearest filtered rows (compose.c: inside the four nearest texels' range). Against the ideal picture of six
 * 4K game pictures that is 0.0 to 0.2 dB from compose.c's, at every eye size (tests/ps4/test_strips.c); looser
 * limits win back 0.05 at most.
 *
 * LAYERS: how many layers the frame has (one shader for each: the registers a layer takes are only taken when
 * it's there). A layer's alpha goes through the same filter as its colour.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define COMPOSE_PARTS
#include "compose.c"

#ifndef LAYERS
#define LAYERS 1
#endif
#define STRIP_W 64
#define STRIP_H 32
#define INLINE static inline __attribute__((always_inline))

/* v kept between a and b, whichever is larger */
#ifdef __AMDGPU__
#define BETWEEN(v, a, b) __builtin_amdgcn_fmed3f((v), (a), (b))
#else
#define BETWEEN(v, a, b) mn(mx((v), mn((a), (b))), mx((a), (b)))
#endif
/* a thread's place in one layer */
struct strip {
  float w[6]; /* across: the texel columns' weights and numbers */
  int xs[6];
  float r[6], g[6], b[6], a[6]; /* the last six texel rows, filtered across */
  int next;                     /* the texel row to read next */
};

INLINE void strip_start(struct strip *s, KL *l, float tx) {
  float ppx = (tx * l->sx + l->ox) * l->tw - 0.5f, fpx = FLOOR(ppx);
  lanczos3(ppx - fpx, s->w);
  float sum = 1.0f / (s->w[0] + s->w[1] + s->w[2] + s->w[3] + s->w[4] + s->w[5]);
  for (int i = 0; i < 6; i++) {
    s->w[i] *= sum;
    s->xs[i] = clampi((int)fpx - 2 + i, (int)l->x0, (int)l->x1 - 1);
    s->r[i] = s->g[i] = s->b[i] = s->a[i] = 0;
  }
  s->next = STRIP_NONE;
}

#define ACROSS(c) (t0.c * s->w[0] + t1.c * s->w[1] + t2.c * s->w[2] + t3.c * s->w[3] + t4.c * s->w[4] + t5.c * s->w[5])
#define DOWN(v) \
  BETWEEN(v[0] * row->w[0] + v[1] * row->w[1] + v[2] * row->w[2] + v[3] * row->w[3] + v[4] * row->w[4] + v[5] * row->w[5], v[2], v[3])
INLINE void push(float v[6], float x) { v[0] = v[1], v[1] = v[2], v[2] = v[3], v[3] = v[4], v[4] = v[5], v[5] = x; }

/* the layer on the next row down (its alpha only when asked) */
INLINE float4 strip_next(struct strip *s, KL *l, ROWS *row, int alpha) {
  int base = row->base, ya = (int)l->y0, yb = (int)l->y1 - 1;
  int y = s->next < base - 2 ? base - 2 : s->next;
  for (; y <= base + 3; y++) {
    int yy = clampi(y, ya, yb);
    float4 t0 = LOAD(l->t, s->xs[0], yy), t1 = LOAD(l->t, s->xs[1], yy), t2 = LOAD(l->t, s->xs[2], yy);
    float4 t3 = LOAD(l->t, s->xs[3], yy), t4 = LOAD(l->t, s->xs[4], yy), t5 = LOAD(l->t, s->xs[5], yy);
    push(s->r, BETWEEN(ACROSS(x), t2.x, t3.x));
    push(s->g, BETWEEN(ACROSS(y), t2.y, t3.y));
    push(s->b, BETWEEN(ACROSS(z), t2.z, t3.z));
    if (alpha)
      push(s->a, BETWEEN(ACROSS(w), t2.w, t3.w));
  }
  s->next = y;
  float4 v;
  v.x = DOWN(s->r), v.y = DOWN(s->g), v.z = DOWN(s->b);
  v.w = alpha ? DOWN(s->a) : 1.0f;
  return v;
}

/* the layer over what is there, as compose_pixel puts it */
INLINE float4 strip_over(float4 c, struct strip *s, KL *l, ROWS *row, int gx, float tx) {
  if (row->base == STRIP_NONE || gx < l->strip0 || gx >= l->strip1)
    return c;
  float4 v = strip_next(s, l, row, 1);
  float ty = row->ty, u = tx * l->sx + l->ox;
  float a = v.w * l->amul + l->aadd;
  a *= sat(SQRT(tx * tx + ty * ty) * l->rmul + l->radd);
  a = u >= 0 && u <= 1 && ab(tx) <= l->cellx ? a : 0;
  c.x += (v.x - c.x) * a, c.y += (v.y - c.y) * a, c.z += (v.z - c.z) * a;
  return c;
}

INLINE void strip(K *k, int gx, int gy, int lane) {
  int x = gx * STRIP_W + lane, y = gy * STRIP_H, end = y + STRIP_H < k->h ? y + STRIP_H : k->h;
  if (x >= k->w)
    return;
  float tx = k->tx0 + LOAD1(k->colu, x) * k->tdx;
  int plain = (float)x < k->split;
  struct strip s0;
  strip_start(&s0, &k->layer[0], tx);
#if LAYERS > 1
  struct strip s1;
  strip_start(&s1, &k->layer[1], tx);
#endif
#if LAYERS > 2
  struct strip s2;
  strip_start(&s2, &k->layer[2], tx);
#endif
  for (; y < end; y++) {
    float4 c = strip_next(&s0, &k->layer[0], &k->rows[0][y], 0);
#if LAYERS > 1
    c = strip_over(c, &s1, &k->layer[1], &k->rows[1][y], gx, tx);
#endif
#if LAYERS > 2
    c = strip_over(c, &s2, &k->layer[2], &k->rows[2][y], gx, tx);
#endif
    finish_pixel(k, c, tx, k->rows[0][y].ty, plain, x, y);
  }
}

#ifdef __AMDGPU__
/* the entry point (tools/gcn_cc.py): groups of 64x1 threads */
__attribute__((always_inline)) void strips_main(K *k, int gx, int gy, int tx, int ty) { strip(k, gx, gy, tx); }
#else
/* the host's name for each count of layers */
#define STRIPS_NAME2(n) strips_host_##n
#define STRIPS_NAME(n) STRIPS_NAME2(n)
void STRIPS_NAME(LAYERS)(K *k, int gx, int gy, int lane) { strip(k, gx, gy, lane); }
#endif
