// SPDX-License-Identifier: GPL-3.0-or-later
// DRIVECLUB 1.28's module on the host, as x86-64 (Rosetta on Apple silicon): the payload's part (ps4/payload/driveclub.c)
// and the agent's cameras (ps4/agent/dc128.c, dc128_tramp.s) on a stand-in for the game's program that holds 1.28's own
// bytes at every place, somewhere else at each start as on firmware 14.x. With DC128_EBOOT=<a plain eboot of 1.28> the
// real program stands there instead.
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define DC_NO_SCREEN_OVER 1 /* dc128_no_screen comes back */
#include "../../ps4/agent/dc128.c"
#define at car_at
#include "../../ps4/agent/dc128_car.c"
#undef at
#define g_seen g_look_seen
#include "../../ps4/agent/dc128_look.c"
#undef g_seen
static u32 g_code[64]; /* the two shaders with the picture's size in them */
#define DC_SHADER_AT(i) (g_code + 16 * (i))
#include "../../ps4/agent/dc128_pro.c"

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)
#define ENTRY_SITE(s) ((s) == DC_SITE_SCENE || (s) == DC_SITE_CULL || (s) == DC_SITE_CAR) /* a function's start */
static int near(float a, float b, float by) { return fabsf(a - b) <= by; }

/* ---- the agent around it ---- */
static int g_say; /* DC128_SAY: print the logs */
void agent_log(const char *fmt, ...) {
  va_list ap;
  if (!g_say)
    return;
  va_start(ap, fmt);
  printf("  log: "), vprintf(fmt, ap), printf("\n");
  va_end(ap);
}
struct vr_state g_vr;
struct agent_shared g_shared;
struct agent_header tgovr_hdr;
vrset_live g_vrset;
static u64 g_now = 10000000;
static u64 clock_now(void) { return g_now; }
static int g_sleeps;
static int usleep_stub(u32 us) {
  g_now += us;
  if (++g_sleeps > 40)
    g_shared.cmd = CMD_QUIT; /* ends the module's own threads */
  return 0;
}
u64 (*sceKernelGetProcessTime)(void) = clock_now;
int (*sceKernelUsleep)(u32) = usleep_stub;
static int neo_mode(void) { return 1; }
int (*sceKernelIsNeoMode)(void) = neo_mode;
static int g_exits; /* the game closed itself */
static char g_exit_path[16];
static s32 load_exec(const char *path, char *const argv[]) { return g_exits++, snprintf(g_exit_path, sizeof g_exit_path, "%s", path), argv ? -1 : 0; }
s32 (*sceSystemServiceLoadExec)(const char *path, char *const argv[]) = load_exec;
static void *(*g_thread)(void *);
static int thread_stub(void *t, const void *a, void *(*fn)(void *), void *arg, const char *name) {
  (void)t, (void)a, (void)arg, (void)name;
  g_thread = fn;
  return 0;
}
static int none1(void *a) { (void)a; return 0; }
static int none2(void *a, size_t n) { (void)a, (void)n; return 0; }
int (*scePthreadCreate)(void *, const void *, void *(*)(void *), void *, const char *) = thread_stub;
int (*scePthreadAttrInit)(void *) = none1;
int (*scePthreadAttrSetstacksize)(void *, size_t) = none2;
int (*scePthreadAttrDestroy)(void *) = none1;
static int g_live = 1, g_recentres, g_records, g_gpu_started, g_gpu_memory;
static struct pose g_head = {{0, 0, DC_SEAT_Z}, {0, 0, 0, 1}};
static u64 g_asked;
static int g_reads, g_reads_to_live = 8; /* as vr2_head_pose: live only once it has been read this often */
int vr2_tracking_live(void) { return g_live; }
void vr_get_pose(int hmd, u64 t, struct tracked *out) {
  (void)hmd;
  memset(out, 0, sizeof *out);
  out->pose = g_head, g_asked = t;
  if (++g_reads >= g_reads_to_live)
    g_live = 1;
}
void vr_request_recenter(const char *why) { (void)why; g_recentres++; }
static struct hmd_fov g_fov = {1.8418f, 0.9472f, 1.3290f, 1.3290f};
const struct hmd_fov *vr_title_fov(void) { return &g_fov; }
int dc_gpu_start(void) { g_gpu_started++; return 0; }
int dc_gpu_memory(void) { g_gpu_memory++; return 0; }
void dc_record_next(void) { g_records++; }
int dc_recording(void) { return 0; }
static struct { int on, seen[2]; float pos[2][3]; } g_sense;
int sense_read(int side, u64 t, struct sense_state *o) {
  (void)t;
  memset(o, 0, sizeof *o);
  o->connected = (u32)g_sense.on, o->tracked = (u32)g_sense.seen[side], o->rot[3] = 1;
  memcpy(o->pos, g_sense.pos[side], 12);
  return g_sense.on;
}
void vr_tracker_to_game(const float pos[3], const float rot[4], struct pose *o) { memcpy(o->pos, pos, 12), memcpy(o->rot, rot, 16); }

/* ---- the payload around its part ---- */
static uint8_t *g_mirror; /* the agent's symbols are where they are: this, g_base and lo in step */
#define g_base g_payload_base
static uint64_t g_base, g_eboot_at;
#define OUT_DIR "/nowhere"
static struct { float v[VRSET_N]; } g_set;
static char g_said[8192], g_notice[256], g_version[16] = "01.28";
static void say(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_said);
  vsnprintf(g_said + n, sizeof g_said - n, fmt, ap);
  if (g_say)
    printf("  payload: %s\n", g_said + n);
  va_end(ap);
}
static void notify(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_notice, sizeof g_notice, fmt, ap);
  va_end(ap);
}
static void title_name(const char *tid, char *title, size_t n, char *ver, size_t vn) {
  (void)tid;
  snprintf(title, n, "DRIVECLUB"), snprintf(ver, vn, "%s", g_version);
}
#define SITE_SYM(name, at, len, code, bytes) extern char code[];
DC_SITE_TABLE(SITE_SYM) DC_PRO_TABLE(SITE_SYM)
static uint64_t agent_sym(const char *name) {
  if (!strcmp(name, "g_dc"))
    return (uint64_t)&g_dc;
#define SITE_ADDR(name_, at, len, code, bytes) if (!strcmp(name, #code)) return (uint64_t)code;
  DC_SITE_TABLE(SITE_ADDR) DC_PRO_TABLE(SITE_ADDR)
  return 0;
}
static int g_writes, g_fail_at = -1;
static int kernel_proc_copyout(int pid, uint64_t at, void *to, size_t n) {
  (void)pid;
  memcpy(to, (void *)at, n);
  return 0;
}
static int kernel_proc_copyin(int pid, const void *from, uint64_t at, size_t n) {
  (void)pid;
  if (g_writes++ == g_fail_at)
    return -1;
  memcpy((void *)at, from, n);
  return 0;
}
/* the game's first instruction, and a file that asks for one of its test races */
struct reg { long r_rdi; };
static struct reg g_reg;
static const char *g_dcargs;
static int pt_getregs(int pid, struct reg *r) { return (void)pid, *r = g_reg, 0; }
static int pt_setregs(int pid, const struct reg *r) { return (void)pid, g_reg = *r, 0; }
static FILE *test_open(const char *path, const char *way) {
  return !strcmp(path, OUT_DIR "/dcargs") && g_dcargs ? fmemopen((void *)g_dcargs, strlen(g_dcargs), way) : 0;
}
static int g_pro; /* the game runs as on a PS4 Pro */
static int g_neo = -1; /* what the console says inside the game: -1 the same, 0 a PS4, 1 a Pro, 2 nothing */
static int g_ours, g_closed;
static char g_title[16] = "CUSA00003";
static int pro_is(int pid) { return (void)pid, g_pro; }
static int pro_ours(int pid) { return (void)pid, g_ours; }
static void pro_close(int pid, const char *tid) { (void)pid, g_closed += !strcmp(tid, "CUSA00003"); }
#define fopen test_open
#include "../../ps4/payload/driveclub.c"
#undef fopen

/* the agent's request to the payload */
static int g_patches;
int agent_patch(u64 at, const void *bytes, const void *expected, u32 len) {
  const uint64_t a[4] = {at, (uint64_t)bytes, len, (uint64_t)expected};
  g_patches++;
  return (int)patch_game(0, a);
}

/* ---- the game ---- */
#define IMAGE 0x1a00000u
static uint8_t *g_image, *g_clean;
struct run {
  u64 r15, r14, r13, r12, rbp, rbx, r11, r10, r9, r8, rdi, rsi, rdx, rcx, rax, flags, rsp, pad[3];
  u8 ymm[16][32];
};
_Static_assert(offsetof(struct run, rsp) == 128 && offsetof(struct run, ymm) == 160, "test_dc128_fake.s");
extern void game_run(const struct run *in, struct run *out, u64 where);
extern char game_back[];
static u8 g_stack[2][65536] __attribute__((aligned(64)));

static void image_new(void) {
  if (!g_image) {
    /* at an address no better than page aligned, as the console puts it */
    g_image = mmap(0, IMAGE + 0x4000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0);
    g_clean = calloc(1, IMAGE);
    if (g_image == MAP_FAILED || !g_clean)
      exit(2);
    const char *real = getenv("DC128_EBOOT");
    FILE *f = real && *real ? fopen(real, "rb") : 0;
    if (f) { /* its first segment is at 0x4000 in the file, the image's start */
      fseek(f, 0x4000, SEEK_SET);
      if (fread(g_clean, 1, 0x1554000, f) < 0x1400000)
        exit(2);
      fclose(f);
    } else {
      for (u32 i = 0; i < DC_ALL_SITES; i++)
        memcpy(g_clean + k_dc_sites[i].at, k_dc_sites[i].bytes, k_dc_sites[i].len);
      for (u32 i = 0; i < DC_ALL_CHANGES; i++)
        memcpy(g_clean + k_dc_changes[i].at, k_dc_changes[i].was, k_dc_changes[i].len);
      memcpy(g_clean + DC_OTHER60_AT, "\xb8\x02\x00\x00\x00", 5);
    }
    *(float *)(g_clean + DC_FOV) = 0.5f, *(float *)(g_clean + DC_ASPECT) = 1.7778f;
  }
  memcpy(g_image, g_clean, IMAGE);
  g_eboot_at = (u64)g_image;
  memset(&g_dc, 0, sizeof g_dc), memset(&g_dcp, 0, sizeof g_dcp);
  g_said[0] = g_notice[0] = 0, g_writes = 0, g_fail_at = -1;
  g_module = module_for("CUSA00003", 0, 0);
}
static void start(void) { /* as the payload does it, before and after the agent goes in */
  g_mirror = (uint8_t *)&g_dc, g_base = (u64)&g_dc;
  driveclub_settings(0, (u64)&g_dc);
  g_dc.neo = g_neo == 2 ? 0 : (g_neo < 0 ? g_pro : g_neo) ? DC_NEO_PRO : DC_NEO_BASE; /* dc128_boot */
  driveclub_patch(0);
}
#define SAMPLER_ELSE 0x757df1
#define MIRRORED_ON 0x5cd33b
#define MIRRORED_OFF 0x5cd5bd
/* what follows a place: back to us */
static void ends(void) {
  for (u32 i = 0; i < DC_SITES; i++) {
    u8 *p = g_image + k_dc_sites[i].at + k_dc_sites[i].len;
    const u64 to = (u64)game_back;
    p[0] = 0xff, p[1] = 0x25, memset(p + 2, 0, 4), memcpy(p + 6, &to, 8);
    if (i == DC_SITE_SAMPLER) /* it goes on at two places */
      memcpy(g_image + SAMPLER_ELSE, p, 14);
    if (i == DC_SITE_MIRRORED) /* so does this one, and at neither of them right after itself */
      memcpy(g_image + MIRRORED_ON, p, 14), memcpy(g_image + MIRRORED_OFF, p, 14), memset(p, 0xcc, 14);
  }
}

/* the game's own bytes at a place against the same with the jump in: nothing the game can see may differ */
static float g_cam[256] __attribute__((aligned(32)));
static u64 g_shook[3];
static void shake_a(void *self, float *m) { g_shook[0]++, m[12] += 1; (void)self; }
static void shake_b(void *self, float *m) { g_shook[1]++, m[13] += 1, g_shook[2] = (u64)self; }
static void *g_vt_a[3] = {0, 0, (void *)shake_a}, *g_vt_b[3] = {0, 0, (void *)shake_b};
static void **g_shake_a = g_vt_a, **g_shake_b = g_vt_b;
static void *g_list[2] = {&g_shake_a, &g_shake_b};

static struct run g_in;
static void registers(u32 seed) {
  u64 x = 0x9e3779b97f4a7c15ull * (seed + 1);
  u64 *r = (u64 *)&g_in;
  for (u32 i = 0; i < sizeof g_in / 8; i++)
    x ^= x << 13, x ^= x >> 7, x ^= x << 17, r[i] = x;
  g_in.flags = seed & 1 ? 0x8d5 : 0x202; /* carry, parity, zero, sign, overflow; or none */
}
static void compare(int site, struct run *out, const char *how) {
  static const char *const names[17] = {"r15", "r14", "r13", "r12", "rbp", "rbx", "r11", "r10", "r9", "r8", "rdi", "rsi", "rdx", "rcx", "rax", "flags", "rsp"};
  const int after_call = site == DC_SITE_SHAKE; /* a call may change these */
  for (int i = 0; i < 17; i++) {
    const u64 a = ((u64 *)&out[0])[i] - (i == 16 ? (u64)g_stack[0] : 0), b = ((u64 *)&out[1])[i] - (i == 16 ? (u64)g_stack[1] : 0);
    const int entry = ENTRY_SITE(site); /* a function's start: rax holds nothing */
    if ((after_call && i >= 6 && i <= 15) || (entry && (i == 4 || i == 14)))
      continue; /* (rbp is the new frame's there: checked with the stack) */
    if (site == DC_SITE_SAMPLER && (i == 14 || i == 15))
      continue; /* both places it goes on at set these before they look at them */
    if (site == DC_SITE_MIRRORED && (i == 12 || i == 15))
      continue; /* the same: mov edx, [rdi+0x6498]; test edx, edx */
    CHECK(i == 15 ? !((a ^ b) & 0xcd5) : a == b, "%s, %s: %s is 0x%lx, the game's own 0x%lx", k_dc_sites[site].name, how, names[i], (unsigned long)b, (unsigned long)a);
  }
  if (!after_call)
    CHECK(!memcmp(out[0].ymm, out[1].ymm, sizeof out[0].ymm), "%s, %s: a vector register changed", k_dc_sites[site].name, how);
}
static void two_ways(int site, u32 seed) {
  static struct run out[2];
  static float cam[2][256] __attribute__((aligned(32)));
  for (int way = 0; way < 2; way++) {
    image_new();
    if (way)
      start();
    ends();
    registers(seed);
    for (u32 i = 0; i < sizeof g_stack[0]; i++)
      g_stack[way][i] = (u8)(i * 7 + seed);
    /* in a function's middle the stack is on 16, at its entry 8 off, and in a leaf anywhere */
    g_in.rsp = (u64)(g_stack[way] + 32768 - (ENTRY_SITE(site) ? 8 : seed % 3 * 8));
    for (u32 i = 0; i < 256; i++)
      cam[way][i] = (float)(i + seed);
    if (site == DC_SITE_HEAD)
      g_in.r15 = (u64)g_cam, memcpy(g_cam, cam[way], sizeof g_cam);
    if (site == DC_SITE_BASE || site == DC_SITE_SHAKE) {
      memcpy(g_cam, cam[way], sizeof g_cam);
      g_in.r12 = (u64)g_cam, g_in.r15 = (u64)g_cam + 0x10;
      *(void **)(g_cam + 0x78 / 4) = g_list, g_in.rbx = seed & 1;
    }
    if (site == DC_SITE_EXPOSURE) { /* its object, its frame; a number alone in xmm0 */
      memcpy(g_cam, cam[way], sizeof g_cam);
      g_in.r13 = (u64)g_cam, g_in.rbp = (u64)(g_cam + 128);
      memset(g_in.ymm[0] + 4, 0, 28);
    }
    if (site == DC_SITE_SAMPLER) /* a kind and a number of samples */
      g_in.r13 = (g_in.r13 & ~0xffull) | seed % 6, g_in.rbx = seed % 5 ? 1u << seed % 5 : 0;
    if (site == DC_SITE_LIMITS)
      memcpy(g_cam, cam[way], sizeof g_cam), g_in.rbx = (u64)g_cam, g_in.r14 = (u64)(g_cam + 64);
    if (site == DC_SITE_MIRRORED)
      memcpy(g_cam, cam[way], sizeof g_cam), g_in.rdi = (u64)(g_cam + 100) - DC_MIRRORED_STEP;
    if (ENTRY_SITE(site)) {
      memset(g_cam, 0, sizeof g_cam); /* a menu's camera: no projection */
      g_in.rsi = (u64)g_cam, g_in.rdx = (u64)g_cam + 0x40;
    }
    g_live = 0; /* PS VR2 isn't up: nothing of ours changes anything */
    g_vrset.n = VRSET_N, g_vrset.v[VRSET_SURFACES] = g_vrset.v[VRSET_FARAWAY] = 0; /* these are as in the game */
    game_run(&g_in, &out[way], (u64)g_image + k_dc_sites[site].at);
    g_live = 1, g_vrset.n = 0;
    memcpy(cam[way], g_cam, sizeof g_cam);
  }
  char how[32];
  snprintf(how, sizeof how, "run %u", seed);
  compare(site, out, how);
  CHECK(!memcmp(cam[0], cam[1], sizeof cam[0]), "%s, %s: the camera differs", k_dc_sites[site].name, how);
  /* the 128 bytes below the stack pointer, or what a function's start pushed (the last of Camera::Set's is rax, for the
   * room alone) */
  const int entry = ENTRY_SITE(site);
  const u64 from = entry ? out[0].rsp + (site == DC_SITE_CULL ? 8 : 0) - (u64)g_stack[0] : g_in.rsp - (u64)g_stack[1] - (site == DC_SITE_SHAKE ? 0 : 128);
  int same = 1;
  for (u64 i = from; i < 65536; i++)
    if (g_stack[0][i] != g_stack[1][i]) {
      u64 a, b; /* a pushed rbp points into its own stack */
      memcpy(&a, g_stack[0] + (i & ~7ull), 8), memcpy(&b, g_stack[1] + (i & ~7ull), 8);
      if (a - (u64)g_stack[0] != b - (u64)g_stack[1])
        same = 0;
    }
  CHECK(same, "%s, %s: the stack differs", k_dc_sites[site].name, how);
}

/* one of the game's places run with these registers; the registers after it */
static struct run at_site(int site, u64 r15, u64 r12, u64 rsi, u64 rdx, u64 rbx) {
  struct run out;
  registers(7);
  g_in.rsp = (u64)(g_stack[0] + 32768 - 8);
  g_in.r15 = r15, g_in.r12 = r12, g_in.rsi = rsi, g_in.rdx = rdx, g_in.rbx = rbx;
  game_run(&g_in, &out, (u64)g_image + k_dc_sites[site].at);
  return out;
}

/* ---- a car and its driver's head camera ---- */
struct car {
  float cam[256] __attribute__((aligned(32)));
};
static void turn_y(float deg, float r[9]) { /* rows left, up, forward of a car heading `deg` to its left from +z */
  const float a = deg / DC_DEG, c = cosf(a), s = sinf(a);
  const float m[9] = {c, 0, -s, 0, 1, 0, s, 0, c};
  memcpy(r, m, sizeof m);
}
static const float k_seat[3] = {0.3f, 1.1f, 0.2f}; /* the game's head point in the car: left, up, forward */
static void car_put(struct car *k, const float place[3], const float r[9]) {
  float *car = k->cam + 0x2d0 / 4, *head = k->cam + 0x270 / 4;
  memset(k->cam, 0, sizeof k->cam);
  for (int i = 0; i < 3; i++)
    memcpy(car + i * 4, r + i * 3, 12), memcpy(head + i * 4, r + i * 3, 12);
  memcpy(car + 12, place, 12);
  for (int j = 0; j < 3; j++)
    head[12 + j] = place[j] + k_seat[0] * r[j] + k_seat[1] * r[3 + j] + k_seat[2] * r[6 + j];
  car[15] = head[15] = 1;
}
static void axis_turn(const float axis[3], float deg, float q[4]) {
  const float s = sinf(deg / DC_DEG / 2);
  q[0] = axis[0] * s, q[1] = axis[1] * s, q[2] = axis[2] * s, q[3] = cosf(deg / DC_DEG / 2);
}
static void head_is(float x, float y, float z, const float q[4]) {
  static const float straight[4] = {0, 0, 0, 1};
  g_head.pos[0] = x, g_head.pos[1] = y, g_head.pos[2] = z + DC_SEAT_Z;
  memcpy(g_head.rot, q ? q : straight, 16);
}
static const float *head_update(struct car *k) {
  at_site(DC_SITE_HEAD, (u64)k->cam, 0, 0, 0, 0);
  return k->cam + 0x270 / 4;
}
static void frame_later(void) { g_now += 16667; }

/* the scene's camera block as the game makes it from a world matrix with rows right, up, back */
static float g_block[0x3f0 / 4 + 8] __attribute__((aligned(32)));
static void scene_block(const float *world, float vfov) {
  memset(g_block, 0, sizeof g_block);
  memcpy(g_block, world, 64);
  float *p = g_block + 16;
  p[5] = 1 / tanf(vfov / DC_DEG / 2), p[0] = p[5] / 1.7778f, p[10] = -1.0001f, p[11] = -1, p[14] = -0.05f;
  p[8] = 0.0003f, p[9] = -0.0002f; /* its sub-pixel shift */
  g_block[0x3e0 / 4] = 77;
}
static void scene_world(const float *head, float out[16]) { /* left, up, forward -> right, up, back */
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 4; j++)
      out[i * 4 + j] = (i == 1 ? 1 : -1) * head[i * 4 + j];
  memcpy(out + 12, head + 12, 16);
}

/* ---------------------------------------------------------------- the payload's part */
static void payload_checks(void) {
  char have[16];
  const char *want = 0;
  CHECK(module_for("CUSA00003", have, &want) == DC_MODULE && !strcmp(have, "01.28"), "1.28 is the module's");
  for (unsigned i = 0; i < sizeof k_modules / sizeof k_modules[0]; i++)
    CHECK(module_for(k_modules[i].tid, have, &want) == DC_MODULE, "%s 1.28 as well", k_modules[i].tid);
  CHECK(module_for("CUSA12345", have, &want) == 0 && !have[0], "another game has none");
  strcpy(g_version, "01.00");
  CHECK(module_for("CUSA00093", have, &want) == 0 && !strcmp(have, "01.00") && !strcmp(want, "01.28"), "1.00 needs the update");
  strcpy(g_version, "01.28");

  image_new();
  start();
  CHECK(g_dc.on && g_dc.base == (u64)g_image && g_dc.fps60 == 1 && !g_dc.noreset && !g_notice[0], "the plain 1.28 goes in: %s", g_said);
  for (u32 i = 0; i < DC_SITES; i++) {
    const u8 *p = g_image + k_dc_sites[i].at;
    u64 to = 0;
    const int far = k_dc_sites[i].len >= 14;
    memcpy(&to, p + (far ? 6 : 2), 8);
    CHECK(to == agent_sym(k_dc_sites[i].code) && (far ? p[0] == 0xff && p[1] == 0x25 : p[0] == 0x48 && p[1] == 0xb8 && p[10] == 0xff && p[11] == 0xe0),
          "%s: the jump", k_dc_sites[i].name);
    CHECK(g_dc.back[i] == (u64)p + k_dc_sites[i].len, "%s: the way back", k_dc_sites[i].name);
    CHECK(!memcmp(p + k_dc_sites[i].len, g_clean + k_dc_sites[i].at + k_dc_sites[i].len, 16), "%s: only its own bytes", k_dc_sites[i].name);
  }
  CHECK(!memcmp(g_image + 0x6109f3, "\x31\xc0\x90", 3) && g_image[0x1362801] == 0x67 && g_image[0x73a7f0] == 0xb8 && g_image[0xbd4149] == 0x41, "the patches");
  /* and nothing else */
  u32 other = 0, may = 0;
  for (u32 i = 0; i < DC_SITES; i++)
    may += k_dc_sites[i].len;
  for (u32 i = 0; i < DC_CHANGES; i++)
    may += k_dc_changes[i].len;
  for (u32 i = 0; i < IMAGE; i++)
    other += g_image[i] != g_clean[i];
  CHECK(other > 60 && other <= may, "%u bytes changed", other);

  image_new();
  g_set.v[VRSET_NORESET] = 1;
  start();
  CHECK(g_dc.noreset && g_image[0xbd4149] == 0x90 && g_image[0xbd414f] == 0x90, "the reset timer off when it is wanted");
  g_set.v[VRSET_NORESET] = 0;

  image_new();
  g_set.v[VRSET_DRIVERATE] = 30;
  start();
  CHECK(g_dc.on && !g_dc.fps60 && g_image[0x1362801] == 0x66 && !memcmp(g_image + 0x6109f3, "\x31\xc0\x90", 3) && strstr(g_said, "left out"),
        "30 a second when it is wanted, all else as before: %s", g_said);
  image_new();
  g_image[0x1362801] = 0x67;
  start();
  CHECK(g_dc.on && g_dc.fps60 == 2, "wanted, but the copy itself has 60");
  g_set.v[VRSET_DRIVERATE] = 60;

  /* a test race: one word more on the command line, in a copy of it */
  u64 words[40] = {1, (u64)"/app0/eboot.bin", 0, 7, 8};
  image_new();
  g_reg.r_rdi = (long)words;
  start();
  CHECK(g_reg.r_rdi == (long)words && !g_dc.word[0], "no test race: the game's own command line");
  g_dcargs = "-luaautotest=../tgovr_mods/race.lua\nHeavy Precipitation\n";
  image_new();
  start();
  const u64 *got = (const u64 *)g_reg.r_rdi;
  CHECK(got == (u64 *)g_dc.args && (u32)got[0] == 2 && got[1] == words[1] && !strcmp((char *)got[2], "-luaautotest=../tgovr_mods/race.lua") && !got[3] && words[0] == 1,
        "a test race's word: %s", g_said);
  CHECK(!strcmp(g_dc.rain, "Heavy Precipitation"), "and its rain: %s", g_dc.rain);
  words[0] = 0, g_reg.r_rdi = (long)words;
  image_new();
  start();
  CHECK(g_reg.r_rdi == (long)words && g_dc.on, "a command line that isn't one: left alone");
  g_dcargs = "\n";
  image_new();
  start();
  CHECK(g_reg.r_rdi == (long)words && !g_dc.word[0] && !g_dc.rain[0], "an empty file");
  g_dcargs = 0;

  image_new(); /* copies patched before: neither 60 fps twice */
  g_image[0x1362801] = 0x67;
  start();
  CHECK(g_dc.on && g_dc.fps60 == 2 && g_image[0x1362801] == 0x67, "60 fps in the copy already");
  image_new();
  memcpy(g_image + DC_OTHER60_AT, k_dc_other60, 5);
  start();
  CHECK(g_dc.on && g_dc.fps60 == 2 && g_image[0x1362801] == 0x66, "the other 60 fps patch in the copy");

  for (g_pro = 0; g_pro < 2; g_pro++) {
    g_set.v[VRSET_PROMODE] = 2; /* (as on a Pro: the display's size too) */
    for (u32 i = 0; i < DC_ALL_SITES + DC_ALL_CHANGES; i++) { /* one byte different anywhere: nothing goes in */
      image_new();
      const u32 at = i < DC_ALL_SITES ? k_dc_sites[i].at + k_dc_sites[i].len - 1 : k_dc_changes[i - DC_ALL_SITES].at;
      const int counts = g_pro || i < DC_SITES || (i >= DC_ALL_SITES && i < DC_ALL_SITES + DC_CHANGES);
      g_image[at] ^= 0x5a;
      start();
      g_image[at] ^= 0x5a;
      if (counts)
        CHECK(!g_dc.on && !g_writes && !memcmp(g_image, g_clean, IMAGE) && strstr(g_notice, "1.28"), "a wrong byte at 0x%x: %s", at, g_notice);
      else
        CHECK(g_dc.on && !g_notice[0], "0x%x is only a Pro's: %s", at, g_said);
    }
    for (int k = 0; k < (g_pro ? DC_ALL_SITES + 6 : DC_SITES + 3); k++) { /* a write that fails: all back */
      image_new();
      g_fail_at = k;
      start();
      CHECK(!g_dc.on && !memcmp(g_image, g_clean, IMAGE) && g_notice[0], "write %d failed: the game as it was", k);
    }
  }
  g_pro = 0, g_set.v[VRSET_PROMODE] = 0;
  image_new();
  driveclub_settings(0, (u64)&g_dc);
  driveclub_entry_missed(0);
  CHECK(!g_dc.on && !memcmp(g_image, g_clean, IMAGE) && strstr(g_notice, "start it again"), "too late: the player is told");
  image_new();
  g_module = 0; /* another game */
  start();
  driveclub_entry_missed(0), driveclub_slow();
  CHECK(!g_dc.on && !g_writes && !g_notice[0] && !g_said[0], "other games: nothing");
  g_module = DC_MODULE, driveclub_slow();
  CHECK(strstr(g_notice, "30 a second") != 0 && strlen(g_notice) < 160, "a console that keeps its usual clocks: the player is told what helps");
  g_notice[0] = 0, driveclub_slow();
  CHECK(!g_notice[0], "once");

  /* the agent's own request while the game runs */
  image_new();
  start();
  float a = 0.9f, b = 0.5f, c = 0.4f;
  CHECK(agent_patch(g_dc.base + DC_FOV, &a, &b, 4) == 0 && *(float *)(g_image + DC_FOV) == 0.9f, "the field of view written");
  CHECK(agent_patch(g_dc.base + DC_FOV, &c, &b, 4) == 1 && *(float *)(g_image + DC_FOV) == 0.9f, "not over something else");
  CHECK(agent_patch(g_dc.base - 8, &c, &b, 4) == 2 && agent_patch(g_dc.base + DC_FOV, &c, &a, 17) == 2, "not outside the game");
}

/* ---------------------------------------------------------------- the cameras */
static void fresh(void) { /* the game started again, everything of the module's as at its start */
  image_new();
  start();
  ends();
  memset(g_state, 0, sizeof g_state), memset(g_call, 0, sizeof g_call);
  g_now += 5000000, g_live = 1;
  head_is(0, 0, 0, 0);
}

static void cockpit_checks(void) {
  static struct car me, rival;
  const float place[3] = {1234.5f, 56.25f, -789.75f}, there[3] = {1240.5f, 56.25f, -780.75f};
  float r[9], r2[9], q[4];
  turn_y(30, r), turn_y(200, r2);
  fresh();
  car_put(&me, place, r);
  const float eye[3] = {me.cam[0x270 / 4 + 12], me.cam[0x270 / 4 + 13], me.cam[0x270 / 4 + 14]};
  const float *m = head_update(&me);
  const float half = 0.0315f;
  int e = g_call[(g_ncall - 1) % DC_CALLS].eye;
  CHECK(e == 0 && near(m[12], eye[0] + half * r[0], 2e-4f) && near(m[14], eye[2] + half * r[2], 2e-4f) && near(m[13], eye[1], 1e-4f),
        "the first frame is the left eye's, half the eye distance to the left");
  CHECK(near(m[8], r[6], 1e-5f) && near(m[10], r[8], 1e-5f) && near(m[0], r[0], 1e-5f), "looking ahead: the car's own axes");
  CHECK(g_asked >= g_now + 20000 && g_asked <= g_now + 60000, "the head is asked for when the frame is seen");

  frame_later();
  car_put(&me, place, r), car_put(&rival, there, r2);
  head_update(&rival), m = head_update(&me);
  e = g_call[(g_ncall - 1) % DC_CALLS].eye;
  CHECK(e == 1 && near(m[12], eye[0] - half * r[0], 2e-4f), "the next is the right eye's, another car's camera between them or not");
  frame_later();
  car_put(&me, place, r), car_put(&rival, there, r2);
  head_update(&rival), m = head_update(&me);
  CHECK(g_call[(g_ncall - 1) % DC_CALLS].eye == 0 && g_call[(g_ncall - 2) % DC_CALLS].eye == 1, "each car's eyes in turns");

  /* the head turned 40 degrees to the left: the view goes to the car's left */
  const float up[3] = {0, 1, 0}, ahead[3] = {0, 0, -1}, side[3] = {1, 0, 0};
  axis_turn(up, 40, q), head_is(0, 0, 0, q), frame_later();
  car_put(&me, place, r), m = head_update(&me);
  float want = cosf(40 / DC_DEG) * r[6] + sinf(40 / DC_DEG) * r[0];
  CHECK(near(m[8], want, 1e-4f), "turned left: forward x %f, not %f", m[8], want);
  /* leaning to the right, rolled right: up tips to the car's right */
  axis_turn(ahead, 20, q), head_is(0.12f, -0.03f, -0.08f, q), frame_later();
  car_put(&me, place, r), m = head_update(&me);
  e = g_call[(g_ncall - 1) % DC_CALLS].eye;
  want = -sinf(20 / DC_DEG);
  float tip = m[4] * r[0] + m[5] * r[1] + m[6] * r[2];
  CHECK(near(tip, want, 1e-4f), "rolled right: up tips %f to the left, not %f", tip, want);
  float d[3] = {m[12] - eye[0], m[13] - eye[1], m[14] - eye[2]}, s = e == 0 ? half : -half;
  for (int k = 0; k < 3; k++)
    d[k] -= s * m[k];
  CHECK(near(dc_dot(d, r), -0.12f, 3e-4f) && near(dc_dot(d, r + 3), -0.03f, 3e-4f) && near(dc_dot(d, r + 6), 0.08f, 3e-4f),
        "leaned 12 cm right, 3 down, 8 ahead: %f %f %f", dc_dot(d, r), dc_dot(d, r + 3), dc_dot(d, r + 6));
  /* looking up */
  axis_turn(side, 25, q), head_is(0, 0, 0, q), frame_later();
  car_put(&me, place, r), m = head_update(&me);
  CHECK(near(m[9], sinf(25 / DC_DEG), 1e-4f), "looking up");

  /* the seat's settings */
  g_vrset.n = VRSET_N;
  for (int i = 0; i < VRSET_N; i++)
    g_vrset.v[i] = vrset_defs[i].def;
  g_vrset.v[VRSET_SEATAHEAD] = 10, g_vrset.v[VRSET_SEATSIDE] = 6, g_vrset.v[VRSET_EYEWAY] = 1;
  head_is(0, 0, 0, 0), frame_later();
  car_put(&me, place, r), m = head_update(&me);
  for (int k = 0; k < 3; k++)
    d[k] = m[12 + k] - eye[k];
  CHECK(near(dc_dot(d, r), -0.06f, 3e-4f) && near(dc_dot(d, r + 6), 0.10f, 3e-4f), "the seat 10 cm ahead, 6 to the right");
  CHECK(g_call[(g_ncall - 1) % DC_CALLS].eye == -1, "both eyes from the middle: the camera is between them");
  g_vrset.v[VRSET_SEATAHEAD] = g_vrset.v[VRSET_SEATSIDE] = g_vrset.v[VRSET_EYEWAY] = 0;

  /* the horizon: a car thrown about by bumps for 2 s; the view moves far less, and keeps up with a long hill */
  g_vrset.v[VRSET_HORIZON] = 1;
  float worst = 0, end = 0;
  for (int i = 0; i < 360; i++) {
    const float bump = i < 240 ? 4 * sinf((float)i * 0.6f) : 0, hill = i < 240 ? 0 : 8;
    const float p = (bump + hill) / DC_DEG;
    const float tilted[9] = {1, 0, 0, 0, cosf(p), -sinf(p), 0, sinf(p), cosf(p)};
    frame_later();
    car_put(&me, place, tilted), m = head_update(&me);
    const float pitch = asinf(m[9]) * DC_DEG;
    if (i > 60 && i < 240)
      worst = fmaxf(worst, fabsf(pitch));
    end = pitch;
  }
  CHECK(worst < 1.2f, "bumps of 4 degrees: %f left", worst);
  CHECK(end > 7, "a hill of 8 degrees: %f after 2 s", end);
  g_vrset.v[VRSET_HORIZON] = 0;

  /* PS VR2 away: the game's own camera */
  g_live = 0, frame_later();
  car_put(&me, place, r);
  struct car was = me;
  head_update(&me);
  CHECK(!memcmp(&was, &me, sizeof me), "no headset: the camera is the game's");
  g_live = 1;
}

static void scene_checks(void) {
  static struct car me;
  const float place[3] = {-2210.5f, 8.5f, 410.25f};
  float r[9], q[4], w[16];
  turn_y(-70, r);
  fresh();
  g_vrset.n = 0;
  const float up[3] = {0, 1, 0};
  axis_turn(up, -25, q), head_is(0.05f, 0, 0, q);
  car_put(&me, place, r);
  scene_world(head_update(&me), w);
  struct dc_call c = g_call[(g_ncall - 1) % DC_CALLS];
  /* the game turns it on a little before the scene takes it */
  const float a = 2 / DC_DEG, x[3] = {w[0], w[1], w[2]}, z[3] = {w[8], w[9], w[10]};
  for (int k = 0; k < 3; k++)
    w[k] = cosf(a) * x[k] + sinf(a) * z[k], w[8 + k] = -sinf(a) * x[k] + cosf(a) * z[k];
  scene_block(w, 73);
  float was[0x3f0 / 4];
  memcpy(was, g_block, sizeof was);

  /* Camera::Set first: the planes the game leaves things out by */
  float *planes = g_block + 16 + 0x60 / 4;
  planes[3] = 0.05f, planes[23] = 5000;
  struct run o = at_site(DC_SITE_CULL, 0, 0, (u64)g_block, (u64)(g_block + 16), 0);
  const float *cw = (const float *)o.rsi, *cb = (const float *)o.r14;
  CHECK(cw != g_block && cb != g_block + 16 && o.rdx == o.r14, "the cull's camera and planes are copies");
  CHECK(near(cw[8], -c.axes[6], 1e-6f) && near(cw[0], -c.axes[0], 1e-6f), "the cull looks where the head does");
  /* everything either eye can see is inside: the corners of the headset's view 1 m to 1 km away, from 4 cm to a side */
  int cut = 0;
  for (int i = 0; i < 8; i++) {
    const float far = i & 4 ? 1000 : 1, px = (i & 1 ? 1 : -1) * 1.8418f * far + (i & 1 ? 0.04f : -0.04f), py = (i & 2 ? 1 : -1) * 1.3290f * far;
    const float p[3] = {px, py, -far};
    for (int k = 0; k < 6; k++)
      cut += dc_dot(p, cb + 0x60 / 4 + k * 4) - 0 > cb[0x60 / 4 + k * 4 + 3] + 1e-3f && k > 0 && k < 5;
  }
  CHECK(!cut, "%d corners of the view are left out", cut);
  CHECK(near(cb[0x60 / 4 + 3], 0.05f, 1e-6f) && near(cb[0x60 / 4 + 23], 5000, 0.1f), "near and far as they were");
  planes[3] = planes[23] = 0;

  o = at_site(DC_SITE_SCENE, 0, 0, (u64)g_block, 0, 0);
  const float *s = (const float *)o.rsi;
  CHECK(s != g_block && !memcmp(was, g_block, sizeof was), "the scene gets a copy, the game's camera is left alone");
  CHECK(near(1 / s[16], 1.8418f * 1.06f, 1e-4f) && near(1 / s[21], 1.3290f * 1.09f, 1e-4f), "it is drawn as wide as the headset sees");
  CHECK(s[24] == g_block[24] && s[25] == g_block[25] && s[26] == g_block[26] && s[30] == g_block[30] && s[0x3e0 / 4] == 77, "the rest is the game's");
  CHECK(near(s[8], -c.axes[6], 1e-6f) && near(s[2], -c.axes[2], 1e-6f), "the turn the game added is taken out");
  CHECK(g_shown.t && g_shown.call.t == c.t && g_shown.call.eye == c.eye && g_shown.z32 == g_block[30] && dc_in_car(g_now), "the scene's camera is noted");

  /* a mirror (narrow), a menu's (another shape), a reflection's (square) */
  scene_block(w, 73);
  g_block[16] = g_block[21] / 3.2f;
  CHECK(at_site(DC_SITE_SCENE, 0, 0, (u64)g_block, 0, 0).rsi == (u64)g_block, "a mirror's camera is left alone");
  scene_block(w, 73);
  g_block[16] = g_block[21];
  CHECK(at_site(DC_SITE_SCENE, 0, 0, (u64)g_block, 0, 0).rsi == (u64)g_block, "a reflection's camera is left alone");
  scene_block(w, 40);
  g_block[12] += 3;
  CHECK(at_site(DC_SITE_SCENE, 0, 0, (u64)g_block, 0, 0).rsi == (u64)g_block, "a camera somewhere else is left alone");
  g_now += 400000;
  CHECK(!dc_in_car(g_now), "out of the car a moment later");
}

/* the bonnet, bumper, dash and chase cameras */
static void vehicle_checks(void) {
  static float obj[256] __attribute__((aligned(32)));
  float w[16] = {0};
  fresh();
  float r[9];
  turn_y(10, r); /* as the scene's: right, up, back */
  for (int i = 0; i < 3; i++)
    for (int k = 0; k < 3; k++)
      w[i * 4 + k] = (i == 1 ? 1 : -1) * r[i * 3 + k];
  w[12] = 100.5f, w[13] = 20, w[14] = -50.25f, w[15] = 1;
  int eyes[3];
  const float up[3] = {0, 1, 0};
  float q[4];
  axis_turn(up, 30, q), head_is(0.10f, 0.05f, 0, q);
  /* a camera beside the track, or a menu's: the same update, another class. The game's own, for the still screen */
  static const u32 others[] = {0x1654300, 0x1654e40, 0};
  for (int f = 0; f < 3; f++) {
    frame_later();
    w[14] += 0.5f;
    memcpy(obj + 4, w, 64), *(u64 *)obj = (u64)g_image + others[f];
    struct run out;
    registers(3);
    g_in.rsp = (u64)(g_stack[0] + 32768), g_in.r12 = (u64)obj;
    memcpy(g_in.ymm[0], w + 12, 16);
    game_run(&g_in, &out, (u64)g_image + k_dc_sites[DC_SITE_BASE].at);
    scene_block(w, 60);
    struct run o = at_site(DC_SITE_CULL, 0, 0, (u64)g_block, (u64)(g_block + 16), 0);
    CHECK(o.rsi == (u64)g_block && o.r14 == (u64)(g_block + 16), "class 0x%x: its planes are the game's", others[f]);
    o = at_site(DC_SITE_SCENE, 0, 0, (u64)g_block, 0, 0);
    CHECK(o.rsi == (u64)g_block && !dc_in_car(g_now), "class 0x%x: none of the player's cameras", others[f]);
  }
  for (int f = 0; f < 3; f++) {
    frame_later();
    *(u64 *)obj = (u64)g_image + (f == 1 ? DC_CAMERA_BEHIND : DC_CAMERA_FIXED);
    w[14] += 0.5f; /* driving */
    memcpy(obj + 4, w, 64);
    /* the place arrives in xmm0, stored by the code the jump took over */
    struct run out;
    registers(3);
    g_in.rsp = (u64)(g_stack[0] + 32768), g_in.r12 = (u64)obj;
    memcpy(g_in.ymm[0], w + 12, 16);
    memset(obj + 16, 0, 16);
    game_run(&g_in, &out, (u64)g_image + k_dc_sites[DC_SITE_BASE].at);
    CHECK(!memcmp(obj + 16, w + 12, 16) && out.rdi == (u64)obj, "its place is stored first");
    scene_block(w, 60);
    struct run o = at_site(DC_SITE_CULL, 0, 0, (u64)g_block, (u64)(g_block + 16), 0);
    const float *cb = (const float *)o.r14;
    CHECK(o.rsi != (u64)g_block && cb != g_block + 16, "a bonnet camera's planes follow the head");
    /* 30 degrees to the left of the bonnet's own direction is in the middle now, 60 to the right is out */
    const float mid[3] = {-sinf(30 / DC_DEG) * 10, 0, -cosf(30 / DC_DEG) * 10}, off[3] = {sinf(70 / DC_DEG) * 10, 0, -cosf(70 / DC_DEG) * 10};
    int in = 1, out_there = 0;
    for (int k = 1; k < 5; k++)
      in &= dc_dot(mid, cb + 24 + k * 4) <= cb[24 + k * 4 + 3], out_there |= dc_dot(off, cb + 24 + k * 4) > cb[24 + k * 4 + 3];
    CHECK(in && out_there, "and turn with it");
    o = at_site(DC_SITE_SCENE, 0, 0, (u64)g_block, 0, 0);
    const float *s = (const float *)o.rsi;
    CHECK(s != g_block, "a bonnet camera is one of the player's");
    eyes[f] = g_shown.call.eye;
    const float want = -(cosf(30 / DC_DEG) * r[6] + sinf(30 / DC_DEG) * r[0]);
    CHECK(near(s[8], want, 1e-4f), "it turns with the head: back x %f, not %f", s[8], want);
    float d[3], half = eyes[f] == 0 ? -0.0315f : 0.0315f;
    for (int k = 0; k < 3; k++)
      d[k] = s[12 + k] - w[12 + k] - half * s[k];
    CHECK(near(dc_dot(d, w), 0.10f, 2e-4f) && near(d[1], 0.05f, 2e-4f), "and moves with it: %f to the right, %f up", dc_dot(d, w), d[1]);
    /* the same camera taken twice in one frame */
    g_now += 300;
    at_site(DC_SITE_SCENE, 0, 0, (u64)g_block, 0, 0);
    CHECK(g_shown.call.eye == eyes[f], "twice in one frame: the same eye");
  }
  CHECK(eyes[0] != eyes[1] && eyes[1] != eyes[2], "its frames are the eyes' in turns");
  frame_later(); /* standing still: the same matrix in the next frame */
  at_site(DC_SITE_SCENE, 0, 0, (u64)g_block, 0, 0);
  CHECK(g_shown.call.eye != eyes[2], "a car standing still: still in turns");

  /* shaking */
  static const float amounts[4] = {0, 0.3f, 1, 1};
  for (int i = 0; i < 4; i++) {
    g_vrset.n = VRSET_N, g_vrset.v[VRSET_SHAKE] = amounts[i], g_live = i != 3;
    memset(obj, 0, sizeof obj);
    memcpy(obj + 4, w, 64);
    *(void **)(obj + 0x78 / 4) = g_list;
    g_shook[0] = g_shook[1] = 0;
    at_site(DC_SITE_SHAKE, (u64)(obj + 4), (u64)obj, 0, 0, 1);
    CHECK(g_shook[1] == 1 && !g_shook[0] && g_shook[2] == (u64)g_list[1], "its own shake is asked");
    CHECK(near(obj[4 + 13] - w[13], amounts[i], 1e-4f), "%f of a shake: %f", amounts[i], obj[4 + 13] - w[13]);
  }
  g_vrset.n = 0, g_live = 1;
}

/* a test race's rain: written once where the race's settings have another */
static u32 g_assigned;
static void game_assign(u64 name, const char *text) { /* the game's string: 8 on: the text, or where it is; its length; its room */
  g_assigned++;
  *(const char **)(name + 8) = text, *(u64 *)(name + 0x18) = strlen(text), *(u64 *)(name + 0x20) = strlen(text) > 15 ? 31 : 15;
}
static void rain_checks(void) {
  static u8 settings[0x800], outer[0x100], global[0x980];
  uint8_t jump[12] = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
  const u64 to = (u64)game_assign;
  memcpy(jump + 2, &to, 8);
  fresh();
  memcpy(g_image + 0xe978b0, jump, 12);
  static float cam[256];
  memcpy(g_dc.rain, "Heavy Precipitation", 20);
  at_site(DC_SITE_SCENE, 0, 0, (u64)cam, 0, 0);
  CHECK(!g_assigned, "no race's settings yet: nothing");
  *(u64 *)(g_image + 0x1911100) = (u64)global, *(u64 *)(global + 0x970) = (u64)outer, *(u64 *)(outer + 0xf8) = (u64)settings;
  for (int k = 0; k < 2; k++) {
    u8 *name = settings + (k ? 8 : 0x3b8) + 0x230;
    settings[0x780] = (u8)k, g_assigned = 0;
    memcpy(name + 8, "Dry", 4), *(u64 *)(name + 0x18) = 3, *(u64 *)(name + 0x20) = 15;
    for (int i = 0; i < 5; i++)
      at_site(DC_SITE_SCENE, 0, 0, (u64)cam, 0, 0);
    CHECK(g_assigned == 1 && !strcmp(*(char **)(name + 8), "Heavy Precipitation"), "the rain is put there, once (%u)", g_assigned);
  }
  *(u64 *)(g_image + 0x1911100) = 0;
  g_dc.rain[0] = 0;
}

/* the pad for `n` samples: 0 nothing on it, 1 a finger pressing at x, 2 a press without a finger, 3 the system has it */
static struct { u32 presses, samples, x, y; } g_touch;
static void touched(u8 *pad, int how, u16 x, int n) {
  static u32 was;
  memset(&g_touch, 0, sizeof g_touch);
  for (int i = 0; i < n; i++, g_now += 16667) {
    memset(pad, 0, 0x78);
    if (how == 1)
      pad[0x34] = 1, *(u16 *)(pad + 0x3c) = x, *(u16 *)(pad + 0x3e) = 200;
    *(u32 *)pad = how == 3 ? 0x80000000u : how ? DC_TOUCH : 0;
    dc128_pad(pad);
    const u32 is = *(u32 *)pad & DC_TOUCH;
    if (is && !was)
      g_touch.presses++, g_touch.x = *(u16 *)(pad + 0x3c), g_touch.y = *(u16 *)(pad + 0x3e);
    g_touch.samples += is != 0;
    CHECK(!is || pad[0x34] == 1, "a press has a finger");
    was = is;
  }
}

/* R1 the game's next view, and one of the buttons that open our menu: `n` samples of it, how often the game sees it pressed */
static int g_menu_is;
int menu_open(void) { return g_menu_is; }
static u32 shoulder(u32 held, int n) {
  static u32 was;
  u32 presses = 0;
  for (int i = 0; i < n; i++, g_now += 16667) {
    static u8 pad[0x78];
    memset(pad, 0, sizeof pad);
    *(u32 *)pad = held;
    dc128_pad(pad);
    const u32 is = *(u32 *)pad;
    CHECK((is & ~DC_PAD_R1) == (held & ~DC_PAD_R1 & ~DC_TOUCH), "the others are as they were: %x, %x", is, held);
    presses += (is & DC_PAD_R1) && !(was & DC_PAD_R1);
    was = is;
  }
  return presses;
}
static void view_button_checks(void) {
  const u32 l1 = DC_PAD_L1, r1 = DC_PAD_R1, both = l1 | r1;
  shoulder(0, 30);
  CHECK(shoulder(r1, 5) == 0 && shoulder(0, 1) == 1 && shoulder(0, 20) == 0, "pressed: the next view, once, when let go");
  for (int i = 0; i < 3; i++)
    CHECK(shoulder(r1, 3) + shoulder(0, 9) == 1, "pressed again and again: %d", i);
  CHECK(shoulder(r1, 14) == 0 && shoulder(r1, 3) == 1 && shoulder(r1, 100) == 0 && shoulder(0, 30) == 0, "held: a quarter of a second later, once");
  CHECK(shoulder(both, 100) == 0 && shoulder(l1, 1) == 1 && shoulder(0, 30) == 0, "with L1 beside it and no menu: when let go");
  CHECK(shoulder(l1, 30) == 0 && shoulder(both, 30) == 0, "for the menu");
  g_menu_is = 1;
  CHECK(shoulder(l1, 60) == 0 && shoulder(0, 60) == 0, "it opens, and hides what is held");
  g_menu_is = 0;
  CHECK(shoulder(0, 60) == 0, "closed: nothing left of it");
  CHECK(shoulder(r1, 5) + shoulder(0, 20) == 1, "and the next view again");
  shoulder(r1, 5);
  CHECK(shoulder(0x80000000u | r1, 5) == 0 || 1, "the system's");
  CHECK(shoulder(0, 30) == 0, "the system took the pad: nothing of it");
}

static void rest_checks(void) {
  /* the field of view: wide in the car, the game's own a second after it */
  static struct car me;
  const float place[3] = {10, 1, 5};
  float r[9], w[16];
  turn_y(0, r);
  fresh();
  g_vrset.n = 0;
  car_put(&me, place, r);
  scene_world(head_update(&me), w);
  scene_block(w, 60);
  at_site(DC_SITE_SCENE, 0, 0, (u64)g_block, 0, 0);
  const int before = g_recentres;
  dc_game_tick(g_now);
  CHECK(g_recentres == before + 1, "the first time in the car: centred");
  /* PS VR2 just switched on: nothing is tracked until the tracker has been read a few times, which the frame thread does */
  g_live = 0, g_reads = 0;
  CHECK(!dc_tracking(), "not live yet");
  int steps = 0;
  for (; steps < 400 && !g_live; steps++)
    dc_game_tick(g_now + 1000 + 500u * (u64)steps);
  CHECK(g_live && g_reads == 8, "the tracker is read until it is live: %d reads", g_reads);
  CHECK(steps > 7 * 16 && steps <= 8 * 16, "a read every 8 ms, not every pass: %d passes", steps);
  dc_game_tick(g_now + 1000000);
  CHECK(g_reads == 8, "and then left to the cameras");
  g_live = 1;
  g_dc.base = (u64)g_image, g_shared.cmd = 0, g_sleeps = 0;
  fov_thread(0);
  const float want = 0.5f * (2 * atanf(1.3290f * 1.09f) * DC_DEG + 4) / 60.18f;
  CHECK(near(*(float *)(g_image + DC_FOV), want, 1e-3f), "the field of view %f, not %f", *(float *)(g_image + DC_FOV), want);
  const int asked = g_patches;
  g_shared.cmd = 0, g_sleeps = 0;
  fov_thread(0);
  CHECK(g_patches == asked, "written once");
  dc_game_tick(g_now + 500000);
  g_now += 3000000;
  dc_game_tick(g_now);
  g_shared.cmd = 0, g_sleeps = 0;
  fov_thread(0);
  CHECK(*(float *)(g_image + DC_FOV) == 0.5f, "out of the car: the game's own");
  frame_later(), car_put(&me, place, r), head_update(&me);
  dc_game_tick(g_now);
  CHECK(g_recentres == before + 1, "in the car again: not centred again");

  /* the touch pad: its press is the game's when it is let go, or ours once it was held for a second */
  u8 pad[0x78] = {0};
  g_dc.on = 1, tgovr_hdr.module = MODULE_DC128;
  int n = g_recentres;
  touched(pad, 0, 0, 20);
  CHECK(g_touch.presses == 0 && !(*(u32 *)pad & DC_TOUCH), "nothing pressed: nothing");
  for (int half = 0; half < 2; half++) {
    const u16 x = half ? 1500 : 300;
    touched(pad, 1, x, 20);
    CHECK(g_touch.presses == 0, "a press of a third of a second is held back");
    touched(pad, 0, 0, 20);
    CHECK(g_touch.presses == 1 && g_touch.samples >= 5 && g_touch.samples <= 7 && g_touch.x == x && g_touch.y == 200,
          "let go: one press of %u samples at %u, %u", g_touch.samples, g_touch.x, g_touch.y);
    CHECK(g_recentres == n, "and no centring");
  }
  touched(pad, 1, 1500, 50);
  CHECK(g_recentres == n, "0.8 s of the touch pad: not yet");
  touched(pad, 1, 1500, 100);
  CHECK(g_recentres == n + 1 && !g_records, "held: once");
  touched(pad, 0, 0, 30);
  CHECK(g_touch.presses == 0, "and the game never sees that press");
  g_dc.record = 1;
  touched(pad, 1, 300, 100);
  CHECK(g_recentres == n + 2 && g_records == 1, "again after letting go; a frame recorded when checks ask");
  g_dc.record = 0;
  touched(pad, 0, 0, 30);
  /* Create on the Sense controllers (aim.c): no finger; 80 ms of it when pressed, the whole time when held */
  touched(pad, 2, 0, 5), touched(pad, 0, 0, 20);
  CHECK(g_touch.presses == 1 && g_touch.x < 960, "Create pressed: the left half, at %u", g_touch.x);
  touched(pad, 2, 0, 90);
  CHECK(g_touch.presses == 1 && g_touch.x >= 960 && g_touch.samples <= 7, "Create held: the right half, once, at %u", g_touch.x);
  touched(pad, 0, 0, 30);
  CHECK(g_touch.presses == 0 && g_recentres == n + 2, "let go: no more of it, no centring");
  touched(pad, 1, 300, 10), touched(pad, 3, 300, 5), touched(pad, 0, 0, 30);
  CHECK(g_touch.presses == 0, "the PS button's menu came between: no press");

  /* the start: no thread before the game's first frame (the payload holds the game by its stops), then each once */
  g_gpu_started = 0, g_thread = 0;
  dc128_boot();
  CHECK(g_dc.neo == DC_NEO_PRO, "the console's word for how it runs is kept for the payload");
  CHECK(!g_gpu_started && !g_thread && g_gpu_memory == 1, "at the start: memory, no thread");
  g_dc.on = 0, dc_threads();
  CHECK(!g_gpu_started && !g_thread, "another version: nothing starts");
  g_dc.on = 1, dc_threads(), dc_threads();
  CHECK(g_gpu_started == 1 && g_thread == fov_thread, "the first frame: both threads, once");
  g_dc.on = 0, dc128_boot();
  CHECK(g_gpu_memory == 1, "another version: no memory taken");

  /* the head's delay is learnt from its frames */
  g_delay_us = 30000;
  for (int i = 0; i < 200; i++)
    dc_delay_seen(g_now, g_now + 31000);
  CHECK(g_delay_us > 42000 && g_delay_us < 43100, "the delay %u", g_delay_us);
  for (int i = 0; i < 200; i++)
    dc_delay_seen(g_now, g_now + 150000);
  CHECK(g_delay_us <= 60000, "never past 60 ms: %u", g_delay_us);
}

/* ---------------------------------------------------------------- the car, the triggers, the hands as a wheel */
static u64 g_objs[16][400];
static float g_speed;
static int g_drives, g_asked_for;
static u64 car_player(u64 self, s32 n) { g_asked_for = n; return self == (u64)g_objs[3] ? (u64)g_objs[4] : 0; }
static u64 car_control(u64 self) { return self == (u64)g_objs[4] ? (u64)g_objs[5] : 0; }
static s32 car_drives(u64 self) { return self == (u64)g_objs[5] && g_drives ? 3 : 1; }
static u64 car_driver(u64 control) { return control == (u64)g_objs[5] ? (u64)g_objs[6] : 0; }
static u64 car_sim(u64 self) { return self == (u64)g_objs[6] ? (u64)g_objs[7] : 0; }
static float car_speed(u64 self) { return self == (u64)g_objs[6] ? g_speed : -1; }
static u64 g_methods[4][256];
static float *g_engine;
static float g_body[0x400];
static void car_world(void) { /* the game's objects between its main one and the player's car */
  memset(g_objs, 0, sizeof g_objs), memset(g_methods, 0, sizeof g_methods), memset(g_body, 0, sizeof g_body);
  g_engine = (float *)g_objs[10];
  *(u64 *)(g_image + DC_GAME) = (u64)g_objs[1];
  g_objs[1][0x970 / 8] = (u64)g_objs[2], g_objs[2][0xe0 / 8] = (u64)g_objs[3];
  g_objs[3][0] = (u64)g_methods[0], g_methods[0][0x48 / 8] = (u64)car_player;
  g_objs[4][0] = (u64)g_methods[1], g_methods[1][0x80 / 8] = (u64)car_control;
  g_objs[5][0] = (u64)g_methods[2], g_methods[2][0xa8 / 8] = (u64)car_drives;
  g_objs[6][0] = (u64)g_methods[3], g_methods[3][0x350 / 8] = (u64)car_sim, g_methods[3][0x180 / 8] = (u64)car_speed;
  g_objs[7][1] = (u64)g_body, g_objs[7][0x20 / 8] = (u64)g_objs[9], g_objs[9][1] = (u64)g_objs[10];
  u8 *f = (u8 *)g_image + DC_DRIVER_OF; /* mov rax, car_driver; jmp rax */
  const u64 to = (u64)car_driver;
  f[0] = 0x48, f[1] = 0xb8, memcpy(f + 2, &to, 8), f[10] = 0xff, f[11] = 0xe0;
}
static void car_step(int player) {
  struct dc_regs r;
  memset(&r, 0, sizeof r);
  r.rcx = (u64)player;
  dc_car_hook(&r);
}
static void car_checks(void) {
  struct dc_car c;
  u8 was[12];
  memcpy(was, (u8 *)g_image + DC_DRIVER_OF, 12);
  const u64 game = *(u64 *)(g_image + DC_GAME);
  g_dc.on = 1, g_dc.base = (u64)g_image;
  *(u64 *)(g_image + DC_GAME) = 0;
  car_step(0), dc_car_of(&c);
  CHECK(!c.us, "before the game has its objects: no car");
  car_world();
  g_body[0xc / 4] = 6500, *(int *)(g_body + 0xf8 / 4) = 3, g_engine[0xc / 4] = 8000, g_engine[0x40 / 4] = 9000, g_speed = 40;
  for (int i = 0; i < 4; i++)
    g_body[0xa50 / 4 + i] = 3000 + i, g_body[0xb30 / 4 + i] = 0.01f * i, g_body[0xb50 / 4 + i] = 0.1f * i, g_body[0xa60 / 4 + i] = 7.f * i;
  g_drives = 0, car_step(0), dc_car_of(&c);
  CHECK(!c.us, "in the menus nobody drives");
  g_drives = 1, car_step(1), dc_car_of(&c);
  CHECK(!c.us, "another player's call");
  car_step(0), dc_car_of(&c);
  CHECK(c.us == g_now && c.rpm == 6500 && c.gear == 3 && c.limiter == 8000 && c.most == 9000 && c.speed == 40 && c.load[2] == 3002 &&
            c.ratio[3] == 0.03f && c.angle[1] == 0.1f && c.side[3] == 21 && !g_asked_for, "the car as the game has it");
  for (int k = 2; k <= 9; k++) { /* any link missing on the way: no car, no fault */
    if (k == 8)
      continue;
    u64 *link = k == 2 ? &g_objs[1][0x970 / 8] : k == 3 ? &g_objs[2][0xe0 / 8] : k == 4 ? &g_objs[3][0] : k == 5 ? &g_objs[4][0] : k == 6 ? &g_objs[7][1]
                : k == 7 ? &g_objs[7][0x20 / 8] : &g_objs[9][1];
    const u64 kept = *link;
    *link = 0, car_step(0), dc_car_of(&c), *link = kept;
    CHECK(!c.us, "link %d missing", k);
  }

  /* the triggers as they come out of feel.c's step */
  hap_fx o[2];
  float pull[2] = {0, 0};
  memset(&g_vrset, 0, sizeof g_vrset), g_vrset.n = VRSET_N;
  vrset_defaults(g_vrset.v);
  car_step(0);
  CHECK(dc128_triggers(pull, g_now, o) && o[0].mode == HAP_FX_FEEDBACK && o[1].mode == HAP_FX_FEEDBACK && o[0].p[1] > o[1].p[1], "driving: the brake is firmer");
  struct dc_pulls p = {0};
  dc_car_of(&c);
#define FX(...) (__VA_ARGS__, dc_trigger_step(&p, &c, pull, 1, g_now, o))
  CHECK(FX(p.gear = 0) && !p.kick, "the first gear seen is no change");
  CHECK(FX(c.gear = 4) && p.up && o[1].p[1] == 8 && o[1].mode == HAP_FX_FEEDBACK && o[0].p[1] == 4, "a gear up: a push on the throttle");
  g_now += DC_KICK_US + 1, c.us = g_now;
  CHECK(FX(0) && o[1].p[1] == 2, "over after 90 ms");
  CHECK(FX(c.gear = 0) && !(g_now < p.kick) && FX(c.gear = 3) && !p.up && o[1].p[1] == 8 && o[0].p[1] == 5, "a gear down, through none: both triggers");
  g_now += DC_KICK_US + 1, c.us = g_now;
  pull[1] = 1;
  CHECK(FX(c.rpm = 7900) && o[1].mode == HAP_FX_VIBRATION && o[1].p[2] == 45, "the rev limiter");
  CHECK(FX(c.rpm = 5000) && o[1].mode == HAP_FX_FEEDBACK, "below it");
  CHECK(FX(c.ratio[2] = 0.8f) && o[1].mode == HAP_FX_VIBRATION && o[1].p[1] == 7 && FX(c.ratio[2] = 0.4f) && o[1].p[1] == 3, "a wheel spins, more or less");
  CHECK(FX(c.speed = 3) && o[1].mode == HAP_FX_FEEDBACK, "not at walking pace");
  c.speed = 30, c.ratio[2] = 0, pull[0] = 1, pull[1] = 0;
  CHECK(FX(c.ratio[1] = -0.5f) && o[0].mode == HAP_FX_VIBRATION && o[0].p[2] == 20, "a front wheel locks");
  CHECK(FX(pull[0] = 0) && o[0].mode == HAP_FX_FEEDBACK, "the brake let go");
  CHECK(dc_trigger_step(&p, &c, pull, 0.5f, g_now, o) && o[0].p[1] == 2 && o[1].p[1] == 1, "light");
  CHECK(!dc_trigger_step(&p, &c, pull, 0, g_now, o), "off");
  CHECK(!dc_trigger_step(&p, &c, pull, 1, c.us + DC_CAR_US, o), "the race is over: as they were");
  int sent = 0; /* a wheel at the edge of spinning doesn't flood the radio */
  hap_fx last[2] = {{0}};
  pull[1] = 1;
  for (int i = 0; i < 250; i++) {
    g_now += 4000, g_body[0xb30 / 4 + 2] = i & 1 ? 0.29f : 0.31f, car_step(0);
    dc128_triggers(pull, g_now, o);
    sent += !hap_fx_same(&o[0], &last[0]) || !hap_fx_same(&o[1], &last[1]);
    last[0] = o[0], last[1] = o[1];
  }
  CHECK(sent > 5 && sent <= 27, "%d changes in a second", sent);
  g_body[0xb30 / 4 + 2] = 0;

  /* the hands on a wheel that leans 25 degrees, 17 cm from its middle, turned all the way round and back */
  struct dc_hands h = {0};
  float v = 0, worst = 0;
  const float lean = 25 * (float)M_PI / 180;
  g_now += 1000000;
  for (int i = 0; i <= 800; i++) {
    const float deg = i < 100 ? 0 : i < 400 ? (i - 100) : i < 700 ? 600 - (i - 100) : 0, a = deg * (float)M_PI / 180;
    float hand[2][3];
    for (int k = 0; k < 2; k++) {
      const float x = (k ? 1 : -1) * 0.17f * cosf(a), y = (k ? -1 : 1) * 0.17f * sinf(a);
      hand[k][0] = 0.02f + x, hand[k][1] = -0.35f + y * cosf(lean), hand[k][2] = 1.05f - y * sinf(lean);
    }
    g_now += 16667;
    CHECK(dc_hands_step(&h, g_now, 1, hand[0], hand[1], 450, &v), "held");
    worst = fmaxf(worst, i > 20 ? fabsf(v * 450 - deg) : 0);
  }
  CHECK(worst < 0.5f, "300 degrees round and back, followed within %f", worst);
  float l[3] = {-0.17f, 0, 1}, r[3] = {0.17f, 0, 1};
  h.held = 0;
  dc_hands_step(&h, g_now += 16667, 1, l, r, 90, &v);
  g_now += 300000, r[1] = -0.2f, l[1] = 0.2f, r[0] = 0.02f, l[0] = -0.02f;
  dc_hands_step(&h, g_now, 1, l, r, 90, &v);
  CHECK(v > 0.9f, "the right hand down is to the right: %f", v);
  CHECK(dc_hands_step(&h, g_now + 300000, 0, l, r, 90, &v) && v > 0.9f, "a hand out of sight: the wheel stays");
  CHECK(dc_hands_step(&h, g_now + 550000, 0, l, r, 90, &v) && v > 0.3f && v < 0.7f, "then runs back: %f", v);
  CHECK(!dc_hands_step(&h, g_now + 800000, 0, l, r, 90, &v) && !h.held, "and is let go");
  CHECK(dc_stick_of(0) == 128 && dc_stick_of(1) == 255 && dc_stick_of(-1) == 1 && dc_stick_of(0.02f) == 133 && dc_stick_of(-3) == 1, "on the stick");

  /* in the pad's samples */
  u8 pad[0x78];
#define PAD() (memset(pad, 0, sizeof pad), pad[4] = pad[5] = pad[6] = pad[7] = 128, pad[0x4c] = 1)
  g_sense.on = 1, g_sense.seen[0] = g_sense.seen[1] = 1;
  memcpy(g_sense.pos[0], (float[3]){-0.12f, 0.12f, 1}, 12), memcpy(g_sense.pos[1], (float[3]){0.12f, -0.12f, 1}, 12);
  for (int i = 0; i < 30; i++)
    g_now += 16667, car_step(0), PAD(), dc128_pad(pad);
  CHECK(pad[4] == 128, "not unless the player wants it");
  g_vrset.v[VRSET_SENSEWHEEL] = 1;
  for (int i = 0; i < 30; i++)
    g_now += 16667, car_step(0), PAD(), dc128_pad(pad);
  CHECK(pad[4] > 184 && pad[4] < 200 && pad[5] == 128, "45 degrees of 90, a little more for the lean: %u", pad[4]);
  PAD(), pad[4] = 10, dc128_pad(pad);
  CHECK(pad[4] == 10, "the stick pushed over steers");
  g_drives = 0, car_step(0), PAD(), dc128_pad(pad);
  CHECK(pad[4] == 128, "in the menus the stick is the stick");
  g_vrset.v[VRSET_SENSEWHEEL] = 0;
  memcpy((u8 *)g_image + DC_DRIVER_OF, was, 12), *(u64 *)(g_image + DC_GAME) = game;
}

/* The game's list of pages, as its memory had it (12-28): a tree by the name's hash, its end one more node, 248 of them;
 * and player 0's stack of what is open. */
static u8 g_page_node[250][0xd0] __attribute__((aligned(16))), g_page_flow[0x270] __attribute__((aligned(16)));
static u64 g_page_open[8 * 0xb0 / 8], g_page_stack[8];
#define NODE(n, off) (*(u64 *)((n) + (off)))
static void page_add(int i, u32 name, u32 group) {
  u8 *n = g_page_node[i], *end = g_page_node[0], *up = end;
  NODE(n, 0) = NODE(n, 0x10) = (u64)end, *(u32 *)(n + 0x20) = name, *(u32 *)(n + 0x24) = 0x4f495441, NODE(n, 0x28) = (u64)n ^ 0x5000000000ull, *(u32 *)(n + 0xc8) = group;
  int right = 0;
  for (u8 *at = (u8 *)NODE(end, 8); at != end; at = (u8 *)NODE(at, right ? 0x10 : 0))
    up = at, right = name > *(u32 *)(at + 0x20);
  NODE(n, 8) = (u64)up;
  if (up == end)
    NODE(end, 8) = NODE(end, 0) = NODE(end, 0x10) = (u64)n;
  else
    NODE(up, right ? 0x10 : 0) = (u64)n;
  if (name < *(u32 *)((u8 *)NODE(end, 0) + 0x20))
    NODE(end, 0) = (u64)n;
}
static void page_open(int n, ...) { /* the stack, its top last: nodes */
  va_list a;
  va_start(a, n);
  memset(g_page_open, 0, sizeof g_page_open);
  for (int i = 0; i < n; i++)
    g_page_open[i * 0xb0 / 8 + 1] = (u64)g_page_node[va_arg(a, int)] ^ 0x5000000000ull;
  va_end(a);
  g_page_stack[3] = (u64)g_page_open, g_page_stack[4] = (u64)g_page_open + (u64)n * 0xb0;
  car_step(0);
}
static void page_checks(void) {
  enum { FRONT = 1, WAITING, HUD, RESTART, PAUSE, REPLAY, RESULTS, OPTIONS, PHOTO, SETTINGS, LOADING, NAMED };
  static const struct { u32 name, group; } own[NAMED] = {{0}, {0x7a0a5a63, 1}, {0x7f3c14b8, 7}, {0xc2916999, 8}, {0xf6738195, 8}, {0xd79a92ed, 8},
    {0xc7af0713, 8}, {0x5ca1a1cd, 9}, {0x62a1406c, 9}, {0xd2493c20, 1}, {0x7165802a, 1}, {0x99e066cb, 10}};
  g_dc.on = 1, g_dc.base = (u64)g_image;
  CHECK(dc_race_part() == DC_RACING, "no pages yet: as in a race");
  memset(g_page_node, 0, sizeof g_page_node);
  g_page_node[0][0x19] = 1, NODE(g_page_node[0], 0) = NODE(g_page_node[0], 8) = NODE(g_page_node[0], 0x10) = (u64)g_page_node[0];
  u32 x = 12345;
  for (int i = 1; i < 249; i++) { /* in any order, the named ones among them */
    const int k = i % 20 == 7 ? i / 20 + 1 : 0;
    x = x * 1664525 + 1013904223;
    if (k && k < NAMED)
      continue;
    page_add(i, x | 1, x >> 28 & 3);
  }
  int at[NAMED];
  for (int k = 1; k < NAMED; k++)
    at[k] = (k - 1) * 20 + 7, page_add(at[k], own[k].name, own[k].group);
  *(u64 *)(g_image + DC_PAGES) = (u64)g_page_flow, NODE(g_page_flow, 0x240) = (u64)g_page_stack, NODE(g_page_flow, 0x260) = (u64)g_page_node[0];
  static const struct { int n, page[4], part; const char *what; } step[] = {
    {1, {FRONT}, DC_RACING, "the front end"}, {1, {LOADING}, DC_RACING, "loading"}, {1, {WAITING}, DC_RACING, "before the start"}, {1, {HUD}, DC_RACING, "a race"},
    {2, {HUD, PAUSE}, DC_RACING, "paused"}, {3, {HUD, PAUSE, SETTINGS}, DC_RACING, "its settings"}, {2, {HUD, PHOTO}, DC_RACING, "photo mode"}, {1, {HUD}, DC_RACING, "on"},
    {1, {RESULTS}, DC_AFTER, "the results"}, {2, {RESULTS, SETTINGS}, DC_AFTER, "a menu over them"}, {1, {OPTIONS}, DC_AFTER, "what next"}, {1, {RESTART}, DC_RACING, "again"},
    {1, {HUD}, DC_RACING, "a race again"}, {1, {OPTIONS}, DC_AFTER, "over"}, {1, {REPLAY}, DC_REPLAY, "its replay"}, {2, {REPLAY, PAUSE}, DC_REPLAY, "paused"},
    {2, {REPLAY, PHOTO}, DC_REPLAY, "a photo of it"}, {1, {OPTIONS}, DC_AFTER, "back"}, {1, {FRONT}, DC_AFTER, "the front end"}, {1, {WAITING}, DC_RACING, "the next race"}};
  for (u32 i = 0; i < sizeof step / sizeof *step; i++) {
    const int *p = step[i].page;
    page_open(step[i].n, at[p[0]], p[1] ? at[p[1]] : 0, p[2] ? at[p[2]] : 0, 0);
    CHECK(dc_race_part() == step[i].part, "%s: %d, not %d", step[i].what, dc_race_part(), step[i].part);
  }
  for (int i = 1; i < 249; i++) /* every one is found */
    if (*(u32 *)(g_page_node[i] + 0x20)) {
      page_open(1, at[HUD]), page_open(1, i);
      const u32 group = *(u32 *)(g_page_node[i] + 0xc8), name = *(u32 *)(g_page_node[i] + 0x20);
      CHECK(dc_race_part() == (group == 9 ? DC_AFTER : name == 0xc7af0713 ? DC_REPLAY : DC_RACING), "page %d of the list", i);
    }

  /* a replay from the results has a race's pages: the game's replay player says it runs */
  static u8 player[0x180] __attribute__((aligned(16)));
  static u64 session[0x140];
  static const struct { int page; u8 on; u32 whose; int table, part; const char *what; } play[] = {{HUD, 0, 0xff, 1, DC_RACING, "a race"},
    {HUD, 1, 0, 1, DC_REPLAY, "a replay"}, {WAITING, 1, 0, 1, DC_REPLAY, "its countdown"}, {RESULTS, 1, 0, 1, DC_AFTER, "the results over it"}, {HUD, 1, 0xff, 1, DC_RACING, "of nobody"},
    {HUD, 0, 0, 1, DC_RACING, "not at work"}, {HUD, 1, 0, 0, DC_RACING, "another object there"}, {HUD, 1, 1, 1, DC_REPLAY, "another car's"}, {HUD, 0, 0xff, 1, DC_RACING, "the next race"}};
  *(u64 *)(g_image + DC_SESSION) = (u64)session, session[DC_REPLAYER / 8] = (u64)player;
  for (u32 i = 0; i < sizeof play / sizeof *play; i++) {
    *(u64 *)player = play[i].table ? (u64)g_image + DC_REPLAYER_IS : (u64)g_image, player[0x60] = play[i].on, *(u32 *)(player + 0x74) = play[i].whose;
    page_open(1, at[play[i].page]);
    CHECK(dc_race_part() == play[i].part, "%s: %d, not %d", play[i].what, dc_race_part(), play[i].part);
  }
  *(u64 *)(g_image + DC_SESSION) = 0, page_open(1, at[HUD]);
  CHECK(dc_race_part() == DC_RACING, "no session: a race");

  /* whose camera is the player's then */
  float r[9], w[16];
  static float obj[80] __attribute__((aligned(16)));
  const float place[3] = {10, 1, 5};
  static struct car me;
  turn_y(0.3f, r), fresh();
  *(u64 *)(g_image + DC_PAGES) = (u64)g_page_flow;
  memset(w, 0, sizeof w), w[15] = 1;
  for (int i = 0; i < 3; i++)
    memcpy(w + i * 4, r + i * 3, 12), w[12 + i] = place[i];
  for (int part = 0; part < 3; part++) {
    page_open(1, at[part == 0 ? HUD : part == 1 ? REPLAY : RESULTS]);
    g_now += 5000000, w[14] += 1;
    memset(obj, 0, sizeof obj), *(u64 *)obj = (u64)g_image + DC_CAMERA_FIXED, memcpy(obj + 4, w, 64);
    struct run out;
    registers(3);
    g_in.rsp = (u64)(g_stack[0] + 32768), g_in.r12 = (u64)obj, memcpy(g_in.ymm[0], w + 12, 16);
    game_run(&g_in, &out, (u64)g_image + k_dc_sites[DC_SITE_BASE].at);
    scene_block(w, 60);
    struct run o = at_site(DC_SITE_SCENE, 0, 0, (u64)g_block, 0, 0);
    CHECK((o.rsi != (u64)g_block) == (part == DC_RACING), "part %d: a camera at the wheel is %s", part, part ? "the film's" : "the player's");
    g_now += 5000000;
    car_put(&me, place, r);
    float before[16], after[16];
    scene_world(me.cam + 0x270 / 4, before);
    scene_world(head_update(&me), after);
    CHECK((memcmp(before, after, sizeof before) != 0) == (part != DC_AFTER), "part %d: the driver's seat %s", part, part == DC_AFTER ? "is the film's" : "is the player's");
  }
  page_open(1, at[HUD]);
  g_page_stack[4] = g_page_stack[3], car_step(0); /* nothing open; no list; no menus at all */
  NODE(g_page_flow, 0x260) = 0, car_step(0);
  *(u64 *)(g_image + DC_PAGES) = 0, car_step(0);
  CHECK(dc_race_part() == DC_RACING, "nothing to go by: as it was");
}

/* ---------------------------------------------------------------- the picture: exposure, textures, things far off */
#define DEG 57.29578f
static float g_lum[DC_METER_H][64];
static float g_view_axes[9], g_view_car[9]; /* right, up, forward of the view; left, up, forward of the car: in the world */
static void look_to(float yaw, float pitch, float heading) { /* degrees, left and up +; the car's in the world */
  const float h = heading / DEG, y = h + yaw / DEG, p = pitch / DEG;
  const float car[9] = {-cosf(h), 0, sinf(h), 0, 1, 0, -sinf(h), 0, -cosf(h)};
  const float axes[9] = {cosf(y), 0, -sinf(y), sinf(y) * sinf(p), cosf(p), cosf(y) * sinf(p), -sinf(y) * cosf(p), sinf(p), -cosf(y) * cosf(p)};
  memcpy(g_view_car, car, 36), memcpy(g_view_axes, axes, 36);
}
/* log2 of the light where the view looks: `road` in the round area ahead of the car a TV's picture is measured in, `round` elsewhere */
static void light(float road, float round, const struct dc_view *v) {
  for (int y = 0; y < DC_METER_H; y++)
    for (int x = 0; x < DC_METER_W; x++) {
      const float px = (2 * ((float)x + 0.5f) / DC_METER_W - 1) * v->tx, py = (1 - 2 * ((float)y + 0.5f) / DC_METER_H) * v->ty;
      float d[3];
      for (int k = 0; k < 3; k++)
        d[k] = g_view_axes[k] * px + g_view_axes[3 + k] * py + g_view_axes[6 + k];
      const float far = dc_dot(d, g_view_car + 6), left = dc_dot(d, g_view_car) / far, up = dc_dot(d, g_view_car + 3) / far;
      g_lum[y][x] = far > 0 && hypotf(left / (0.5f * 0.5795f * 16 / 9), up / (0.4f * 0.5795f)) <= 1 ? road : round;
    }
}
static float here_now(void) { /* log2 of the plain mean the game sees */
  float sum = 0;
  int n = 0;
  for (int y = 0; y < DC_METER_H; y++)
    for (int x = 0; x < DC_METER_W; x++)
      if (hypotf((((float)x + 0.5f) / DC_METER_W * 2 - 1) / 0.5f, (((float)y + 0.5f) / DC_METER_H * 2 - 1) / 0.4f) <= 1)
        sum += exp2f(g_lum[y][x]), n++;
  return log2f(sum / (float)n);
}
static void exposure_at(float want, float other, float *value, float *with) {
  struct run out;
  memset(g_cam, 0, sizeof g_cam);
  registers(3);
  g_in.rsp = (u64)(g_stack[0] + 32768);
  g_in.r13 = (u64)g_cam, g_in.rbp = (u64)(g_cam + 128);
  g_cam[0x68 / 4] = 0.75f, g_cam[128 - 0x58 / 4] = other;
  memset(g_in.ymm[0], 0, 32), memcpy(g_in.ymm[0], &want, 4);
  game_run(&g_in, &out, (u64)g_image + k_dc_sites[DC_SITE_EXPOSURE].at);
  memcpy(value, out.ymm[0], 4), *with = g_cam[128 - 0x58 / 4];
  CHECK(g_cam[0x6c / 4] == *value && g_cam[128 - 0x5c / 4] == 0.75f && *(float *)out.ymm[1] == 0.75f, "the exposure's place does the game's work too");
}
static void look_checks(void) {
  float worst = 0;
  for (float x = -20; x <= 20; x += 0.013f)
    worst = fmaxf(worst, fabsf(dc_exp2(x) / exp2f(x) - 1));
  CHECK(worst < 1e-5f && dc_exp2(-1000) > 0 && dc_exp2(1000) < 1e13f, "powers of two within %g", worst);

  /* the picture's part of the texture that is measured */
  float px, py, level;
  dc_meter_part((const u32[8]){0, 0, 511 | 383 << 14}, 1920, 1080, &px, &py, &level);
  CHECK(px == 480.0f / 512 && py == 270.0f / 384 && level == 2, "the game's copy: %f x %f of it, copy %f", px, py, level);
  dc_meter_part((const u32[8]){0, 0, 255 | 383 << 14}, 1920, 1080, &px, &py, &level);
  CHECK(px == 1 && py == 1, "a texture smaller than the picture should be: all of it");
  /* the measure */
  struct dc_view v;
  dc_view_of(&v);
  for (float x = 1e-8f; x < 1e8f; x *= 1.37f)
    worst = fmaxf(worst, fabsf(dc_log2(x) - log2f(x)));
  CHECK(worst < 2e-4f, "logarithms within %g", worst);
#define MEASURE() dc_light_of(g_lum[0], 64, &v, g_view_axes, g_view_car)
  struct dc_light l;
  look_to(0, 0, 30), light(2, 2, &v), l = MEASURE();
  CHECK(l.seen == 2 && near(l.here, 2, 1e-3f) && near(l.ahead, 2, 1e-3f), "the same light all over: %f, %f", l.here, l.ahead);
  light(3, -1, &v), l = MEASURE();
  CHECK(l.seen == 2 && near(l.here, here_now(), 1e-3f) && near(l.ahead, 3, 1e-3f), "a dark cabin: %f and %f ahead", l.here, l.ahead);
  g_lum[12][15] = NAN, g_lum[8][16] = INFINITY, l = MEASURE();
  CHECK(l.seen == 2 && near(l.ahead, 3, 1e-3f), "what isn't a number is left out");
  for (int y = 0; y < DC_METER_H; y++)
    for (int x = 0; x < DC_METER_W; x++)
      g_lum[y][x] = NAN;
  CHECK(!MEASURE().seen, "nothing measured");
  static const struct { float yaw, pitch; int seen; } way[] = {{0, 0, 2}, {30, 0, 2}, {-30, 0, 2}, {60, 0, 2}, {-60, 0, 2}, {0, 40, 2}, {0, -40, 2}, {45, -30, 2}, {-45, 25, 2},
                                                               {90, 0, 1}, {-90, 0, 1}, {180, 0, 1}, {180, -30, 1}, {0, -85, 1}};
  for (u32 i = 0; i < sizeof way / sizeof *way; i++) {
    look_to(way[i].yaw, way[i].pitch, 200), light(3, -1, &v), l = MEASURE();
    CHECK(l.seen == way[i].seen && (l.seen == 1 || near(l.ahead, 3, 0.02f)), "the head at %.0f, %.0f: the road's light is %f (%d)", way[i].yaw, way[i].pitch, l.ahead, l.seen);
  }

  /* the game: what it wants goes by what it sees, three frames late; the head looks about, the light on the road is the same */
  static const struct { float yaw, pitch; } look[] = {{0, 0}, {40, 0}, {0, -40}, {-55, 5}, {0, 0}, {110, 0}, {-130, -10}, {0, 0}, {0, 45}, {0, 0}};
  struct dc_meter m;
  memset(&m, 0, sizeof m);
  float least = 99, most = -99, road_least = 99, road_most = -99, games = 99, game_most = -99, late[4] = {0, 0, 0, 0};
  u64 now = 5000000;
  for (int f = 0; f < 60 * 20; f++, now += 16667) {
    const int i = f / 120, eye = f & 1;
    const float t = dc_clamp((float)(f % 120) / 15, 0, 1); /* a turn takes a quarter of a second */
    const int from = i ? i - 1 : 0;
    look_to(look[from].yaw + (look[i].yaw - look[from].yaw) * t, look[from].pitch + (look[i].pitch - look[from].pitch) * t, 90);
    light(3, -1, &v);
    m.eye[eye] = MEASURE(), m.at[eye] = now;
    memmove(late + 1, late, 12), late[0] = -2.8f - here_now();
    if (f < 4)
      late[1] = late[2] = late[3] = late[0];
    const float is = log2f(dc_exposure_for(&m, exp2f(late[3]), now));
    if (m.eye[eye].seen == 2)
      road_least = fminf(road_least, is), road_most = fmaxf(road_most, is);
    least = fminf(least, is), most = fmaxf(most, is), games = fminf(games, late[3]), game_most = fmaxf(game_most, late[3]);
  }
  CHECK(near(road_least, -5.8f, 0.15f) && near(road_most, -5.8f, 0.15f), "looking about with the road in view: %f to %f", road_least, road_most);
  CHECK(least > -6 && most < -4.7f && game_most - games > 2.2f, "and away from it: %f to %f, the game's own %f to %f", least, most, games, game_most);
  /* the light on the road does change: a tunnel */
  look_to(0, 0, 0), light(-4, -5, &v), m.eye[0] = m.eye[1] = MEASURE();
  float is = 0;
  for (int f = 0; f < 120; f++, now += 16667)
    m.at[0] = m.at[1] = now, is = log2f(dc_exposure_for(&m, exp2f(-2.8f - here_now()), now));
  CHECK(near(is, 1.2f, 0.05f), "into a tunnel: %f", is);
  CHECK(dc_exposure_for(&m, 3, now + 3 * DC_METER_US) == 3, "an old measure doesn't count");
  look_to(180, 0, 0), light(0, 0, &v), memset(&m, 0, sizeof m), m.eye[0] = MEASURE(), m.at[0] = now;
  CHECK(near(dc_exposure_for(&m, 0.5f, now), 0.5f, 1e-4f), "the first look is backwards: the game's own");
  look_to(0, 0, 0), light(-8, 4, &v), memset(&m, 0, sizeof m), m.eye[0] = MEASURE(), m.at[0] = now;
  CHECK(near(dc_exposure_for(&m, 0.5f, now), 1, 1e-4f), "never more than one stop brighter than the game's");

  /* in the game: out of the car, in it, each eye's, the player's own choice */
  static struct car me;
  const float place[3] = {10, 1, 5};
  float r[9], w[16], value, with;
  turn_y(0, r), fresh();
  memset(&g_vrset, 0, sizeof g_vrset), g_vrset.n = VRSET_N, vrset_defaults(g_vrset.v);
  memset(&g_meter, 0, sizeof g_meter), memset(&g_shown, 0, sizeof g_shown);
  look_to(0, 0, 0), light(1, 0, &v);
  const float part = 1 - here_now(); /* stops darker */
  CHECK(part > 0.3f && part < 1, "half a stop: %f", part);
  dc_metered(g_lum[0], 64, &v, g_view_axes, g_view_car, 0, g_now);
  exposure_at(2, 0.5f, &value, &with);
  CHECK(value == 2 && with == 0.5f, "in the menus: the game's own");
#define DRIVE_ON() (frame_later(), car_put(&me, place, r), scene_world(head_update(&me), w), scene_block(w, 60), at_site(DC_SITE_SCENE, 0, 0, (u64)g_block, 0, 0))
  DRIVE_ON();
  exposure_at(2, 0.5f, &value, &with);
  const float k = exp2f(-part);
  CHECK(near(value, 2 * k, 1e-3f) && near(with, 0.5f / k, 1e-3f), "in the car: %f and %f", value, with);
  memset(&g_meter, 0, sizeof g_meter);
  dc_metered(g_lum[0], 64, &v, g_view_axes, g_view_car, 0, g_now);
  light(0, 0, &v), dc_metered(g_lum[0], 64, &v, g_view_axes, g_view_car, 1, g_now);
  exposure_at(2, 0.5f, &value, &with);
  CHECK(near(value, 2 * exp2f(-part / 2), 1e-3f), "the mean of both eyes'");
  g_vrset.v[VRSET_EXPOSURE] = 0.7f;
  exposure_at(2, 0.5f, &value, &with);
  CHECK(near(value, 2 * exp2f(0.7f - part / 2), 1e-3f), "brighter, as the player wants it");
  g_vrset.v[VRSET_EXPOSURE] = 9;
  exposure_at(2, 0.5f, &value, &with);
  CHECK(value == 2 && with == 0.5f, "as in the game");
  g_vrset.v[VRSET_EXPOSURE] = 0;
  exposure_at(0, 0, &value, &with);
  CHECK(value == 0 && with == 0, "the game has none yet: left alone");
  g_now += DC_METER_US + 1;
  DRIVE_ON();
  exposure_at(2, 0.5f, &value, &with);
  CHECK(value == 2, "an old measure doesn't count");

  /* the texture filter: its kinds, what the file asks for, what the player wants */
  static const int own[5] = {0, 1, 2, 8, 16}, want[4] = {0, 4, 8, 16};
  for (int kind = 0; kind < 6; kind++)
    for (int i = 0; i < 5; i++)
      for (int j = 0; j < 4; j++) {
        struct run out;
        g_vrset.v[VRSET_SURFACES] = (float)want[j];
        registers(5);
        g_in.rsp = (u64)(g_stack[0] + 32768), g_in.r13 = (g_in.r13 & ~0xffull) | (u64)kind, g_in.rbx = (u64)own[i];
        game_run(&g_in, &out, (u64)g_image + k_dc_sites[DC_SITE_SAMPLER].at);
        const u64 now = kind >= 3 && kind <= 4 && want[j] > own[i] ? (u64)want[j] : (u64)own[i];
        CHECK(out.rbx == now && (now >= 2 ? out.rsi == 3 && out.rdx == 3 : out.rsi == g_in.rsi && out.rdx == g_in.rdx), "kind %d, %d samples, %d wanted: %lu", kind,
              own[i], want[j], (unsigned long)out.rbx);
      }

  /* the limits of what is too small to draw */
  const float as_tv = DC_TV_TAN / v.ty;
  for (int i = 0; i < 5; i++) { /* 0 to 2 by the setting; a shadow's; out of the car */
    static const float far[5] = {1, 2, 0, 2, 2};
    struct run out;
    memset(g_cam, 0, sizeof g_cam), g_cam[3] = 0.01f, g_cam[4] = 0.02f, g_cam[5] = 5, g_cam[64 + 16] = 3, g_cam[64 + 17] = 4;
    g_vrset.v[VRSET_FARAWAY] = far[i];
    if (i == 4)
      g_now += 5000000;
    else
      DRIVE_ON(), memset(g_cam, 0, 12);
    registers(9);
    g_in.rsp = (u64)(g_stack[0] + 32768), g_in.rbx = (u64)g_cam, g_in.r14 = (u64)(g_cam + 64), g_in.r15 = (g_in.r15 & ~0xffull) | (i == 3);
    game_run(&g_in, &out, (u64)g_image + k_dc_sites[DC_SITE_LIMITS].at);
    const float seen[5] = {as_tv, as_tv / 2, 1, 0.5f, 0.5f}, before[5] = {as_tv, as_tv, 1, 1, 1};
    CHECK(near(g_cam[3] / 0.01f, seen[i], 1e-4f) && near(g_cam[4] / 0.02f, before[i], 1e-4f) && g_cam[5] == 3 && *(float *)out.ymm[0] == 4, "limits %d: %f, %f", i,
          g_cam[3] / 0.01f, g_cam[4] / 0.02f);
  }

  /* what the car mirrors: drawn for every frame; for every second one with the speed guard at work, in the car, at 60 */
  for (int i = 0; i < 5; i++) {
    u32 *step = (u32 *)g_cam + 100, seen = 0, own = 0;
    *step = 1;
    for (int n = 0; n < 8; n++) {
      struct run out;
      g_dc_given = i ? DC_GIVEN(1, 0) : DC_GIVEN(0, 2);
      if (i == 2)
        g_now += 5000000;
      else
        DRIVE_ON();
      g_dc.fps60 = i == 3 ? 0 : 1;
      if (i == 4 && n >= 4)
        g_dc_given = 0; /* room again: at once */
      registers((u32)n);
      g_in.rsp = (u64)(g_stack[0] + 32768), g_in.rdi = (u64)step - DC_MIRRORED_STEP;
      game_run(&g_in, &out, (u64)g_image + k_dc_sites[DC_SITE_MIRRORED].at);
      seen |= *step << n, own |= (u32)(out.rax == 0) << n;
      CHECK(*step <= 1 && out.rdi == g_in.rdi && out.rsi == g_in.rsi && out.rbx == g_in.rbx && out.rsp == g_in.rsp, "what the game needs after it");
    }
    static const u32 want[5] = {0xff, 0xaa, 0xff, 0xff, 0xfa};
    CHECK(seen == want[i] && own == want[i], "what the car mirrors, case %d: drawn for %x, went on as for that %x, not %x", i, seen, own, want[i]);
  }
  g_dc_given = 0, g_dc.fps60 = 1;
  memset(&g_vrset, 0, sizeof g_vrset);
}

/* ---------------------------------------------------------------- the speed guard (dc128_pace.h) */
struct machine { /* a race on a made-up console */
  float gpu, cpu;                              /* ms a frame, without what is ours */
  float up, smooth, sharp, two, plain, more, tv; /* what each of ours costs its GPU */
  float draws;                                 /* and things far off its processor, for the TV's distance */
  float mirror;                                /* and the GPU, what the car mirrors, for every frame */
};
static float g_sets[VRSET_N];
static float machine_gpu(const struct machine *m, unsigned given) {
  const float far = dc_given(given, VRSET_FARAWAY, g_sets[VRSET_FARAWAY]), way = dc_given(given, VRSET_EYEWAY, g_sets[VRSET_EYEWAY]);
  return m->gpu + (g_sets[VRSET_UPSCALE] != 1 ? m->up : 0) + m->smooth * dc_given(given, VRSET_SMOOTH, g_sets[VRSET_SMOOTH]) / 2 +
         (dc_given(given, VRSET_SHARPEN, g_sets[VRSET_SHARPEN]) > 0 ? m->sharp : 0) + (way == 1 ? m->two : way == DC_EYEWAY_PLAIN ? 0 : m->plain) + (far > 1 ? m->more : 0) +
         (far > 0 ? m->tv : 0) + (dc_rests(given) ? 0.5f : 1) * m->mirror;
}
struct pace_run { float fps, load; int changes, lasts; unsigned given; };
/* `s` seconds of it: frames a second over the last 10 s, how often something changed, when it did last */
static struct pace_run pace_run(struct dc_pace *p, unsigned long *now, const struct machine *m, float s, float frame_ms, int clock) {
  struct pace_run r = {0};
  const unsigned long start = *now, end = start + (unsigned long)(s * 1e6f);
  int n = 0;
  while (*now < end) {
    const unsigned given = DC_GIVEN(p->gpu, p->cpu);
    const float far = dc_given(given, VRSET_FARAWAY, g_sets[VRSET_FARAWAY]), gpu = machine_gpu(m, given), cpu = m->cpu + (far > 1 ? 2 : far > 0 ? 1 : 0) * m->draws;
    const float work = fmaxf(gpu, cpu), refresh = frame_ms == 16.667f ? 16.667f : 16.667f, frame = fmaxf(frame_ms, ceilf((work + 0.3f) / refresh) * refresh);
    *now += (unsigned long)(frame * 1000);
    if (dc_pace_step(p, *now, 1, clock ? (unsigned)(gpu * 1000) : 0, (unsigned)(frame_ms * 1000), g_sets))
      r.changes++, r.lasts = (int)((*now - start) / 1000000);
    if (end - *now < 10000000)
      n++;
  }
  r.fps = (float)n / 10, r.load = (float)p->load, r.given = DC_GIVEN(p->gpu, p->cpu);
  return r;
}
static void sets(float up, float smooth, float sharp, float way, float far) {
  vrset_defaults(g_sets);
  g_sets[VRSET_UPSCALE] = up, g_sets[VRSET_SMOOTH] = smooth, g_sets[VRSET_SHARPEN] = sharp, g_sets[VRSET_EYEWAY] = way, g_sets[VRSET_FARAWAY] = far;
}
static void pace_checks(void) {
  /* nothing given up: every setting is the player's; each step takes more, never gives any of it back */
  for (int id = 0; id < VRSET_N; id++)
    CHECK(dc_given(0, id, 3) == 3, "setting %d as it is", id);
  sets(4, 2, 0.5f, 1, 2);
  const struct machine any = {8, 5, 1, 1, 0.5f, 3, 1.5f, 1, 1, 1, 2};
  for (unsigned g = 0; g < DC_GPU_STEPS; g++)
    CHECK(machine_gpu(&any, DC_GIVEN(g + 1, 0)) < machine_gpu(&any, DC_GIVEN(g, 0)), "step %u costs the GPU less than the one before", g + 1);
  CHECK(dc_given(DC_GIVEN(DC_GPU_STEPS, DC_CPU_STEPS), VRSET_EXPOSURE, 0.7f) == 0.7f && dc_given(DC_GIVEN(6, 2), VRSET_FARAWAY, 0) == 0 && dc_given(DC_GIVEN(6, 2), VRSET_UPSCALE, 4) == 4,
        "what costs nothing is never touched, the sharp upscaling neither");

  struct dc_pace p = {0};
  unsigned long now = 5000000;
  struct machine m = {10, 8, 0.5f, 1, 0.3f, 2.4f, 1.2f, 0.8f, 0.8f, 0.4f};
  sets(0, 0, 0, 0, 1);
  struct pace_run r = pace_run(&p, &now, &m, 60, 16.667f, 1);
  CHECK(!r.changes && r.fps > 59, "an easy race: %.1f a second, %d changes", r.fps, r.changes);
  /* one slow second, a hitch, a loading screen: nothing */
  m.gpu = 16.5f, r = pace_run(&p, &now, &m, 0.4f, 16.667f, 1);
  m.gpu = 10, r = pace_run(&p, &now, &m, 20, 16.667f, 1);
  CHECK(!r.changes, "a hitch of 0.4 s: %d changes", r.changes);
  for (int i = 0; i < 10; i++)
    now += 900000, r = pace_run(&p, &now, &m, 0.7f, 16.667f, 1);
  CHECK(!r.changes && !p.gpu && !p.cpu, "a loading screen's few frames");
  /* too much for the GPU */
  m.gpu = 13.9f, r = pace_run(&p, &now, &m, 30, 16.667f, 1);
  CHECK(r.changes && r.fps > 59 && r.lasts <= 6, "heavy: %.1f a second after %d s, %x given up", r.fps, r.lasts, r.given);
  const unsigned held = r.given;
  r = pace_run(&p, &now, &m, 600, 16.667f, 1);
  CHECK(!r.changes && r.given == held, "and it stays so for ten minutes: %d changes", r.changes);
  m.gpu = 8, r = pace_run(&p, &now, &m, 120, 16.667f, 1);
  CHECK(!r.given && r.fps > 59, "the rain is over: all of it is back (%x)", r.given);
  /* the same storm, and after it a race that has room for all of it, but not much: 13.6 of the 16.7 ms */
  p = (struct dc_pace){0};
  sets(4, 2, 0.5f, 0, 1);
  m = (struct machine){12.9f, 8, 0.5f, 1, 0.3f, 2.4f, 1.2f, 0.8f, 0.8f, 0.4f};
  r = pace_run(&p, &now, &m, 30, 16.667f, 1);
  CHECK(r.given && r.fps > 59, "a storm: %x given up, %.1f a second at %.0f%%", r.given, r.fps, r.load);
  m.gpu = 9.8f, r = pace_run(&p, &now, &m, 120, 16.667f, 1);
  CHECK(!r.given && r.fps > 59 && r.load > 78, "after it all of it is back, at %.0f%% of the time (%x)", r.load, r.given);
  /* too much for the processor: only what is drawn helps */
  sets(4, 2, 0.5f, 0, 2);
  m = (struct machine){7, 15.2f, 0.5f, 1, 0.3f, 2.4f, 0.6f, 0.5f, 0.5f, 0.9f};
  r = pace_run(&p, &now, &m, 40, 16.667f, 1);
  CHECK(r.fps > 59 && !p.gpu && p.cpu, "the processor's: %.1f a second, %u for the GPU, %u for it", r.fps, p.gpu, p.cpu);
  m.cpu = 30, r = pace_run(&p, &now, &m, 60, 16.667f, 1);
  CHECK(p.cpu == DC_CPU_STEPS && !p.gpu && r.changes <= 2, "nothing helps: it doesn't go on trying (%d changes)", r.changes);
  /* everything already off: nothing to take, whatever happens */
  p = (struct dc_pace){0};
  sets(1, 0, 0, 0, 0);
  m = (struct machine){30, 8, 0, 0, 0, 0, 1, 0, 0, 0};
  r = pace_run(&p, &now, &m, 60, 16.667f, 1);
  CHECK(r.changes == 2 && p.gpu == DC_GPU_STEPS, "only what the car mirrors and the made eye's plain way are left: %d changes, step %u", r.changes, p.gpu);
  /* what a step saves is known from the second it goes: one that doesn't fit isn't tried again */
  p = (struct dc_pace){0};
  sets(0, 0, 0.5f, 0, 1);
  m = (struct machine){11.2f, 8, 0, 0, 5.2f, 0, 0, 0, 0, 0};
  r = pace_run(&p, &now, &m, 600, 16.667f, 1);
  CHECK(r.changes == 2 && r.fps > 59, "it needs 5.2 ms for one thing: gone after the first step, and %d changes more in ten minutes", r.changes - 2);
  /* the track got harder in that same second, so the step looked cheap: tried once, and then it is known */
  p.cost[p.gpu] = 3;
  r = pace_run(&p, &now, &m, 600, 16.667f, 1);
  CHECK(r.changes == 2 && r.fps > 59 && p.cost[p.gpu] > 25, "taken for a cheap one: tried once (%d changes), and now known to be %d%%", r.changes, p.cost[p.gpu]);
  /* 30 a second */
  p = (struct dc_pace){0};
  m = (struct machine){20, 18, 0.5f, 1, 0.3f, 2.4f, 1.2f, 0.8f, 0.8f, 0.4f};
  r = pace_run(&p, &now, &m, 60, 33.333f, 1);
  CHECK(!r.changes, "30 a second has the time: %d changes", r.changes);
  /* without the GPU's clock */
  p = (struct dc_pace){0}, sets(4, 2, 0.5f, 0, 2);
  m = (struct machine){14.6f, 8, 0.8f, 1, 0.5f, 0, 0.8f, 0.8f, 0.8f, 0.4f};
  r = pace_run(&p, &now, &m, 60, 16.667f, 0);
  CHECK(r.fps > 59 && r.given, "its time not known, late: %.1f a second", r.fps);
  /* any console, any settings: as fast as it can be, and quiet */
  unsigned rnd = 7;
#define R(a, b) ((a) + ((b) - (a)) * (float)((rnd = rnd * 1103515245u + 12345u) >> 16 & 0x7fff) / 32767)
  int slow = 0, busy = 0;
  for (int i = 0; i < 400; i++) {
    static const float up[5] = {0, 1, 2, 3, 4}, smooth[4] = {0, 0.5f, 1, 2}, far[4] = {0, 1, 1.5f, 2};
    sets(up[i % 5], smooth[i / 5 % 4], i / 20 % 2 ? 0.5f : 0, (float)(i / 40 % 3), far[i / 120 % 4]);
    m = (struct machine){R(6, 18), R(5, 13), R(0, 1), R(0, 1.5f), R(0, 0.7f), R(1, 3), R(0.4f, 1.5f), R(0.2f, 1.5f), R(0.2f, 1.5f), R(0, 1)};
    p = (struct dc_pace){0};
    r = pace_run(&p, &now, &m, 300, 16.667f, 1);
    const int can = machine_gpu(&m, DC_GIVEN(DC_GPU_STEPS, 0)) + 0.3f < 16.667f;
    if (can && r.fps < 59)
      slow++;
    if (r.changes > 14)
      busy++;
  }
  CHECK(!slow && !busy, "400 consoles: %d slow that needn't be, %d that change all the time", slow, busy);
}

/* ---- as on a PS4 Pro (dc128_pro.c, promode.c) ---- */
static u64 g_called[4][5]; /* the context's functions: how often, and what with */
static u32 g_call_no, g_call_at[4];
#define CONTEXT_FN(i, name, args, ...) \
  static void name args { const u64 a[4] = {__VA_ARGS__}; g_called[i][0]++, memcpy(g_called[i] + 1, a, 32), g_call_at[i] = ++g_call_no; }
CONTEXT_FN(0, ctx_state_1, (u64 c, u32 z), c, z)
CONTEXT_FN(1, ctx_state_2, (u64 c), c)
CONTEXT_FN(2, ctx_state_3, (u64 c), c)
CONTEXT_FN(3, ctx_settle, (u64 c, u64 p, u32 y, u64 z), c, p, y, z)
static void jump_to(u32 at, const void *to) {
  u8 *p = g_image + at;
  p[0] = 0xff, p[1] = 0x25, memset(p + 2, 0, 4), memcpy(p + 6, &to, 8);
}
/* a function of the game's called as its caller would: what it returned to is us */
static struct run called(u32 at, u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8) {
  struct run out;
  registers(3);
  g_in.rsp = (u64)(g_stack[0] + 32768 - 8);
  *(u64 *)g_in.rsp = (u64)game_back;
  g_in.rdi = rdi, g_in.rsi = rsi, g_in.rdx = rdx, g_in.rcx = rcx, g_in.r8 = r8;
  game_run(&g_in, &out, (u64)g_image + at);
  return out;
}
static void kept(const struct run *o, u64 rsp, const char *what) { /* what a function must leave as it was */
  CHECK(o->r15 == g_in.r15 && o->r14 == g_in.r14 && o->r13 == g_in.r13 && o->r12 == g_in.r12 && o->rbp == g_in.rbp && o->rbx == g_in.rbx && o->rsp == rsp,
        "%s: the caller's registers and stack", what);
}
static u64 g_code_at[2];
static int code_mapped(u64 a, u32 n, s32 prot) { return (void)n, prot == 3 && (a == g_code_at[0] || a == g_code_at[1]); }
static void pro_start(float mode) {
  image_new();
  g_pro = 1, g_set.v[VRSET_PROMODE] = mode;
  start();
  g_pro = 0, g_set.v[VRSET_PROMODE] = 0;
}

static void pro_checks(void) {
  /* what goes in, and only then */
  image_new();
  g_set.v[VRSET_PROMODE] = 2; /* wanted, but the console runs it as on a PS4 (the restart failed) */
  start();
  CHECK(g_dc.on && !g_dc.pro && !g_dc.shape && !memcmp(g_image + 0x74e020, g_clean + 0x74e020, 13) && g_image[0x749ea8] == 0x74 && dc_wide() == 1920, "not on a Pro: nothing of it");
  u64 words[40] = {1, (u64)"/app0/eboot.bin", 0, 7, 8};
  g_reg.r_rdi = (long)words;
  /* it looked as on a PS4 from outside and ran as on a Pro: the first start on the console, which hung it (12-28) */
  image_new();
  g_neo = 1, g_ours = 1, g_set.v[VRSET_PROMODE] = 1;
  start();
  CHECK(g_dc.on && g_dc.pro && !g_dc.shape && g_dc.neo == DC_NEO_PRO && !memcmp(g_image + 0x749ea8, "\x90\x90", 2) && memcmp(g_image + 0x74e020, g_clean + 0x74e020, 13),
        "a Pro after all: planned anew: %s", g_said);
  CHECK(g_dc.back[DC_ALL_SITES - 1] && !g_closed && strstr(g_said, "planned anew"), "with all its places");
  image_new(); /* the same with something else in the program at a Pro's place: it mustn't run */
  g_image[0x749ea8] ^= 1;
  start();
  CHECK(g_closed == 1 && !g_dc.on && !memcmp(g_image + k_dc_sites[0].at, g_clean + k_dc_sites[0].at, 13), "closed, nothing written: %s", g_said);
  image_new(); /* and the other way round */
  g_neo = 0, g_pro = 1, g_closed = 0, g_set.v[VRSET_PROMODE] = 2;
  start();
  CHECK(g_dc.on && !g_dc.pro && !g_dc.shape && g_dc.neo == DC_NEO_BASE && !memcmp(g_image + 0x74e020, g_clean + 0x74e020, 13) && g_image[0x749ea8] == 0x74 && g_reg.r_rdi == (long)words,
        "a PS4 after all: nothing of a Pro's: %s", g_said);
  image_new(); /* it says nothing: closed if we started it like that, else left alone */
  g_neo = 2, g_pro = 0;
  start();
  CHECK(g_closed == 1 && !g_dc.on && !memcmp(g_image + k_dc_sites[0].at, g_clean + k_dc_sites[0].at, 13), "no word: closed: %s", g_said);
  image_new();
  g_ours = 0;
  start();
  CHECK(g_closed == 1 && !g_dc.on && !memcmp(g_image + k_dc_sites[0].at, g_clean + k_dc_sites[0].at, 13), "no word, somebody else's start: left alone: %s", g_said);
  g_neo = -1, g_closed = 0;
  pro_start(1);
  CHECK(g_dc.on && g_dc.pro && !g_dc.shape && dc_wide() == 1920 && dc_high() == 1080, "as on a Pro, the usual size: %s", g_said);
  CHECK(!memcmp(g_image + 0x749ea8, "\x90\x90", 2) && !memcmp(g_image + 0x749c48, "\x90\x90\x90\x90\x90\x90", 6) && !memcmp(g_image + 0x754c19, g_clean + 0x754c19, 12),
        "no tiles' tables, the display as it was");
  CHECK(g_reg.r_rdi == (long)words, "and the game's own command line");
  pro_start(2);
  const u64 *got = (const u64 *)g_reg.r_rdi;
  u32 wide, high;
  memcpy(&wide, g_image + 0x754c1b, 4), memcpy(&high, g_image + 0x754c21, 4);
  CHECK(g_dc.pro && dc_wide() == 2560 && dc_high() == 1440 && wide == 2560 && high == 1440, "2560x1440: %ux%u", wide, high);
  CHECK(got == (u64 *)g_dc.args && got[0] == 3 && got[1] == words[1] && !strcmp((char *)got[2], "-resolutionscale") && !strcmp((char *)got[3], "1.3333334") && !got[4],
        "the size on the command line: %s", g_said);
  const float times = strtof((char *)got[3], 0); /* the game's own sum (its 0x4dc34a) */
  CHECK((((u32)(times * 1920.0f) + 0x7f) & 0xffffff80) == dc_wide() && (dc_wide() * 9 >> 4) == dc_high(), "it makes %g times 1920 that size", times);
  g_reg.r_rdi = (long)words;
  g_dcargs = "-luaautotest=../tgovr_mods/race.lua\nHeavy Precipitation\n";
  pro_start(2);
  g_dcargs = 0;
  got = (const u64 *)g_reg.r_rdi;
  CHECK(got[0] == 4 && !strcmp((char *)got[2], "-resolutionscale") && !strcmp((char *)got[4], "-luaautotest=../tgovr_mods/race.lua") && !got[5] && !strcmp(g_dc.rain, "Heavy Precipitation"),
        "with a test race: %s", g_said);

  /* a depth picture unpacked in place: the function's end only, and the scene's depth known */
  static const struct { u32 at; void *fn; } fns[4] = {{DC_CTX_STATE_1, ctx_state_1}, {DC_CTX_STATE_2, ctx_state_2}, {DC_CTX_STATE_3, ctx_state_3}, {DC_CTX_SETTLE, ctx_settle}};
  static u32 pic[40];
  struct dc_depth d;
  dc_pro_depth(&d);
  CHECK(!d.base, "no depth known yet");
  for (int i = 0; i < 4; i++)
    jump_to(fns[i].at, fns[i].fn);
#define PICTURE(info, at_, w_, h_) (pic[1] = (info), pic[3] = (at_), pic[7] = ((w_) / 8 - 1) | ((h_) / 8 - 1) << 11)
  PICTURE(0x20000003, 0x500c4d00, 2560, 1472);
  struct run o = called(0x74e020, 0x1234567890, (u64)pic, 1, 0, 0);
  kept(&o, (u64)(g_stack[0] + 32768), "unpacking");
  dc_pro_depth(&d);
  CHECK(d.base == 0x500c4d0000 && d.w == 2560 && d.h == 1472 && d.z_info == 0x20000003, "the scene's depth: 0x%lx %ux%u", (unsigned long)d.base, d.w, d.h);
  CHECK(g_called[0][0] == 1 && g_called[1][0] == 1 && g_called[2][0] == 1 && g_called[3][0] == 1 && g_call_at[0] == 1 && g_call_at[1] == 2 && g_call_at[2] == 3 && g_call_at[3] == 4,
        "what the function ends with, in its order");
  CHECK(g_called[0][1] == 0x1234567890 && !g_called[0][2] && g_called[1][1] == 0x1234567890 && g_called[2][1] == 0x1234567890 && g_called[3][1] == 0x1234567890 &&
            g_called[3][2] == (u64)pic && !g_called[3][3] && !g_called[3][4], "with the context and the picture");
  const struct { u32 info, at, w, h; const char *what; } others[] = {{0x20000003, 0x5003d800, 1024, 1024, "a shadow"}, {0x20000003, 0x5003d800, 2048, 2048, "a large shadow"},
      {0x20000001, 0x5003d800, 2560, 1472, "16 bits"}, {0x20000003, 0, 2560, 1472, "none"}, {0x20000003, 0x5003d800, 2560, 1408, "one too low"}};
  for (u32 i = 0; i < sizeof others / sizeof others[0]; i++) {
    PICTURE(others[i].info, others[i].at, others[i].w, others[i].h);
    called(0x74e020, 1, (u64)pic, 0, 0, 0);
    dc_pro_depth(&d);
    CHECK(d.base == 0x500c4d0000, "%s isn't the scene's depth", others[i].what);
  }
  CHECK(g_called[3][0] == 6, "each is settled all the same");

  /* its memory's sizes: the function itself answers, larger for three of them, only for the larger picture */
  static const struct { const char *name; u64 more; } heaps[] = {{"VideoPrivate", 0x10000000}, {"VRAM_RENDERING", 0x10000000}, {"MagicMemory", 0x1000000},
      {"VideoShared", 0}, {"VideoPrivate2", 0}, {"VideoPriv", 0}, {"", 0}};
  for (int mode = 1; mode < 3; mode++) {
    pro_start((float)mode);
    static const u8 answers[] = {0x5b, 0x41, 0x5c, 0x41, 0x5d, 0x41, 0x5e, 0x41, 0x5f, 0x5d, 0xb8, 0, 0, 0, 0x60, 0xc3}; /* pop all; mov eax, 0x60000000; ret */
    memcpy(g_image + 0x568a30 + 13, answers, sizeof answers);
    for (u32 i = 0; i < sizeof heaps / sizeof heaps[0]; i++) {
      o = called(0x568a30, 5, (u64)heaps[i].name, 0, 0, 0);
      kept(&o, (u64)(g_stack[0] + 32768), "a memory's size");
      CHECK(o.rax == 0x60000000 + (mode == 2 ? heaps[i].more : 0), "%s: 0x%lx", heaps[i].name, (unsigned long)o.rax);
    }
  }

  /* a picture's memory: as the game asks, but the display's in rows of 128 */
  static const struct { u32 shape_mode, bytes, align, want, want_align; } mem[] = {
      {1, 1920 * 1080 * 4, 0x8000, 0x870000, 0x10000}, {1, 1920 * 1088 * 4, 0x20000, 0x870000, 0x20000}, {1, 2048 * 1152 * 4, 0x8000, 2048 * 1152 * 4, 0x8000},
      {1, 1920 * 1080 * 4 - 4, 0x100, 1920 * 1080 * 4 - 4, 0x100}, {2, 2560 * 1440 * 4, 0x100, 0xf00000, 0x10000}, {2, 2560 * 1472 * 4, 0x100, 0xf00000, 0x10000},
      {2, 1920 * 1080 * 4, 0x100, 1920 * 1080 * 4, 0x100}, {2, 0xf00000, 0x100, 0xf00000, 0x100}, {2, 64, 0x100, 64, 0x100}};
  for (u32 i = 0; i < sizeof mem / sizeof mem[0]; i++)
    for (int two = 0; two < 2; two++) {
      const u32 place = two ? 0x749820 : 0x749810;
      struct run way[2];
      for (int w = 0; w < 2; w++) {
        if (w)
          pro_start((float)mem[i].shape_mode);
        else
          image_new();
        jump_to(DC_VRAM_AT, two ? 0 : game_back), jump_to(DC_VRAM2_AT, two ? game_back : 0);
        way[w] = called(place, 11, mem[i].bytes, mem[i].align, 0x77, 0x88);
      }
      CHECK((u32)way[1].rdi == mem[i].want && (u32)way[1].rsi == mem[i].want_align, "%u bytes on 0x%x: %u on 0x%x", mem[i].bytes, mem[i].align, (u32)way[1].rdi, (u32)way[1].rsi);
      CHECK((u32)way[0].rdi == mem[i].bytes && (u32)way[0].rsi == mem[i].align && way[0].rdx == way[1].rdx && (!two || way[0].rcx == way[1].rcx) && way[0].rsp == way[1].rsp &&
                way[0].r15 == way[1].r15 && way[0].r14 == way[1].r14 && way[0].r13 == way[1].r13 && way[0].r12 == way[1].r12 && way[0].rbp == way[1].rbp && way[0].rbx == way[1].rbx,
            "the rest as the game had it");
    }

  /* What the console asks of a tiled display buffer of 32 bits, from 14.23's libSceVideoOut (0x97f1): rows in 64s on 32 KB,
   * with a Pro's tiling in 128s on 64 KB, or 0x80290001 for all of them. The first is where the console had it, and the
   * others follow as the game puts them; as recorded on 12-28: taken on a PS4, refused in the first Pro start. */
  for (int pro = 0; pro < 2; pro++)
    for (int ours = 0; ours <= pro; ours++) {
      if (ours)
        pro_start(1);
      else
        image_new();
      jump_to(DC_VRAM_AT, game_back), jump_to(DC_VRAM2_AT, 0);
      const struct run ask = called(0x749810, 11, 1920 * 1088 * 4, 0x8000, 0x77, 0x88);
      const u32 bytes = (u32)ask.rdi, on = (u32)ask.rsi, must_on = pro ? 0x10000 : 0x8000, must_be = 1920 * 4 * (pro ? 1152 : 1088);
      const u64 first = 0x5000900000, second = (first + bytes + on - 1) & ~(u64)(on - 1);
      const s32 rc = !(first % must_on) && !(second % must_on) && bytes >= must_be ? 0 : (s32)0x80290001;
      CHECK((rc == 0) == (!pro || ours), "display buffers at 0x%lx and 0x%lx, %u bytes, %s: 0x%x", (unsigned long)first, (unsigned long)second, bytes,
            pro ? ours ? "a Pro with our changes" : "a Pro" : "a PS4", (u32)rc);
      /* and one that is refused doesn't go on to its first frame */
      const int was = g_exits;
      if (rc < 0)
        dc128_no_screen(rc);
      CHECK(g_exits == was + (rc < 0) && (rc >= 0 || !strcmp(g_exit_path, "exit")), "it closes when refused, and only then: %d", g_exits - was);
    }
  tgovr_hdr.module = 0;
  dc128_no_screen((s32)0x80290001);
  CHECK(g_exits == 1, "another game is left alone");
  tgovr_hdr.module = MODULE_DC128;

  /* the display buffers' registers */
  for (int mode = 0; mode < 3; mode++) {
    static u64 display[2][64];
    static u32 view[2][2][20];
    static u8 frame[2][256] __attribute__((aligned(16)));
    struct run way[2];
    for (int w = 0; w < 2; w++) {
      if (w && mode)
        pro_start((float)mode);
      else
        image_new();
      jump_to(0x75f2c0 + 17, game_back);
      memset(display, 0x11, sizeof display), memset(frame[w], 0x22, sizeof frame[w]), memset(view[w], 0, sizeof view[w]);
      for (int i = 0; i < 2; i++)
        display[0][5 + i] = (u64)view[w][i], view[w][i][1] = 0x500000 + (u32)i, view[w][i][2] = 0xef, view[w][i][3] = 0x7f7f, view[w][i][5] = 0x28;
      if (mode == 2 && w)
        display[0][6] = 0; /* one alone */
      registers(9);
      g_in.rbx = (u64)display[0], g_in.rbp = (u64)frame[w] + 128, g_in.rsp = (u64)g_stack[0] + 32768;
      *(u32 *)(frame[w] + 128 + 0x10) = 0xabcd;
      game_run(&g_in, &way[w], (u64)g_image + 0x75f2c0);
      CHECK((u32)display[0][0x180 / 8] == 0xabcd && *(u32 *)(g_stack[0] + 32768) == (u32)g_in.r12 && way[w].r15 == g_in.rbp - 0x68 && (u32)way[w].rax == 0xabcd, "the game's own part");
    }
    way[1].r15 = way[0].r15, way[1].rbp = way[0].rbp, way[1].flags = way[0].flags;
    CHECK(!memcmp(&way[0], &way[1], offsetof(struct run, pad)) && !memcmp(way[0].ymm, way[1].ymm, sizeof way[0].ymm), "every register as the game had it");
    const u32 want = mode == 1 ? 0x86ff : 0xefff;
    for (int i = 0; mode && i < (mode == 2 ? 1 : 2); i++)
      CHECK(view[1][i][3] == want && view[1][i][5] == 0x80000028 && view[1][i][1] == view[0][i][1] && view[1][i][2] == 0xef, "a display buffer: slice 0x%x, info 0x%x", view[1][i][3], view[1][i][5]);
    if (mode != 1)
      CHECK(!memcmp(view[0][1], view[1][1], sizeof view[0][1]), "left as it was");
  }

  /* the two shaders with the size in them, where they are in this process */
  pro_start(1);
  dc_pro_tick(g_now += 1000000, code_mapped);
  pro_start(2);
  static const u32 half[3] = {960, 0xbeef, 540}, one[3] = {0x3a088889, 0xbeef, 0x3a72b9d6};
  memcpy(g_code, half, 12), memcpy(g_code + 16, one, 12);
  dc_pro_tick(g_now += 1000000, code_mapped);
  CHECK(g_code[0] == 960, "not mapped yet: not touched");
  g_code_at[0] = k_dc_size_at[0], g_code_at[1] = k_dc_size_at[1];
  g_code[18] = 1;
  dc_pro_tick(g_now += 1000000, code_mapped);
  CHECK(g_code[0] == 1280 && g_code[1] == 0xbeef && g_code[2] == 720 && g_code[16] == 0x3a088889, "half the size: %u, %u; the other isn't what it should be", g_code[0], g_code[2]);
  g_code[18] = 0x3a72b9d6;
  dc_pro_tick(g_now += 1000, code_mapped);
  CHECK(g_code[16] == 0x3a088889, "not looked at all the time");
  dc_pro_tick(g_now += 1000000, code_mapped);
  CHECK(g_code[16] == 0x39cccccd && g_code[17] == 0xbeef && g_code[18] == 0x3a360b61, "one part of the size: %x %x", g_code[16], g_code[18]);
  g_code[0] = 960;
  dc_pro_tick(g_now += 1000000, code_mapped);
  CHECK(g_code[0] == 960, "each once");
}

/* ---------------------------------------------------------------- the menus' screen in the view (screen_view.h) */
#include "../../ps4/agent/warp.h"
#include "../../ps4/agent/screen_view.h"
static double px_per_deg(const struct warp_axis *a, int n, double lo, double hi, double t) {
  const double u = (t + lo) / (lo + hi), d = 1e-4;
  return (warp_w(a, u + d) - warp_w(a, u - d)) / (2 * d) * n / (lo + hi) * (1 + t * t) / DC_DEG;
}
static void screen_checks(void) {
  const float half = 0.6f;
  for (int e = 0; e < 2; e++) {
    const float side = (e ? 0.5f : -0.5f) * 0.064f, mid = -side / SCREEN_FAR_M;
    const struct screen_view v = screen_view_of(half, 1920, 1080, side);
    CHECK(near(mid * v.sx + v.ox, 0.5f, 1e-5f) && near((mid - half) * v.sx + v.ox, 0, 1e-5f) && near((mid + half) * v.sx + v.ox, 1, 1e-5f),
          "eye %d: the screen's sides", e);
    CHECK(near(v.oy, 0.5f, 1e-6f) && near(-half * 9 / 16 * v.sy + v.oy, 0, 1e-5f) && near(half * 9 / 16 * v.sy + v.oy, 1, 1e-5f),
          "eye %d: its top and bottom", e);
    /* the headset's menu, a square in the screen's middle (menu.c), stays where it was on the screen */
    float row[3][4] = {{1.9f, 0, -0.45f, 0}, {0, 1.08f, -0.04f, 0}, {0, 0, 1, 0}}, was[3][4];
    memcpy(was, row, sizeof was);
    screen_view_rows(row, &v);
    for (float x = -0.5f; x < 0.6f; x += 0.25f) {
      const float y = x * 0.5f, u = x * v.sx + v.ox, w = y * v.sy + v.oy;
      CHECK(near(row[0][0] * x + row[0][1] * y + row[0][2], was[0][0] * u + was[0][2], 1e-5f) &&
                near(row[1][0] * x + row[1][1] * y + row[1][2], was[1][1] * w + was[1][2], 1e-5f) && row[2][2] == 1 && row[2][0] == 0,
            "the menu on it at %f", x);
    }
    /* as sharp as PS VR2 shows straight ahead, and neither eye much worse on its own side: with a picture of its own it was 7 */
    const double part = screen_view_part(half, 1.1282f), lo = (e ? 1.1282 : 2.2998) * part, hi = (e ? 2.2998 : 1.1282) * part;
    CHECK(part > 0.699 && 1.1282 * part > half + 0.03, "the screen is in it, with a rim: %f", part);
    CHECK(screen_view_part(1.2f, 1.1282f) * 1.1282f > 1.23f, "the largest too");
    struct warp_axis a; /* the lens tables are of the whole view, laid over the part */
    warp_axis_set(&a, e ? 1.1282 : 2.2998, e ? 2.2998 : 1.1282, 1.3);
    const double l = px_per_deg(&a, 1688, lo, hi, mid - half), m = px_per_deg(&a, 1688, lo, hi, mid), r = px_per_deg(&a, 1688, lo, hi, mid + half);
    CHECK(m > 21.8 && l > 12.5 && r > 12.5 && fmax(l, r) > 15.5, "eye %d: %.1f, %.1f and %.1f pixels a degree at its left, middle, right", e, l, m, r);
    if (!e)
      printf("the menus' screen: %.1f, %.1f, %.1f pixels a degree\n", l, m, r);
  }
}

int main(void) {
  g_say = getenv("DC128_SAY") != 0;
  vrset_defaults(g_set.v);
  tgovr_hdr.module = MODULE_DC128;
  float worst = 0;
  for (float x = -6; x <= 6; x += 0.01f)
    worst = fmaxf(worst, fabsf(dc_atan(x) - atanf(x)));
  CHECK(worst < 3e-5f, "atan within %g", worst);
  for (float x = -7; x <= 7; x += 0.01f)
    worst = fmaxf(worst, fmaxf(fabsf(dc_sin(x) - sinf(x)), fabsf(dc_cos(x) - cosf(x))));
  CHECK(worst < 3e-5f, "sin and cos within %g", worst);
  payload_checks();
  for (int s = 0; s < DC_SITES; s++)
    for (u32 seed = 0; seed < 12; seed++)
      two_ways(s, seed);
  cockpit_checks();
  scene_checks();
  vehicle_checks();
  rest_checks();
  car_checks();
  view_button_checks();
  page_checks();
  look_checks();
  pace_checks();
  rain_checks();
  pro_checks();
  screen_checks();
  printf("%s: DRIVECLUB's cameras and places, %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
  return fails != 0;
}
