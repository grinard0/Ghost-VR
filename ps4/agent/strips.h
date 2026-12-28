/* The tables gpu/strips.c reads: for each layer, a row of six Lanczos-3 weights and the texel row they start from for
 * every row of the eye picture, and the columns of strips the layer is in. Freestanding, for the agent (compose.c)
 * and its tests (tests/ps4/test_strips.c). Made again only when a layer's place or size changes (a game with a dynamic
 * resolution): 2728 rows take some 20 us.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "warp.h"

#define STRIP_COLS 64 /* gpu/strips.c STRIP_W, STRIP_H: a group's columns, and the rows each of its threads goes down */
#define STRIP_ROWS 32
#define STRIP_MAX_LAYERS 3
#define ROW_NONE (-0x10000) /* gpu/compose.c STRIP_NONE */

/* gpu/compose.c struct strip_row */
struct cc_row {
  float w[6];
  int base;
  float ty;
};

#define STRIP_PHASES 256
static float g_strip_w[STRIP_PHASES + 1][6];

/* Lanczos-3 for the texels at distance f + 2 .. f - 3, adding up to 1; between two entries the weights are off by
 * 1e-5 at most */
static void strip_weights_init(void) {
  if (g_strip_w[0][2] != 0)
    return;
  for (int i = 0; i <= STRIP_PHASES; i++) {
    double f = (double)i / STRIP_PHASES, w[6], sum = 0, sp = warp_sin(WARP_PI * f);
    for (int k = 0; k < 6; k++) {
      double d = f + 2 - k;
      /* 3 sin(pi d) sin(pi d / 3) / (pi d)^2; sin(pi (f + n)) = (-1)^n sin(pi f) */
      w[k] = d * d < 1e-12 ? 1 : 3 * (k & 1 ? -sp : sp) * warp_sin(WARP_PI * d / 3) / (WARP_PI * WARP_PI * d * d);
      sum += w[k];
    }
    for (int k = 0; k < 6; k++)
      g_strip_w[i][k] = (float)(w[k] / sum);
  }
}

/* where a layer lies down the eye picture: what its rows depend on */
struct strip_key {
  float ty0, tdy, sy, oy, th, celly;
  int h, over;
};

/* The rows of a layer. v: the pixel rows' places down the view (warp_pixel_table). over: a layer over the first one,
 * which is only where its picture is (the first is everywhere, its edge repeated). */
static void strip_rows(struct cc_row *out, const float *v, const struct strip_key *k) {
  for (int y = 0; y < k->h; y++) {
    struct cc_row *r = &out[y];
    float ty = k->ty0 + v[y] * k->tdy, at = ty * k->sy + k->oy;
    r->ty = ty;
    if (k->over && !(at >= 0 && at <= 1 && ty <= k->celly && ty >= -k->celly)) {
      for (int i = 0; i < 6; i++)
        r->w[i] = 0;
      r->base = ROW_NONE;
      continue;
    }
    float p = at * k->th - 0.5f;
    p = p > -30000 ? p < 30000 ? p : 30000 : -30000;
    int base = (int)p;
    base -= (float)base > p;
    float f = (p - (float)base) * STRIP_PHASES;
    int i = (int)f;
    i = i < 0 ? 0 : i >= STRIP_PHASES ? STRIP_PHASES - 1 : i;
    f -= (float)i;
    for (int n = 0; n < 6; n++)
      r->w[n] = g_strip_w[i][n] + (g_strip_w[i + 1][n] - g_strip_w[i][n]) * f;
    r->base = base;
  }
}

/* the columns of strips a layer over the first one is in: from out[0] up to out[1]. u: the pixel columns' places */
static void strip_span(int out[2], const float *u, int w, float tx0, float tdx, float sx, float ox, float cellx) {
  int n = (w + STRIP_COLS - 1) / STRIP_COLS;
  out[0] = n, out[1] = 0;
  for (int g = 0; g < n; g++) {
    int last = g * STRIP_COLS + STRIP_COLS - 1;
    float a = tx0 + u[g * STRIP_COLS] * tdx, b = tx0 + u[last < w ? last : w - 1] * tdx; /* a < b */
    float ua = a * sx + ox, ub = b * sx + ox;
    if ((ua > 1 && ub > 1) || (ua < 0 && ub < 0) || a > cellx || b < -cellx)
      continue;
    out[0] = g < out[0] ? g : out[0], out[1] = g + 1;
  }
}
