/* The compositor's fast Lanczos-3 (ps4/gpu/strips.c) on the host: the C code and, with GVR_GCN (run.sh, where
 * LLVM is there), the very code the PS4's GPU gets, its assembly turned back into C by ps4/tools/gcn_run.py.
 *
 *  - every pixel against compose.c's own Lanczos-3, one to three layers, both eyes, a shared texture, a near
 *    picture's cell and round edge, an overlay's alpha, the player's colours, the blinders, the menu, the compare
 *    view, the check grid;
 *  - the GPU's code gives the host's picture (to a step or two of the 10-bit eye picture, its sines are the Mac's);
 *  - what a pass costs: the instructions each wave issues, by kind, for the old shader and this one.
 *
 * With GVR_COMPOSE_REFS (test_compose.c): both filters against the ideal panel picture.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define main test_compose_main
#include "test_compose.c"
#undef main
#include "strips.h"
_Static_assert(sizeof(struct cc_row) == sizeof(struct strip_row) && STRIP_NONE == ROW_NONE, "strips.h");

void strips_host_1(const struct ck *k, int gx, int gy, int lane);
void strips_host_2(const struct ck *k, int gx, int gy, int lane);
void strips_host_3(const struct ck *k, int gx, int gy, int lane);

/* what the GPU code reads and writes */
void gcn_load(float c[4], const int *t, int x, int y) { float4 v = LOAD_host((int8){t[0]}, x, y); memcpy(c, &v, 16); }
float gcn_load1(const int *t, int x) { return LOAD1_host((int8){t[0]}, x); }
void gcn_sample(float c[4], const int *t, const int *s, float u, float v) { float4 r = SAMPLE_host((int8){t[0]}, (int4){s[0]}, u, v); memcpy(c, &r, 16); }
void gcn_store(const float c[4], const int *t, int x, int y) { STORE_host((float4){c[0], c[1], c[2], c[3]}, (int8){t[0]}, x, y); }
typedef void gcn_fn(const void *consts, int gx, int gy, int w, int h, unsigned long n[6]);
#ifdef GVR_GCN
gcn_fn gcn_strips_1, gcn_strips_2, gcn_strips_3, gcn_compose;
#endif

enum { T_OVER = 4, T_NEAR, T_PANEL };
static struct strip_row g_rows[3][4096];
static struct eye g_e;

/* a picture with everything in it: slopes, hard edges, thin lines, noise; alpha as asked */
static void paint(struct img *m, int w, int h, unsigned seed, int alpha) {
  img_alloc(m, w, h);
  srand(seed);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float n = (float)rand() / (float)RAND_MAX, s = 0.5f + 0.4f * sinf(x * 0.05f + seed) * cosf(y * 0.037f);
      int cell = (x / 41 + y / 37 + (int)seed) % 5;
      float4 c = cell == 0 ? (float4){s, 1 - s, 0.3f, 1} : cell == 1 ? (float4){n, n * 0.7f, 1 - n, 1}
               : cell == 2 ? (float4){(x & 3) == 0, (y & 3) == 0, (x + y) & 1, 1} : cell == 3 ? (float4){0.02f, 0.9f, x % 41 > 20, 1} : (float4){s * s, s, n * 0.1f, 1};
      c.w = alpha ? (cell == 0 ? 0 : cell == 1 ? s : cell == 2 ? 1 : (x / 7) & 1) : 1;
      for (int i = 0; i < 4; i++)
        c[i] = roundf(c[i] * 255) / 255;
      m->px[(size_t)y * w + x] = c;
    }
}

/* the agent's part: the rows' tables and the columns of strips */
static void tables(void) {
  strip_weights_init();
  for (int i = 0; i < g_k.nlayers && i < 3; i++) {
    struct ck_layer *l = &g_k.layer[i];
    struct strip_key key = {g_k.ty0, g_k.tdy, l->sy, l->oy, l->th, l->celly, g_k.h, i > 0};
    strip_rows((struct cc_row *)g_rows[i], g_im[T_ROWV].f, &key);
    int span[2];
    strip_span(span, g_im[T_COLU].f, g_k.w, g_k.tx0, g_k.tdx, l->sx, l->ox, l->cellx);
    l->strip0 = span[0], l->strip1 = span[1];
    g_k.rows[i] = g_rows[i];
  }
}

static float4 *g_pic[3]; /* compose.c's, strips.c's, the GPU's code */
static void keep(int i) {
  size_t n = (size_t)g_im[T_OUT].w * g_im[T_OUT].h * sizeof(float4);
  g_pic[i] = realloc(g_pic[i], n);
  memcpy(g_pic[i], g_im[T_OUT].px, n);
  memset(g_im[T_OUT].px, 0, n);
}
static unsigned long g_n[2][6];

/* the eye picture each way, on every `step`th group each way */
static void draw(int step) {
  img_alloc(&g_im[T_OUT], g_k.w, g_k.h);
  tables();
  void (*fn)(const struct ck *, int, int, int) = g_k.nlayers == 1 ? strips_host_1 : g_k.nlayers == 2 ? strips_host_2 : strips_host_3;
  int nx = (g_k.w + STRIP_COLS - 1) / STRIP_COLS, ny = (g_k.h + STRIP_ROWS - 1) / STRIP_ROWS;
#define GROUPS for (int gy = 0; gy < ny; gy++) for (int gx = 0; gx < nx; gx++) if ((gx + gy * 3) % step == 0 || gx == nx - 1 || gy == ny - 1)
  GROUPS for (int y = 0; y < STRIP_ROWS; y++) for (int x = 0; x < STRIP_COLS; x++) compose_host(&g_k, gx * STRIP_COLS + x, gy * STRIP_ROWS + y);
  keep(0);
  GROUPS for (int x = 0; x < STRIP_COLS; x++) fn(&g_k, gx, gy, x);
  keep(1);
#ifdef GVR_GCN
  gcn_fn *gcn = g_k.nlayers == 1 ? gcn_strips_1 : g_k.nlayers == 2 ? gcn_strips_2 : gcn_strips_3;
  memset(g_n, 0, sizeof g_n);
  GROUPS gcn(&g_k, gx, gy, 64, 1, g_n[1]);
  keep(2);
#endif
}

/* how far picture a is from b: the worst channel, the share of pixels off by more than `lim`, PSNR over what was drawn */
static double apart(int a, int b, double lim, double *worst, double *share) {
  double se = 0;
  size_t n = 0, over = 0;
  *worst = 0;
  for (size_t i = 0; i < (size_t)g_k.w * g_k.h; i++) {
    if (g_pic[b][i].w == 0 && g_pic[a][i].w == 0)
      continue;
    double m = 0;
    for (int c = 0; c < 3; c++) {
      double d = fabs(g_pic[a][i][c] - g_pic[b][i][c]);
      m = d > m ? d : m, se += d * d;
    }
    CHECK(g_pic[a][i].w == g_pic[b][i].w || g_fail > 20, "pixel %zu drawn by one and not the other", i);
    *worst = m > *worst ? m : *worst, over += m > lim, n++;
  }
  *share = n ? (double)over / n : 0;
  return se > 0 ? 10 * log10(3.0 * n / se) : 99;
}

static void compare(const char *what, int step, double at_least) {
  g_bad_load = 0;
  draw(step);
  double w, s, p = apart(1, 0, 8 / 1023.0, &w, &s);
  printf("%-44s %d layer%s: against 6x6 reads %.1f dB, worst %.3f, %.2f%% of pixels over 8 steps", what, g_k.nlayers, g_k.nlayers > 1 ? "s" : " ", p, w, s * 100);
  CHECK(p >= at_least, "%s: %.1f dB from compose.c's Lanczos-3, wanted %.1f", what, p, at_least);
  CHECK(g_bad_load == 0, "%s: %d reads outside a texture", what, g_bad_load);
#ifdef GVR_GCN
  p = apart(2, 1, 2.5 / 1023.0, &w, &s);
  printf("; GPU code against C %.0f dB, worst %.4f", p, w);
  CHECK(p > 70 && s < 1e-4, "%s: the GPU's code draws another picture: %.1f dB, worst %.4f, %.4f%% over", what, p, w, s * 100);
#endif
  printf("\n");
}

static void base(int e, int gw, int gh) {
  eye_set(&g_e, e, 1.3);
  paint(&g_im[T_GAME], gw, gh, 1, 0);
  consts(&g_e, 2);
}
static struct ck_layer *over(int t, int w, int h, int near) {
  struct ck_layer *l = &g_k.layer[g_k.nlayers++];
  *l = g_k.layer[0];
  paint(&g_im[t], w, h, 2 + t, !near);
  l->t[0] = t, l->tw = w, l->th = h, l->x1 = w, l->y1 = h, l->aadd = 0;
  if (near) { /* Bravo Team's near picture: +-0.505, round from 0.379 (test_widenear.c) */
    l->sx = l->sy = 0.5f / 0.5051f, l->ox = l->oy = 0.5f, l->cellx = l->celly = 0.5051f;
    l->amul = 0, l->aadd = 1, l->rmul = -1 / (0.5051f - 0.3789f), l->radd = 0.5051f / (0.5051f - 0.3789f);
  }
  return l;
}

#ifdef GVR_GCN
/* Rough GPU time of a pass, from what its waves issue: a compute unit issues one vector instruction for 64 threads
 * a clock (four SIMDs, four clocks each) and its four texture units take 16 clocks for an image instruction's 64.
 * The two overlap, the larger one bounds it. 36 units at 1.64 GHz with nothing else running: a floor to compare
 * two shaders by, not a promise. */
static double ms(const unsigned long n[6], double groups) {
  double tex = 16.0 * (n[3] + n[4] + n[5]), alu = n[0];
  return groups * (tex > alu ? tex : alu) / (36 * 1.64e6);
}
static void cost(const char *what) {
  tables();
  img_alloc(&g_im[T_OUT], g_k.w, g_k.h);
  unsigned long a[6] = {0}, b[6] = {0};
  int na = 0, nb = 0;
  for (int gy = 0; gy < (g_k.h + 7) / 8; gy += 9)
    for (int gx = 0; gx < (g_k.w + 7) / 8; gx += 7)
      gcn_compose(&g_k, gx, gy, 8, 8, a), na++;
  gcn_fn *gcn = g_k.nlayers == 1 ? gcn_strips_1 : g_k.nlayers == 2 ? gcn_strips_2 : gcn_strips_3;
  int nx = (g_k.w + 63) / 64, ny = (g_k.h + 31) / 32;
  for (int gy = 0; gy < ny; gy++)
    for (int gx = 0; gx < nx; gx++)
      gcn(&g_k, gx, gy, 64, 1, b), nb++;
  double px = (double)g_k.w * g_k.h, pa = na * 64.0, pb = px;
  double ta = 2 * ms(a, px / pa), tb = 2 * ms(b, 1);
  printf("cost, %s: reads a pixel %.1f -> %.1f, vector instructions a pixel %.0f -> %.0f; both eyes at best %.2f -> %.2f ms (%.1fx)\n", what,
         (a[3] + a[4]) * 64.0 / pa, (b[3] + b[4]) * 64.0 / pb, a[0] * 64.0 / pa, b[0] * 64.0 / pb, ta, tb, ta / tb);
  CHECK(tb < ta / 4, "%s: only %.1fx cheaper", what, ta / tb);
}
#endif

/* both filters against the ideal panel picture (test_compose.c quality) */
static void strips_quality(char *refs) {
  static float4 ideal[PANEL_N * PANEL_N], got[PANEL_N * PANEL_N];
  static const int size[4][2] = {{960, 1080}, {1200, 1344}, {1440, 1632}, {1728, 1944}};
  double sum[4][2][2] = {{{0}}};
  int n = 0;
  for (char *path = strtok(refs, ":"); path; path = strtok(0, ":")) {
    if (ppm_read(path, &g_ref) != 0) {
      printf("quality: can't read %s\n", path);
      continue;
    }
    n++;
    panel_ideal(ideal);
    for (int g = 0; g < 4; g++) {
      eye_set(&g_e, 0, 1.3);
      game_render(&g_e, size[g][0], size[g][1]);
      consts(&g_e, 2);
      img_alloc(&g_im[T_OUT], g_k.w, g_k.h);
      tables();
      double t = tan(PANEL_N / 2.0 * PANEL_DEG * M_PI / 180) + 0.01;
      for (int way = 0; way < 2; way++) {
        if (!way)
          compose_region(&g_e, 2, -t, t, -t, t);
        else {
          consts(&g_e, 2), tables();
          img_alloc(&g_im[T_OUT], g_k.w, g_k.h);
          for (int gy = 0; gy < (g_k.h + 31) / 32; gy++)
            for (int gx = 0; gx < (g_k.w + 63) / 64; gx++)
              for (int x = 0; x < 64; x++)
                strips_host_1(&g_k, gx, gy, x);
        }
        panel_from(&g_e, 0, got);
        double p, q;
        score(got, ideal, &p, &q);
        sum[g][way][0] += p, sum[g][way][1] += q;
      }
    }
  }
  for (int g = 0; g < 4 && n; g++) {
    printf("quality, %d pictures, game %dx%d: 6x6 reads %.2f dB / %.4f, strips %.2f dB / %.4f\n", n, size[g][0], size[g][1],
           sum[g][0][0] / n, sum[g][0][1] / n, sum[g][1][0] / n, sum[g][1][1] / n);
    CHECK(sum[g][1][0] > sum[g][0][0] - 0.2 * n, "strips are softer than the 6x6 reads at %dx%d", size[g][0], size[g][1]);
  }
}

static void layers(void) {
  /* Blood & Truth: the scene and an overlay over all of it */
  base(0, 1200, 1344), over(T_OVER, 1200, 1344, 0);
  compare("scene and overlay", 5, 32);
  base(1, 1200, 1344), over(T_OVER, 700, 512, 0);
  compare("an overlay of another size", 7, 32);
  base(0, 672, 756), over(T_NEAR, 672, 756, 1);
  compare("a wide and a near picture", 5, 34);
  base(1, 672, 756), over(T_NEAR, 672, 756, 1), over(T_OVER, 1344, 1512, 0);
  compare("wide, near and overlay", 5, 32);
  /* one texture for both eyes: only this eye's half may be read */
  base(1, 2400, 1344);
  g_k.layer[0].sx *= 0.5f, g_k.layer[0].ox = 0.5f + g_k.layer[0].ox * 0.5f, g_k.layer[0].x0 = 1200;
  for (int y = 0; y < 1344; y++)
    for (int x = 0; x < 1200; x++)
      g_im[T_GAME].px[y * 2400 + x] = (float4){100, 100, 100, 1};
  compare("the right half of a shared texture", 9, 34);
  double most = 0;
  for (size_t i = 0; i < (size_t)g_k.w * g_k.h; i++)
    for (int way = 1; way < 3; way++)
      if (g_pic[way])
        most = g_pic[way][i].x > most && i % g_k.w == 0 ? g_pic[way][i].x : most;
  CHECK(most < 1.0, "the other eye's half shows");
  /* everything that comes after the layers */
  base(0, 1344, 1512), over(T_OVER, 1344, 1512, 0);
  g_k.look = 1, g_k.contrast = 0.4f, g_k.inv_gamma = 0.8f, g_k.lift = 0.02f, g_k.black = 0.01f;
  g_k.gain[0] = 1.1f, g_k.gain[1] = 1, g_k.gain[2] = 0.8f, g_k.saturation = 1.3f, g_k.split = g_k.w * 0.55f;
  g_k.blind[0] = 0.6f, g_k.blind[1] = 1.5f, g_k.grid = 10;
  g_k.minc[0] = 0.01f, g_k.minc[1] = 0.02f, g_k.minc[2] = 0.03f;
  paint(&g_im[T_PANEL], 600, 400, 9, 1);
  g_k.menu = 1, g_k.panel[0] = T_PANEL;
  g_k.prow[0][0] = 1, g_k.prow[0][2] = 0.4f, g_k.prow[1][1] = 1.2f, g_k.prow[1][2] = 0.3f, g_k.prow[2][0] = 0.1f, g_k.prow[2][2] = 0.9f;
  compare("colours, blinders, menu, compare view, grid", 5, 30);
}

int main(int argc, char **argv) {
  const char *refs = getenv("GVR_COMPOSE_REFS");
  if (argc > 1 && !strcmp(argv[1], "quality")) /* only that */
    return refs ? strips_quality(strdup(refs)), g_fail != 0 : 2;
  const char *only = argc > 1 ? argv[1] : ""; /* a part of it, for running them side by side: sizes, layers, cost */
#define PART(name) if (!*only || !strcmp(only, name))
  static const int size[][2] = {{960, 1080}, {1200, 1344}, {1440, 1632}, {1728, 1944}, {2160, 2430}};
  PART("sizes") for (unsigned i = 0; i < sizeof size / sizeof *size; i++) {
    char what[64];
    base(i & 1, size[i][0], size[i][1]);
    snprintf(what, sizeof what, "%dx%d, %s eye", size[i][0], size[i][1], i & 1 ? "right" : "left");
    compare(what, i == 1 ? 1 : 9, 34);
  }
  PART("layers") layers();
#ifdef GVR_GCN
  PART("cost") {
    base(0, 1200, 1344);
    cost("one layer (most games)");
    over(T_OVER, 1200, 1344, 0);
    cost("two layers (Blood & Truth)");
    base(0, 672, 756), over(T_NEAR, 672, 756, 1);
    cost("wide and near (Bravo Team)");
  }
#else
  PART("cost") printf("the GPU's code: not here (LLVM)\n");
#endif
  if (!*only && refs && *refs)
    strips_quality(strdup(refs));
  printf("test_strips %s: %s, %d failure(s)\n", only, g_fail ? "FAIL" : "ok", g_fail);
  return g_fail != 0;
}
