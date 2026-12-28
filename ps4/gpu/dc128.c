/* DRIVECLUB's pictures for the headset, run on the GPU (agent/dc128_gpu.c): a shader for each pass.
 *
 *   GRAB     in the game's own queue, once its scene is drawn and before its HUD is: the scene's picture out of the
 *            game's (tiled) display buffer into a linear one of ours, and its depth as 1 / distance in metres
 *   TV       in the game's queue, after the HUD was drawn into a picture of ours: the HUD over the scene, back into the
 *            display buffer, so the TV shows the game as it always does (always the left eye's view: agent/dc128_gpu.c)
 *   CLEAR, SCATTER, GATHER   the picture of an eye the game didn't draw, from the one it did and its depth. Two eyes
 *            see a point `shift` pixels apart that depends on its distance alone, along the row. SCATTER sends every
 *            pixel to where the other eye has it, the nearest one kept (an atomic maximum). GATHER takes for each pixel
 *            of the new picture the distance that landed there and reads the colour from exactly where it came from.
 *            What only that eye sees (beside a pillar, the wheel's rim) comes from its last own picture if the place is
 *            in it, turned and moved to now, else from what lies behind, mirrored. That picture also puts right what
 *            is on the windscreen, which has no distance of its own.
 *   METER    in the game's queue with GRAB: how bright the scene is in 32 x 24 places, out of the small copy of it the
 *            game makes its glow from (before its exposure's limits): dc128.c sets the exposure by the middle ones
 *
 * The nearest-wins scatter comes from DriveClub Recomp's vr_reproject.comp (OverkillLabs3/driveclub-recomp 68ed163,
 * GPL-2.0-or-later); the exact read back, the depth-checked last picture and the mirrored fill are new here.
 *
 * Built for the PS4's GPU (gfx701) by tools/gcn_cc.py into agent/dc128_gcn.h; on the host tests/ps4/test_dc128_eye.c
 * runs the same code.
 * SPDX-License-Identifier: GPL-3.0-or-later */
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int4 __attribute__((ext_vector_type(4)));
typedef int int8 __attribute__((ext_vector_type(8)));

#define GRAB 0
#define TV 1
#define CLEAR 2
#define SCATTER 3
#define GATHER 4
#define METER 5
#define PASSES 6

/* One pass's constants (agent/dc128_gpu.c struct dc: the same 448 bytes). Every picture is w x h. */
struct dk {
  int8 a;     /* 0: GRAB the display buffer; TV the scene's picture; SCATTER, GATHER the drawn eye's picture; METER the game's
               * small copy of the scene, with its smaller ones */
  int8 b;     /* 32: GRAB the game's depth; TV the HUD's picture; SCATTER, GATHER the drawn eye's 1 / distance */
  int8 c;     /* 64: GATHER where the pixels landed (R32_UINT) */
  int8 d;     /* 96: GATHER the made eye's last own picture */
  int8 e;     /* 128: GATHER and its 1 / distance */
  int8 out;   /* 160: what is written */
  int8 out2;  /* 192: GRAB 1 / distance (R16F) */
  int8 out3;  /* 224: GRAB the HUD's picture, to clear (a linear view of its bytes) */
  int4 s;     /* 256: S#: bilinear, clamped to the edge */
  int w, h;   /* 272: (METER: how many places) */
  int has;    /* 280: GRAB 1: there is a depth, 2: a HUD picture to clear; TV 1: there is a HUD; GATHER 1: a last own picture, 2: taken first, 4: a windscreen is in front */
  int srgb;   /* 284: TV the HUD was blended in light, not in the encoded values */
  float z22, z32; /* 288: distance = z32 / (depth + z22) */
  float shift;    /* 296: pixels to the right for 1 / distance = 1 (METER: which of the smaller copies) */
  float ncar;     /* 300: 1 / distance past which a point is the car's own, which moves with the player */
  float tx, ty;   /* 304: the picture's half extents, tangents (the last picture's are the same) (METER: its share of the texture) */
  int hw, hh;     /* 312: GRAB out3's size */
  float world[3][4]; /* 320: a view direction (right, up, ahead = 1) and 1 / distance -> the last picture's, for the world */
  float car[3][4];   /* 368: the same for the car */
  float pad[8];
};
_Static_assert(sizeof(struct dk) == 448, "agent/dc128_gpu.c struct dc");
_Static_assert(__builtin_offsetof(struct dk, s) == 256 && __builtin_offsetof(struct dk, world) == 320, "agent/dc128_gpu.c struct dc");

#ifdef __AMDGPU__
#define K __attribute__((address_space(4))) const struct dk
float4 img_load(int dmask, int x, int y, int8 t, int te, int cp) __asm("llvm.amdgcn.image.load.2d.v4f32.i32");
int img_loadi(int dmask, int x, int y, int8 t, int te, int cp) __asm("llvm.amdgcn.image.load.2d.i32.i32");
float4 img_sample(int dmask, float u, float v, int8 t, int4 s, _Bool unorm, int te, int cp)
    __asm("llvm.amdgcn.image.sample.lz.2d.v4f32.f32");
float4 img_samplel(int dmask, float u, float v, float lod, int8 t, int4 s, _Bool unorm, int te, int cp)
    __asm("llvm.amdgcn.image.sample.l.2d.v4f32.f32");
void img_store(float4 c, int dmask, int x, int y, int8 t, int te, int cp) __asm("llvm.amdgcn.image.store.2d.v4f32.i32");
int img_umax(int v, int x, int y, int8 t, int te, int cp) __asm("llvm.amdgcn.image.atomic.umax.2d.i32.i32");
#define LOAD(t, x, y) img_load(15, (x), (y), (t), 0, 0)
#define LOADI(t, x, y) img_loadi(1, (x), (y), (t), 0, 0)
#define SAMPLE(t, s, u, v) img_sample(15, (u), (v), (t), (s), 0, 0, 0)
#define SAMPLEL(t, s, u, v, lod) img_samplel(15, (u), (v), (lod), (t), (s), 0, 0, 0)
#define STORE(c, t, x, y) img_store((c), 15, (x), (y), (t), 0, 0)
#define UMAX(v, t, x, y) img_umax((v), (x), (y), (t), 0, 0)
#define FLOOR(x) __builtin_floorf(x)
#define SQRT(x) __builtin_sqrtf(x)
#define POW(x, y) __builtin_powf((x), (y))
#define LOG2(x) __builtin_log2f(x)
#else
#define K const struct dk
float4 LOAD_host(int8 t, int x, int y);
int LOADI_host(int8 t, int x, int y);
float4 SAMPLE_host(int8 t, int4 s, float u, float v);
float4 SAMPLEL_host(int8 t, int4 s, float u, float v, float lod);
void STORE_host(float4 c, int8 t, int x, int y);
void UMAX_host(int v, int8 t, int x, int y);
#define LOAD(t, x, y) LOAD_host((t), (x), (y))
#define LOADI(t, x, y) LOADI_host((t), (x), (y))
#define SAMPLE(t, s, u, v) SAMPLE_host((t), (s), (u), (v))
#define SAMPLEL(t, s, u, v, lod) SAMPLEL_host((t), (s), (u), (v), (lod))
#define STORE(c, t, x, y) STORE_host((c), (t), (x), (y))
#define UMAX(v, t, x, y) UMAX_host((v), (t), (x), (y))
float floorf(float);
float sqrtf(float);
float powf(float, float);
#define FLOOR(x) floorf(x)
#define SQRT(x) sqrtf(x)
#define POW(x, y) powf((x), (y))
float log2f(float);
#define LOG2(x) log2f(x)
#endif

#define FN static inline __attribute__((always_inline))
FN float mn(float a, float b) { return a < b ? a : b; }
FN float mx(float a, float b) { return a > b ? a : b; }
FN float ab(float a) { return a < 0 ? -a : a; }

/* A pixel that landed: 1 / distance in 1/65536ths and one more in the upper 20 bits (0: nothing landed), the column it
 * came from in the lower 12. The nearest is the largest. */
#define NEAR_MOST 15.9f /* 6 cm */
FN int landed(float n, int x) { return (int)((unsigned)((int)(mn(mx(n, 0), NEAR_MOST) * 65536.0f + 0.5f) + 1) << 12 | (unsigned)x); }
FN float landed_n(int h) { return (float)((int)((unsigned)h >> 12) - 1) * (1.0f / 65536.0f); }

/* the scene (and its depth, which the HUD's pass would leave alone but the next frame doesn't) */
FN void grab(K *k, int x, int y) {
  if ((k->has & 2) && x < k->hw && y < k->hh)
    STORE((float4)(0.0f), k->out3, x, y);
  if (x >= k->w || y >= k->h)
    return;
  float4 c = LOAD(k->a, x, y);
  c.w = 1.0f;
  STORE(c, k->out, x, y);
  if (k->has & 1) {
    float n = (LOAD(k->b, x, y).x + k->z22) / k->z32;
    float4 o = (float4)(0.0f);
    o.x = n > 0 ? mn(n, NEAR_MOST) : 0.0f;
    STORE(o, k->out2, x, y);
  }
}

/* sRGB both ways (gpu/compose.c has the same) */
FN float to_light(float v) { return v <= 0.04045f ? v * (1.0f / 12.92f) : POW((v + 0.055f) * (1.0f / 1.055f), 2.4f); }
FN float from_light(float v) { return v <= 0.0031308f ? mx(v, 0.0f) * 12.92f : mn(1.055f * POW(v, 1.0f / 2.4f) - 0.055f, 1.0f); }
/* the HUD (colours already times what they cover, `w` that) over the scene */
FN float over(float under, float hud, float cover, int srgb) {
  if (cover <= 0 && hud <= 0)
    return under;
  if (!srgb)
    return mn(hud + under * (1.0f - cover), 1.0f);
  return from_light(to_light(hud) + to_light(under) * (1.0f - cover));
}
FN void tv(K *k, int x, int y) {
  if (x >= k->w || y >= k->h)
    return;
  float4 u = LOAD(k->a, x, y), h = (float4)(0.0f), c;
  if (k->has & 1)
    h = LOAD(k->b, x, y);
  /* the display buffer's bytes are blue, green, red */
  c.x = over(u.z, h.z, h.w, k->srgb), c.y = over(u.y, h.y, h.w, k->srgb), c.z = over(u.x, h.x, h.w, k->srgb), c.w = 1.0f;
  STORE(c, k->out, x, y);
}

FN void clear(K *k, int x, int y) {
  if (x < k->w && y < k->h)
    STORE((float4)(0.0f), k->out, x, y);
}

FN void scatter(K *k, int x, int y) {
  if (x >= k->w || y >= k->h)
    return;
  float n = LOAD(k->b, x, y).x;
  int to = (int)FLOOR((float)x + 0.5f + k->shift * n);
  if (to >= 0 && to < k->w)
    UMAX(landed(n, x), k->out, to, y);
}

/* Where a point of the new picture at (x, y), 1 / distance n, is in that eye's last own picture (u, v), the 1 /
 * distance it had there, and how much nearer it is now; car: it goes along with the car. 0: outside it. */
FN int was_at(K *k, int car, float x, float y, float n, float *u, float *v, float *was, float *nearer) {
  float d[3] = {((x * 2.0f) / (float)k->w - 1.0f) * k->tx, (1.0f - (y * 2.0f) / (float)k->h) * k->ty, 1.0f}, p[3];
  for (int i = 0; i < 3; i++) {
    float world = k->world[i][0] * d[0] + k->world[i][1] * d[1] + k->world[i][2] * d[2] + k->world[i][3] * n;
    float ours = k->car[i][0] * d[0] + k->car[i][1] * d[1] + k->car[i][2] * d[2] + k->car[i][3] * n;
    p[i] = car ? ours : world;
  }
  if (!(p[2] > 0.05f))
    return 0;
  *u = 0.5f + 0.5f * p[0] / (p[2] * k->tx), *v = 0.5f - 0.5f * p[1] / (p[2] * k->ty), *was = n / p[2], *nearer = p[2];
  return *u > 0.001f && *u < 0.999f && *v > 0.001f && *v < 0.999f;
}
#define ALIKE(a, b) (ab((a) - (b)) < 0.04f * (b) + 0.012f) /* the same surface, or one going on */

/* Is what that picture shows at (u, v) the point that stayed where it is in the world? 1 / distance there is told from its
 * four nearest pixels, as a slope has them: a car driving along with the player's is 2% off by 45 m at 90 km/h. */
FN int stayed(K *k, float u, float v, float was) {
  int x = (int)FLOOR(u * (float)k->w - 0.5f), y = (int)FLOOR(v * (float)k->h - 0.5f);
  float a = LOAD(k->e, x, y).x, b = LOAD(k->e, x + 1, y).x, c = LOAD(k->e, x, y + 1).x, d = LOAD(k->e, x + 1, y + 1).x;
  float least = mn(mn(a, b), mn(c, d)), most = mx(mx(a, b), mx(c, d));
  return was > least * 0.99f - 0.0002f && was < most * 1.01f + 0.0002f && most < least * 1.5f + 0.01f; /* (not at the edge of something nearer) */
}
FN int unlike(float4 a, float4 b) { return ab(a.x - b.x) + ab(a.y - b.y) + ab(a.z - b.z) > 0.09f; }
/* Is colour c none of what picture t shows within a pixel of (u, v)? Leaves and gravel are never quite the same in two
 * pictures; something else in front of them is. */
FN int not_there(K *k, int8 t, float u, float v, float4 c) {
  float dx = 0.8f / (float)k->w, dy = 0.8f / (float)k->h;
  float4 p = SAMPLE(t, k->s, u - dx, v - dy), q = SAMPLE(t, k->s, u + dx, v - dy);
  float4 r = SAMPLE(t, k->s, u - dx, v + dy), o = SAMPLE(t, k->s, u + dx, v + dy), m = SAMPLE(t, k->s, u, v);
#define BEYOND(i) (c.i < mn(m.i, mn(mn(p.i, q.i), mn(r.i, o.i))) - 0.03f || c.i > mx(m.i, mx(mx(p.i, q.i), mx(r.i, o.i))) + 0.03f)
  return BEYOND(x) || BEYOND(y) || BEYOND(z);
}

/* The other way: what that picture shows at (u, v), 1 / distance n there and still in the world, in the drawn eye's picture
 * of now (*x in pixels, *y a share of the height). 0: that picture hasn't it, or something else is in front. */
FN int is_at(K *k, float u, float v, float n, float *x, float *y) {
  float o[3] = {(u * 2.0f - 1.0f) * k->tx - k->world[0][3] * n, (1.0f - v * 2.0f) * k->ty - k->world[1][3] * n, 1.0f - k->world[2][3] * n}, p[3];
  for (int i = 0; i < 3; i++)
    p[i] = k->world[0][i] * o[0] + k->world[1][i] * o[1] + k->world[2][i] * o[2];
  if (!(p[2] > 0.05f))
    return 0;
  *x = (0.5f + 0.5f * p[0] / (p[2] * k->tx)) * (float)k->w - k->shift * n / p[2], *y = 0.5f - 0.5f * p[1] / (p[2] * k->ty);
  if (!(*x > 1.0f && *x < (float)k->w - 1.0f && *y > 0.001f && *y < 0.999f))
    return 0;
  const float now = LOAD(k->b, (int)*x, (int)(*y * (float)k->h)).x;
  n = n / p[2];
  return ALIKE(now, n);
}
FN float far_from(float4 a, float4 b) { return ab(a.x - b.x) + ab(a.y - b.y) + ab(a.z - b.z); }

#define GLASS 1.1f /* 1 / distance of the windscreen, about: only how the head moves in the car depends on it */
#define REACH 56 /* the widest gap looked across, pixels: the edge of something 45 cm away */
FN void gather(K *k, int x, int y) {
  if (x >= k->w || y >= k->h)
    return;
  int h = LOADI(k->c, x, y);
  int hl = x > 0 ? LOADI(k->c, x - 1, y) : 0, hr = x + 1 < k->w ? LOADI(k->c, x + 1, y) : 0;
  float n = landed_n(h), nl = landed_n(hl), nr = landed_n(hr), at = (float)x + 0.5f;
  int gap = h == 0;
  /* a surface stretched by its slope leaves one pixel open, and what is behind shows through it */
  if (hl && hr) {
    float m = mn(nl, nr);
    if ((gap || m > n + 0.04f * m + 0.012f) && ALIKE(nl, nr))
      n = m, gap = 0;
  }
  float from = at - k->shift * n;
  if (gap) { /* what this eye alone sees: the farther side of the gap goes on behind it */
    int il = -1, ir = -1;
    n = 0;
    for (int i = 1; i <= REACH && (il < 0 || ir < 0); i++) {
      if (il < 0 && x - i >= 0) {
        int t = LOADI(k->c, x - i, y);
        if (t)
          il = x - i, nl = landed_n(t);
      }
      if (ir < 0 && x + i < k->w) {
        int t = LOADI(k->c, x + i, y);
        if (t)
          ir = x + i, nr = landed_n(t);
      }
    }
    int right = il < 0 || (ir >= 0 && nr < nl), edge = right ? ir : il;
    if (edge >= 0) {
      n = right ? nr : nl;
      from = (float)edge + 0.5f - k->shift * n + (float)(edge - x);
    }
  }
  float inw = 1.0f / (float)k->w, inh = 1.0f / (float)k->h;
  if ((k->has & 2) || (gap && (k->has & 1))) {
    float u, v, was, p, m = n;
    /* What lies behind is often not as far as what is beside it: then as far as this picture itself says (trees behind
     * the windscreen's pillar), tried again from there. */
    for (int i = 0; i < 4 && was_at(k, m > k->ncar, at, (float)y + 0.5f, m, &u, &v, &was, &p); i++) {
      float had = LOAD(k->e, (int)(u * (float)k->w), (int)(v * (float)k->h)).x;
      if (ab(had - was) < 0.12f * was + 0.012f) {
        STORE(SAMPLE(k->d, k->s, u, v), k->out, x, y);
        return;
      }
      if (!gap || had > k->ncar)
        break;
      m = had * p;
    }
  }
  if (!gap) { /* not blended with what lies beside it at another distance */
    int i0 = (int)FLOOR(from - 0.5f), i1 = i0 + 1;
    i0 = i0 < 0 ? 0 : i0 >= k->w ? k->w - 1 : i0, i1 = i1 < 0 ? 0 : i1 >= k->w ? k->w - 1 : i1;
    float n0 = LOAD(k->b, i0, y).x, n1 = LOAD(k->b, i1, y).x;
    int ok0 = ALIKE(n0, n), ok1 = ALIKE(n1, n);
    if (ok0 && !ok1)
      from = (float)i0 + 0.5f;
    else if (ok1 && !ok0)
      from = (float)i1 + 0.5f;
  }
  float4 c = SAMPLE(k->a, k->s, from * inw, ((float)y + 0.5f) * inh);
  /* What is on the windscreen (its dotted edge, raindrops) has the distance of the scene behind it and moved with that to
   * the wrong place. This eye's own picture had it in the right one, and it stayed there while the car turned: where that
   * picture shows the same, all is well. If not, it is on the glass when the scene can't have put it there: the place in
   * the world it was seen at is in view and looks different, and so does what goes along with us. Else the glass is clear
   * here, and what doesn't belong is taken off: the scene as that picture had it.
   * From outside the car there is no windscreen, and much that goes along with the car over something that doesn't, or
   * stays on its paint: the shadow under it, a light. This frame alone has that right. */
  if ((k->has & 5) == 5 && !gap && n <= k->ncar) {
    const float row = ((float)y + 0.5f) * inh;
    float u, v, was, p, gu, gv, behind = NEAR_MOST;
    float4 glass = c;
    if (was_at(k, 1, at, (float)y + 0.5f, GLASS, &gu, &gv, &was, &p))
      behind = LOAD(k->e, (int)(gu * (float)k->w), (int)(gv * (float)k->h)).x, glass = SAMPLE(k->d, k->s, gu, gv);
    const int seen = behind <= k->ncar; /* (not the car's own there) */
    if (!seen || unlike(c, glass)) {
      float4 scene = c;
      int other = 0;
      if (was_at(k, 0, at, (float)y + 0.5f, n, &u, &v, &was, &p) && stayed(k, u, v, was)) {
        scene = SAMPLE(k->d, k->s, u, v);
        other = unlike(c, scene) && (not_there(k, k->a, from * inw, row, scene) || not_there(k, k->d, u, v, c));
      }
      float qx, qy;
      if (seen && is_at(k, gu, gv, behind, &qx, &qy) && not_there(k, k->a, qx * inw, qy, glass) && not_there(k, k->a, (at - k->shift * behind) * inw, row, glass))
        c = glass;
      else if (other && (!seen || far_from(scene, glass) < far_from(c, glass)))
        c = scene;
    }
  }
  STORE(c, k->out, x, y);
}

/* its copy an eighth as wide has two texels for each place, across and down: read in the middle of the four */
FN void meter(K *k, int x, int y) {
  if (x >= k->w || y >= k->h)
    return;
  /* four points of each place. The picture is in the middle of the texture, black round it: tx and ty are its share */
  float4 o = (float4)(0.0f);
  for (int i = 0; i < 4; i++) {
    const float u = ((float)x + ((i & 1) ? 0.75f : 0.25f)) / (float)k->w - 0.5f, v = ((float)y + ((i & 2) ? 0.75f : 0.25f)) / (float)k->h - 0.5f;
    const float4 c = SAMPLEL(k->a, k->s, 0.5f + u * k->tx, 0.5f + v * k->ty, k->shift);
    o.x += 0.25f * LOG2(mx(0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z, 1.0e-4f)); /* the darkest that counts: DriveClub Recomp's */
  }
  STORE(o, k->out, x, y);
}

#ifdef __AMDGPU__
/* the entry point (tools/gcn_cc.py makes it an amdgpu_cs function; 8x8 groups) */
__attribute__((always_inline)) void dc128_main(K *k, int gx, int gy, int tx, int ty) {
  const int x = gx * 8 + tx, y = gy * 8 + ty;
#if PASS == GRAB
  grab(k, x, y);
#elif PASS == TV
  tv(k, x, y);
#elif PASS == CLEAR
  clear(k, x, y);
#elif PASS == SCATTER
  scatter(k, x, y);
#elif PASS == METER
  meter(k, x, y);
#else
  gather(k, x, y);
#endif
}
#else
void dc128_host(int pass, K *k, int x, int y) {
  switch (pass) {
  case GRAB: grab(k, x, y); break;
  case TV: tv(k, x, y); break;
  case CLEAR: clear(k, x, y); break;
  case SCATTER: scatter(k, x, y); break;
  case METER: meter(k, x, y); break;
  default: gather(k, x, y);
  }
}
#endif
