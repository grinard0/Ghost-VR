// SPDX-License-Identifier: GPL-3.0-or-later
// DRIVECLUB's racing wheel on the host, as x86-64 (Rosetta on Apple silicon): the rules (ps4/agent/dc128_wheel.h), the
// agent's hooks (dc128_wheel.c), the payload's part (driveclub.c wheel_wait, extracted by run.sh) and its USB
// (ps4/payload/wheel_usb.c), with a console's pad library and a Logitech G29 made up here. The game's own library makes
// the wheel's commands: with DC128_LOGI=<a plain logiWheel.prx of 1.28> the real one runs, else a small stand-in.
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

#include "../../ps4/agent/dc128_wheel.c"

static int fails, checks, g_say;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)
static int near(float a, float b, float by) { return fabsf(a - b) <= by; }

/* ---- the agent around it ---- */
static char g_log[1 << 16];
static pthread_mutex_t g_log_mu = PTHREAD_MUTEX_INITIALIZER;
static void vlog(const char *who, const char *fmt, va_list ap) {
  char line[400];
  vsnprintf(line, sizeof line, fmt, ap);
  pthread_mutex_lock(&g_log_mu);
  if (g_say)
    printf("  %s: %s\n", who, line);
  if (strlen(g_log) + strlen(line) + 2 < sizeof g_log)
    strcat(strcat(g_log, line), "\n");
  pthread_mutex_unlock(&g_log_mu);
}
void agent_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vlog("agent", fmt, ap); va_end(ap); }
void say(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vlog("payload", fmt, ap); va_end(ap); }
static int logged(const char *what) { return strstr(g_log, what) != 0; }
struct dc_cfg g_dc = {.on = 1};
struct agent_header tgovr_hdr = {.module = MODULE_DC128};
vrset_live g_vrset;
static u64 real_us(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (u64)t.tv_sec * 1000000 + (u64)t.tv_nsec / 1000;
}
static u64 (*g_clock)(void) = real_us;
static u64 process_time(void) { return g_clock(); }
u64 (*sceKernelGetProcessTime)(void) = process_time;
static struct dc_car g_test_car;
void dc_car_of(struct dc_car *out) {
  *out = g_test_car;
  if (out->us)
    out->us = now_us();
}
static int g_recentres;
int vr_options_held(int who, int down, const char *what) { /* vr.c's */
  static u64 since;
  static int fired;
  (void)what;
  if (!down)
    since = 0, fired = 0;
  else if (!since)
    since = now_us();
  else if (!fired && now_us() - since > 1000000)
    fired = 1, g_recentres++;
  return who == 3 && fired;
}

/* ---- a Logitech G29: what its forces are after the packets it got ---- */
struct slot { int type, on; u8 v[5]; };
static struct {
  pthread_mutex_t mu;
  int plugged;
  u32 model;
  u8 log[512][33];
  int packets, wrong;
  struct slot slot[4];
  int range, leds, centring;
  u64 last;
} g_g29 = {.mu = PTHREAD_MUTEX_INITIALIZER, .model = 0xc260046d};
static void g29_gets(const u8 *p, unsigned len) {
  pthread_mutex_lock(&g_g29.mu);
  g_g29.last = real_us();
  if (len != 0x20 || p[0] != 0x30)
    g_g29.wrong++;
  u8 *l = g_g29.log[g_g29.packets++ % 512];
  memcpy(l, p, 32);
  if (g_say > 1) {
    printf("  g29:");
    for (int i = 0; i < 8; i++)
      printf(" %02x", p[i]);
    printf("\n");
  }
  for (int at = 1; at + 7 <= 32; at += 7) {
    const u8 *c = p + at;
    if (!memcmp(c, "\0\0\0\0\0\0", 7))
      continue;
    if (c[0] == 0xf8) {
      if (c[1] == 0x81)
        g_g29.range = c[2] | c[3] << 8;
      if (c[1] == 0x12)
        g_g29.leds = c[2];
      continue;
    }
    for (int s = 0; s < 4; s++) {
      if (!(c[0] >> 4 & 1 << s))
        continue;
      switch (c[0] & 15) {
      case 0: case 1: case 12:
        g_g29.slot[s].type = c[1], memcpy(g_g29.slot[s].v, c + 2, 5);
        if ((c[0] & 15) == 1)
          g_g29.slot[s].on = 1;
        break;
      case 2: g_g29.slot[s].on = 1; break;
      case 3: g_g29.slot[s].on = 0; break;
      case 4: g_g29.centring = 1; break;
      case 5: g_g29.centring = 0; break;
      }
    }
  }
  pthread_mutex_unlock(&g_g29.mu);
}
/* the pushing force on it, -1 .. 1, + to the right */
static float g29_push(void) {
  float f = 0;
  pthread_mutex_lock(&g_g29.mu);
  /* Logitech's protocol: 0 the whole force clockwise, 128 none, 255 anticlockwise. The library sends its pushes and waves
   * together as a "variable" force that doesn't vary, in the first slot. */
  if (g_g29.slot[0].on && g_g29.slot[0].type == 8)
    f = (0x80 - (float)g_g29.slot[0].v[0]) / 127;
  pthread_mutex_unlock(&g_g29.mu);
  return f;
}

/* ---- the console's libScePad, one wheel on the first player's port ---- */
#define H_WHEEL 0x03010400
static struct {
  int refuses, busy;
  u32 got, asked, opened;
  u16 steer;
  u32 buttons;
  int open;
} g_pad = {.steer = 0x8000};
static s32 pad_open_ext(s32 user, s32 type, s32 index, const void *param) {
  const u16 *w = param;
  g_pad.opened++;
  if (user != 0x10000000 || type != 2 || index)
    return (s32)0x80920001;
  if (!w || w[0] != 0x046d || w[1] != 0xc200 || w[2] != 0xc2ff)
    return (s32)0x80920001;
  g_pad.open = 1;
  return H_WHEEL;
}
static s32 pad_close(s32 h) { g_pad.open &= h != H_WHEEL; dc_wheel_closed(h); return 0; }
static s32 pad_ext_info(s32 h, u8 *info) {
  if (h != H_WHEEL || !g_pad.open)
    return (s32)0x80920003;
  memset(info, 0, 0x20);
  info[0xc] = (u8)g_g29.plugged;
  if (g_g29.plugged)
    memcpy(info + 0x1c, &g_g29.model, 4);
  return 0;
}
static void sample(u8 *d) {
  memset(d, 0, 0x78);
  memcpy(d, &g_pad.buttons, 4);
  d[4] = d[5] = d[6] = d[7] = 128;
  d[0x4c] = (u8)g_g29.plugged, d[0x6b] = 12;
  d[0x6c] = (u8)g_pad.steer, d[0x6d] = (u8)(g_pad.steer >> 8);
}
static s32 pad_read_state(s32 h, u8 *d) {
  if (h != H_WHEEL || !g_pad.open)
    return (s32)0x80920003;
  sample(d);
  return 0;
}
static s32 pad_read(s32 h, u8 *d, s32 n) { return n < 1 ? 0 : pad_read_state(h, d) ? (s32)0x80920003 : 1; }
static s32 pad_parse(s32 h, const u8 *d, u8 *out) {
  (void)h;
  memset(out, 0, 0x18);
  out[0] = 6, out[4] = d[0x4c];
  memcpy(out + 0xc, d + 0x6c, 2);
  return 0;
}
static s32 pad_output(s32 h, u32 id, const u8 *p, u32 len) {
  g_pad.asked++;
  if (h != H_WHEEL || !g_pad.open)
    return (s32)0x80920003;
  if (g_pad.refuses)
    return (s32)0x80920101;
  if (!g_g29.plugged)
    return (s32)0x80920007;
  if (g_pad.busy && g_pad.busy-- > 0)
    return (s32)DC_PAD_BUSY;
  if (id != p[0])
    return (s32)0x80920001;
  g_pad.got++;
  g29_gets(p, len);
  return 0;
}
#define H(name) void *orig_##name;
#include "hooks.inc"
#undef H

/* ---- USB: two nodes, a keyboard and the wheel ---- */
static struct {
  int opens, open, ready, no_open, sends, uninit, pending, wedged;
  struct usb_fs_endpoint *ep;
} g_usb;
#include "usbfs/dev/usb/usb_ioctl.h"
#define NODE 1000
static int fake_open(const char *path, int how, ...) {
  (void)how;
  const int at = !strcmp(path, "/dev/ugen0.2") ? 0 : !strcmp(path, "/dev/ugen2.3") ? 1 : -1;
  if (at < 0 || (at == 1 && !g_g29.plugged)) {
    errno = ENOENT;
    return -1;
  }
  g_usb.opens++, g_usb.open++;
  return NODE + at;
}
static int fake_close(int fd) { g_usb.open -= fd >= NODE; return 0; }
static const u8 k_cfg[] = {9, 2, 9 + 9 + 9 + 7 + 7, 0, 1, 1, 0, 0x80, 50, 9, 4, 0, 0, 2, 3, 0, 0, 0,
                           9, 0x21, 0x11, 1, 0, 1, 0x22, 0x9e, 0, 7, 5, 0x84, 3, 64, 0, 5, 7, 5, 0x03, 3, 64, 0, 5};
static int fake_ioctl(int fd, unsigned long what, void *p) {
  if (fd == NODE + 1 && !g_g29.plugged) {
    errno = ENXIO;
    return -1;
  }
  switch (what) {
  case USB_GET_DEVICE_DESC: {
    struct usb_device_descriptor *d = p;
    const u32 model = fd == NODE ? 0xc31c046d : g_g29.model; /* a Logitech keyboard is no wheel */
    memset(d, 0, sizeof *d);
    d->idVendor[0] = (u8)model, d->idVendor[1] = (u8)(model >> 8), d->idProduct[0] = (u8)(model >> 16), d->idProduct[1] = (u8)(model >> 24);
    return 0;
  }
  case USB_GET_FULL_DESC: {
    struct usb_gen_descriptor *g = p;
    memcpy(g->ugd_data, k_cfg, sizeof k_cfg < g->ugd_maxlen ? sizeof k_cfg : g->ugd_maxlen);
    return 0;
  }
  case USB_FS_INIT: g_usb.ep = ((struct usb_fs_init *)p)->pEndpoints; return 0;
  case USB_FS_UNINIT: g_usb.uninit++, g_usb.ready = 0; return 0;
  case USB_FS_OPEN:
    if (g_usb.no_open) {
      errno = EPERM;
      return -1;
    }
    g_usb.ready = ((struct usb_fs_open *)p)->ep_no == 3;
    return 0;
  case USB_FS_START:
    if (!g_usb.ready) {
      errno = EINVAL;
      return -1;
    }
    g_usb.pending = 3;
    return 0;
  case USB_FS_COMPLETE:
    if (g_usb.wedged || g_usb.pending-- > 0) {
      errno = EBUSY;
      return -1;
    }
    g_usb.sends++, g_usb.ep[0].status = 0;
    g29_gets(g_usb.ep[0].ppBuffer[0], g_usb.ep[0].pLength[0]);
    return 0;
  case USB_FS_STOP: return 0;
  }
  errno = ENOTTY;
  return -1;
}
#define open fake_open
#define close fake_close
#define ioctl(fd, what, p) fake_ioctl(fd, what, p)
#define WHEEL_LOOK_MS 60
#include "../../ps4/payload/wheel_usb.c"
#undef open
#undef close
#undef ioctl

/* ---- the payload's loop, reading the "game" ---- */
#define DC_MODULE 1
static uint32_t g_module = DC_MODULE;
static struct { int ready; uint64_t out; } g_dcp;
static int kernel_proc_copyout(pid_t pid, uint64_t at, void *to, size_t n) { (void)pid; memcpy(to, (void *)at, n); return 0; }
static int kernel_proc_copyin(pid_t pid, const void *from, uint64_t at, size_t n) { (void)pid; memcpy((void *)at, from, n); return 0; }
#include "wheel_wait.inc"
static volatile int g_serving;
static void *payload_loop(void *a) {
  (void)a;
  while (g_serving)
    wheel_wait(1, 20000);
  wheel_usb_end();
  return 0;
}

/* ---- the game's library: the real one ---- */
static s32 (*lib_init)(u32), (*lib_create)(s32 *, const void *), (*lib_update)(s32, const void *), (*lib_start)(s32), (*lib_read)(u8 *), (*lib_range)(s32, u8),
    (*lib_term)(void), (*lib_leds)(u8), (*lib_centre)(u8);
#ifdef __x86_64__
struct kev { u64 ident; s16 filter; u16 flags; u32 fflags; s64 data; void *udata; };
struct eq {
  pthread_mutex_t mu;
  pthread_cond_t cv;
  struct { int used, fired; struct kev e; u64 every, next; } ev[8];
};
static s32 k_eq_new(struct eq **out, const char *name) {
  (void)name;
  *out = calloc(1, sizeof **out);
  pthread_mutex_init(&(*out)->mu, 0), pthread_cond_init(&(*out)->cv, 0);
  return 0;
}
static s32 k_eq_del(struct eq *q) { (void)q; return 0; }
static s32 eq_set(struct eq *q, s32 id, s16 filter, u64 us, void *u, int del, int fire) {
  pthread_mutex_lock(&q->mu);
  int at = -1;
  for (int i = 0; i < 8; i++)
    if (q->ev[i].used && q->ev[i].e.ident == (u64)id && q->ev[i].e.filter == filter)
      at = i;
  for (int i = 0; at < 0 && !del && !fire && i < 8; i++)
    if (!q->ev[i].used)
      at = i;
  if (at >= 0 && del)
    q->ev[at].used = 0;
  else if (at >= 0 && fire)
    q->ev[at].fired = 1, q->ev[at].e.udata = u;
  else if (at >= 0)
    memset(&q->ev[at], 0, sizeof q->ev[at]), q->ev[at].used = 1, q->ev[at].e = (struct kev){(u64)id, filter, 0, 0, 0, u}, q->ev[at].every = us, q->ev[at].next = real_us() + us;
  pthread_cond_broadcast(&q->cv);
  pthread_mutex_unlock(&q->mu);
  return at >= 0 ? 0 : (s32)0x80020002;
}
static s32 k_add_user(struct eq *q, s32 id) { return eq_set(q, id, -11, 0, 0, 0, 0); }
static s32 k_fire_user(struct eq *q, s32 id, void *u) { return eq_set(q, id, -11, 0, u, 0, 1); }
static s32 k_del_user(struct eq *q, s32 id) { return eq_set(q, id, -11, 0, 0, 1, 0); }
static s32 k_add_timer(struct eq *q, s32 id, u32 us, void *u) { return eq_set(q, id, -7, us, u, 0, 0); }
static s32 k_del_timer(struct eq *q, s32 id) { return eq_set(q, id, -7, 0, 0, 1, 0); }
static s32 k_eq_wait(struct eq *q, struct kev *out, s32 most, s32 *n, u32 *timeout) {
  const u64 end = timeout ? real_us() + *timeout : ~0ull;
  pthread_mutex_lock(&q->mu);
  for (*n = 0;;) {
    const u64 now = real_us();
    u64 next = end;
    for (int i = 0; i < 8 && *n < most; i++) {
      if (!q->ev[i].used)
        continue;
      const int timer = q->ev[i].e.filter == -7;
      if (timer && q->ev[i].next <= now)
        q->ev[i].fired = 1, q->ev[i].next = now + q->ev[i].every;
      if (q->ev[i].fired)
        out[(*n)++] = q->ev[i].e, q->ev[i].fired = 0;
      else if (timer && q->ev[i].next < next)
        next = q->ev[i].next;
    }
    if (*n || now >= end)
      break;
    if (next == ~0ull)
      pthread_cond_wait(&q->cv, &q->mu);
    else {
      struct timespec t = {(long)((next - now) / 1000000), (long)((next - now) % 1000000 * 1000)};
      pthread_cond_timedwait_relative_np(&q->cv, &q->mu, &t);
    }
  }
  pthread_mutex_unlock(&q->mu);
  return *n ? 0 : (s32)0x8002003c;
}
static s32 k_filter(const struct kev *e) { return e->filter; }
struct sema { pthread_mutex_t mu; pthread_cond_t cv; int n; };
static s32 k_sema_new(struct sema **s, const char *name, u32 attr, s32 n, s32 most, const void *o) {
  (void)name, (void)attr, (void)most, (void)o;
  *s = calloc(1, sizeof **s);
  pthread_mutex_init(&(*s)->mu, 0), pthread_cond_init(&(*s)->cv, 0), (*s)->n = n;
  return 0;
}
static s32 k_sema_wait(struct sema *s, s32 n, u32 *timeout) {
  (void)timeout;
  pthread_mutex_lock(&s->mu);
  while (s->n < n)
    pthread_cond_wait(&s->cv, &s->mu);
  s->n -= n;
  pthread_mutex_unlock(&s->mu);
  return 0;
}
static s32 k_sema_signal(struct sema *s, s32 n) {
  pthread_mutex_lock(&s->mu);
  s->n += n;
  pthread_cond_broadcast(&s->cv);
  pthread_mutex_unlock(&s->mu);
  return 0;
}
static s32 k_mutex_new(pthread_mutex_t **m, const void *a, const char *name) {
  (void)a, (void)name;
  pthread_mutexattr_t at;
  pthread_mutexattr_init(&at), pthread_mutexattr_settype(&at, PTHREAD_MUTEX_RECURSIVE);
  *m = malloc(sizeof **m);
  return pthread_mutex_init(*m, &at);
}
static s32 k_mutex_del(pthread_mutex_t **m) { (void)m; return 0; }
static s32 k_mutex_lock(pthread_mutex_t **m) { return pthread_mutex_lock(*m); }
static s32 k_mutex_unlock(pthread_mutex_t **m) { return pthread_mutex_unlock(*m); }
static s32 k_thread(pthread_t *t, const void *a, void *(*fn)(void *), void *arg, const char *name) { (void)a, (void)name; return pthread_create(t, 0, fn, arg); }
static s32 k_join(pthread_t t, void **r) { return pthread_join(t, r); }
static s32 zero(void) { return 0; }
static u64 k_freq(void) { return 1000000; }
static s32 k_sleep(u32 us) { return usleep(us); }
static s32 u_first(s32 *user) { *user = 0x10000000; return 0; }
static s32 u_list(s32 *l) { l[0] = 0x10000000, l[1] = l[2] = l[3] = -1; return 0; }
static s64 usb_none(void) { return 0; }
static void dies(void) { printf("FAIL: logiWheel called something it shouldn't\n"); exit(1); }
static u64 g_guard = 0x1122334455667788ull, g_any[16];
static const char *k_none = "";
static const char *msg_of(s32 c) { (void)c; return k_none; }
static const struct { const char *nid; void *fn; } k_imports[] = {
    {"6ncge5+l5Qs", pad_close}, {"hv1luiJrqQM", zero}, {"WFIiSfXGUq8", h_scePadOpenExt}, {"hGbf2QTBmqc", h_scePadGetExtControllerInformation},
    {"DrUu8cPrje8", h_scePadOutputReport}, {"IHPqcbc0zCA", pad_parse}, {"q1cHNfGycLI", pad_read}, {"YndgXqQVV7c", pad_read_state},
    {"CdWp0oHWGr0", u_first}, {"fPhymKNvK-A", u_list}, {"8zTFvBIAIN8", memset}, {"z+P+xCnWLBk", free}, {"fJnpuVVBbKk", malloc},
    {"gQX+4GDQjpM", malloc}, {"DfivPArhucg", memcmp}, {"hdm0YfMa7TQ", malloc}, {"PDX01ziUz+4", msg_of}, {"j4ViWNHEgww", strlen},
    {"Q3VBxCXhUHs", memcpy}, {"+P6FRGH4LfA", memmove}, {"tQIo+GIPklo", dies}, {"eT2UsmTewbU", dies}, {"ozMAr28BwSY", dies}, {"aesyjrHVWy4", strncmp},
    {"H2e8t5ScQGc", zero}, {"P330P3dFF68", g_any}, {"f7uOxY9mM1U", &g_guard}, {"6UgtwV+0zb4", k_thread}, {"Zxa0VhQVTsk", k_sema_wait},
    {"Ou3iL1abvng", dies}, {"D0OdFMjp46I", k_eq_new}, {"4R6-OvI2cEA", k_add_user}, {"188x57JYp0g", k_sema_new}, {"F8bUHwAG284", zero},
    {"iMp8QpE+XO4", zero}, {"cmo1RIYva9o", k_mutex_new}, {"-2IRUCO--PM", real_us}, {"F6e0kwo4cnk", k_fire_user}, {"onNY9Byn-W8", k_join},
    {"2Of0f+3mhhE", k_mutex_del}, {"jpFjmgAC5AE", k_eq_del}, {"R1Jvn8bSCW8", zero}, {"4czppHBiriw", k_sema_signal}, {"fzyMKs9kim0", k_eq_wait},
    {"23CPPI1tyBY", k_filter}, {"LJDwdSNTnDg", k_del_user}, {"9UK1vLZQft4", k_mutex_lock}, {"tn3VlD0hG60", k_mutex_unlock}, {"1jfXLRVzisc", k_sleep},
    {"1j3S3n-tTW4", k_freq}, {"57ZK+ODEXWY", k_add_timer}, {"YWQFUyXIVdU", k_del_timer}, {"4J2sUJmuHZQ", real_us},
};
static int load_lib(const char *path) {
  FILE *f = fopen(path, "rb");
  static u8 d[1 << 20];
  if (!f)
    return 0;
  const size_t n = fread(d, 1, sizeof d, f);
  fclose(f);
  if (n < 0x1000 || memcmp(d, "\177ELF", 4))
    return 0;
  const u64 phoff = *(u64 *)(d + 32);
  const int phs = *(u16 *)(d + 56);
  u8 *image = mmap(0, 0x20000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0);
  const u8 *dynl = 0, *dyn = 0;
  for (int i = 0; i < phs; i++) {
    const u8 *p = d + phoff + i * 56;
    const u32 type = *(u32 *)p;
    const u64 off = *(u64 *)(p + 8), va = *(u64 *)(p + 16), size = *(u64 *)(p + 32);
    if (type == 1)
      memcpy(image + va, d + off, size);
    if (type == 2)
      dyn = d + off;
    if (type == 0x61000000)
      dynl = d + off;
  }
  u64 str = 0, sym = 0, nsym = 0, rel[2] = {0}, nrel[2] = {0};
  for (; dyn && *(u64 *)dyn; dyn += 16) {
    const u64 v = *(u64 *)(dyn + 8);
    switch (*(u64 *)dyn) {
    case 0x61000035: str = v; break;
    case 0x61000039: sym = v; break;
    case 0x6100003f: nsym = v / 24; break;
    case 0x61000029: rel[0] = v; break;
    case 0x6100002d: nrel[0] = v / 24; break;
    case 0x6100002f: rel[1] = v; break;
    case 0x61000031: nrel[1] = v / 24; break;
    }
  }
  for (int t = 0; t < 2; t++)
    for (u64 i = 0; i < nrel[t]; i++) {
      const u8 *r = dynl + rel[t] + i * 24;
      const u64 at = *(u64 *)r, info = *(u64 *)(r + 8);
      const s64 add = *(s64 *)(r + 16);
      if ((u32)info == 8) {
        *(u64 *)(image + at) = (u64)image + (u64)add;
        continue;
      }
      const char *name = (const char *)dynl + str + *(u32 *)(dynl + sym + (info >> 32) * 24);
      void *to = usb_none;
      for (size_t k = 0; k < sizeof k_imports / sizeof *k_imports; k++)
        if (!strncmp(name, k_imports[k].nid, 11))
          to = k_imports[k].fn;
      *(void **)(image + at) = to;
    }
  for (u64 i = 0; i < nsym; i++) {
    const u8 *s = dynl + sym + i * 24;
    const char *name = (const char *)dynl + str + *(u32 *)s;
    void *fn = image + *(u64 *)(s + 8);
    if (!*(u16 *)(s + 6))
      continue;
#define EXPORT(nid, p) if (!strncmp(name, nid, 11)) p = fn
    EXPORT("rqu39g1mv38", *(void **)&lib_init);
    EXPORT("MjWOyyyHMbw", *(void **)&lib_term);
    EXPORT("pkk2E4Izy-Q", *(void **)&lib_read);
    EXPORT("OO6XBeuXhsg", *(void **)&lib_create);
    EXPORT("mPcvqcI2O50", *(void **)&lib_update);
    EXPORT("0gsOoL2NyqQ", *(void **)&lib_start);
    EXPORT("rFRMV3lLSJs", *(void **)&lib_range);
    EXPORT("xqPuCy0mIrc", *(void **)&lib_leds);
    EXPORT("-8HzgEWqpx4", *(void **)&lib_centre);
  }
  return lib_init && lib_create && lib_update && lib_start && lib_read && lib_range && lib_leds && lib_centre;
}
#else
static int load_lib(const char *path) { (void)path; return 0; }
#endif

static struct dc_effect fx(u8 type, s32 a, s32 c, s32 d, s32 e, s32 f) {
  /* as the game makes them (+0xe12e9a): a push and a wave have a direction, b, in degrees */
  struct dc_effect p = {.type = type, .duration = -1, .a = a, .c = c, .d = d, .e = e, .f = f};
  if (type == DC_FX_CONSTANT || type == DC_FX_WAVE)
    p.b = 90;
  if (type == DC_FX_CONSTANT)
    p.d = p.f = 255;
  if (type == DC_FX_WAVE)
    p.f = p.h = 255;
  return p;
}
static void set(int id, float v) { g_vrset.n = VRSET_N, g_vrset.v[id] = v; }

/* ---- a stand-in for the library, where the game's own isn't there: the same calls, packets of the same make ---- */
static struct { struct dc_effect p; int on; } g_own[8];
static int g_own_n, g_own_new, g_own_range, g_own_leds = -1, g_own_h = -1;
static pthread_mutex_t g_own_mu = PTHREAD_MUTEX_INITIALIZER;
static void own_send(const u8 *cmd) {
  u8 p[32] = {0x30};
  memcpy(p + 1, cmd, 7);
  for (int i = 0; i < 30 && (u32)h_scePadOutputReport(g_own_h, 0x30, p, 32) == DC_PAD_BUSY; i++)
    usleep(8000);
}
static u8 own_byte(float v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : v); }
static void *own_pump(void *a) {
  u8 was[3][7] = {{0}};
  (void)a;
  for (int range = 0;; usleep(8000)) {
    pthread_mutex_lock(&g_own_mu);
    if (g_own_new)
      memset(was, 0, sizeof was), g_own_new = 0;
    u8 now[3][7] = {{0x11, 8, 0x80, 0x80}, {0}, {0}};
    float push = 0;
    for (int i = 0; i < g_own_n; i++) {
      const struct dc_effect *p = &g_own[i].p;
      if (!g_own[i].on)
        continue;
      if (p->type == DC_FX_CONSTANT)
        push += (float)p->a / 2;
      if (p->type == DC_FX_WAVE && p->c > 0)
        push += (float)p->a / 2 * sinf((float)(real_us() % (u64)(p->c * 1000)) / (float)(p->c * 1000) * 6.2832f);
      if (p->type == DC_FX_SPRING)
        memcpy(now[1], (u8[7]){0x21, 0xb, own_byte((float)p->a / 256 + 128), own_byte((float)p->a / 256 + 128), (u8)((p->e >> 4) * 17), 0, own_byte((float)p->c)}, 7);
      if (p->type == DC_FX_DAMPER)
        memcpy(now[2], (u8[7]){0x41, 0xc, (u8)(p->e >> 4), 0, (u8)(p->f >> 4), 0, own_byte((float)p->c)}, 7);
    }
    now[0][2] = own_byte(128 + push);
    const int want = g_own_range;
    pthread_mutex_unlock(&g_own_mu);
    if (want != range) {
      own_send((u8[7]){0xf8, 0x81, (u8)want, (u8)(want >> 8)}), own_send((u8[7]){0xf5});
      range = want;
    }
    for (int i = 0; i < 3; i++)
      if (now[i][0] && memcmp(now[i], was[i], 7))
        own_send(now[i]), memcpy(was[i], now[i], 7);
  }
  return 0;
}
static s32 own_init(u32 v) {
  pthread_t t;
  (void)v;
  g_own_h = h_scePadOpenExt(0x10000000, 2, 0, (const u16[4]){0x46d, 0xc200, 0xc2ff, 1});
  return pthread_create(&t, 0, own_pump, 0);
}
static s32 own_create(s32 *id, const void *p) { *id = 0x420000 + g_own_n, memcpy(&g_own[g_own_n++].p, p, sizeof(struct dc_effect)); return 0; }
static s32 own_start(s32 id) { g_own[id & 7].on = 1; return 0; }
static s32 own_update(s32 id, const void *p) {
  pthread_mutex_lock(&g_own_mu);
  memcpy(&g_own[id & 7].p, p, sizeof(struct dc_effect));
  pthread_mutex_unlock(&g_own_mu);
  return g_g29.plugged ? 0 : (s32)0x80000004;
}
static s32 own_read(u8 *st) {
  u8 info[0x80], d[0x78], out[0x18];
  if (h_scePadGetExtControllerInformation(g_own_h, info) || !info[0xc] || pad_read_state(g_own_h, d) || pad_parse(g_own_h, d, out)) {
    pthread_mutex_lock(&g_own_mu); /* the wheel is gone, and its effects with it */
    memset(g_own, 0, sizeof g_own), g_own_n = 0, g_own_new = 1;
    pthread_mutex_unlock(&g_own_mu);
    return (s32)0x80000004;
  }
  memset(st, 0, 0x25), memcpy(st + 8, out + 0xc, 8), memcpy(st + 0x11, d, 4);
  return 0;
}
static s32 own_set_range(s32 deg, u8 f) { (void)f; g_own_range = deg; return 0; }
static s32 own_byte_call(u8 v) { (void)v; return 0; }

/* ---- the game, as its Logitech class does it (+0xe12e30 on) ---- */
static s32 g_id[5];
static int g_real_lib;
static struct { s32 push, to, most, stiff, damp, kerb, road; int silent, push_too; } g_game = {.push_too = 1};
static int g_made;
static void game_makes(void) {
  const struct dc_effect e[5] = {fx(0, 0, 0, 0, 0, 0), fx(7, 0, 0, 0, 255, 255), fx(8, 0, 0, 0, 255, 255), fx(2, 0, 55, 0, 0, 0), fx(2, 0, 20, 0, 0, 0)};
  lib_centre(1);
  for (int i = 0; i < 5; i++)
    if (h_logiWheelCreateEffect(&g_id[i], &e[i]) || lib_start(g_id[i]))
      CHECK(0, "effect %d isn't made", i);
  lib_centre(0);
  g_made = 1;
}
static int game_starts(void) {
  u8 st[0x40] = {0};
  if (lib_init(0x1000c))
    return 0;
  for (int i = 0; h_logiWheelReadState(st); i++, usleep(5000))
    if (i > 400)
      return 0;
  lib_range(540, 0);
  return 1;
}
static s32 game_frame(void) {
  u8 st[0x40];
  const s32 rc = h_logiWheelReadState(st);
  if (rc) { /* the wheel is gone: its effects are made again when one is there */
    g_made = 0;
    return rc;
  }
  if (!g_made)
    game_makes();
  if (g_game.silent)
    return 0;
  struct dc_effect e;
  if (g_game.push_too)
    e = fx(0, g_game.push, 0, 0, 0, 0), h_logiWheelUpdateEffect(g_id[0], &e);
  e = fx(7, g_game.to, g_game.most, g_game.most, g_game.stiff, g_game.stiff), h_logiWheelUpdateEffect(g_id[1], &e);
  e = fx(8, 0, 255, 255, g_game.damp, g_game.damp), h_logiWheelUpdateEffect(g_id[2], &e);
  e = fx(2, g_game.kerb, 82, 0, 0, 0), h_logiWheelUpdateEffect(g_id[3], &e);
  e = fx(2, g_game.road, 30, 0, 0, 0), h_logiWheelUpdateEffect(g_id[4], &e);
  return 0;
}
static void play(int frames) {
  for (int i = 0; i < frames; i++, usleep(16000)) {
    g_test_car.rpm += 1; /* a car that drives never stands still in every number */
    game_frame();
  }
}
/* plays until the push is what it should be; how long that took in ms, -1: never */
static int plays_to(float push, float by) {
  const u64 from = real_us();
  for (int i = 0; i < 60; i++) {
    game_frame(), g_test_car.rpm += 1;
    for (int k = 0; k < 8; k++, usleep(2000))
      if (near(g29_push(), push, by))
        return (int)((real_us() - from) / 1000);
  }
  return -1;
}
/* the slot with a force of this type: the library picks them */
static struct slot g29_slot(int type) {
  pthread_mutex_lock(&g_g29.mu);
  struct slot s = {0};
  for (int i = 1; i < 4; i++)
    if (g_g29.slot[i].on && g_g29.slot[i].type == type)
      s = g_g29.slot[i];
  pthread_mutex_unlock(&g_g29.mu);
  return s;
}
static void g29_new(void) { /* pulled out and in: it knows nothing */
  pthread_mutex_lock(&g_g29.mu);
  memset(g_g29.slot, 0, sizeof g_g29.slot), g_g29.range = 0, g_g29.packets = 0;
  pthread_mutex_unlock(&g_g29.mu);
}
static int g29_packets(void) {
  pthread_mutex_lock(&g_g29.mu);
  const int n = g_g29.packets;
  pthread_mutex_unlock(&g_g29.mu);
  return n;
}

/* ---- a car ---- */
/* 1400 kg on a dry road: each front tyre's sideways force from its slip angle, flat past the grip's end */
static struct dc_car car(float speed, float slip) {
  struct dc_car c = {.us = 1, .id = 7, .speed = speed, .rpm = 5000, .limiter = 8000, .most = 9000, .gear = 3, .steer = slip};
  for (int i = 0; i < 4; i++) {
    c.load[i] = 3430, c.angle[i] = slip * (i < 2 ? 1 : 0.8f);
    float pull = 24 * c.angle[i];
    pull = 1.3f * tanhf(pull / 1.3f);
    c.side[i] = -pull * c.load[i]; /* the game's sign: steered right, the forces go down */
  }
  return c;
}
/* the force after half a second like this */
static float settled(struct dc_tyres *t, struct dc_car c, float power) {
  static u64 now = 1000000;
  for (int i = 0; i < 30; i++) {
    now += 16667, c.us = now, c.rpm += 1;
    dc_tyres_step(t, &c, power, now);
  }
  return t->force;
}

static void rules(void) {
  struct dc_tyres t = {0};
  const float right = settled(&t, car(30, 0.05f), 1);
  t = (struct dc_tyres){0};
  const float left = settled(&t, car(30, -0.05f), 1);
  CHECK(right < -0.3f && right > -0.98f, "steered right the wheel pulls back left: %f", right);
  CHECK(near(left, -right, 1e-4f), "and the same the other way: %f %f", left, right);
  t = (struct dc_tyres){0};
  CHECK(near(settled(&t, car(30, 0), 1), 0, 1e-4f), "straight on: nothing");
  t = (struct dc_tyres){0};
  CHECK(near(settled(&t, car(0, 0.3f), 1), 0, 1e-3f), "standing: no push, %f", t.force);
  t = (struct dc_tyres){0};
  const float turned = settled(&t, car(1.4f, 0.4f), 1);
  CHECK(turned < -0.05f, "rolling slowly, turned: it comes back (%f)", turned);
  /* light before the front lets go */
  float most = 0, at = 0;
  for (float a = 0.005f; a < 0.35f; a += 0.005f) {
    t = (struct dc_tyres){0};
    const float f = -settled(&t, car(35, a), 1);
    CHECK(f > 0 && f <= 1, "a force of the wheel's size at %f: %f", a, f);
    if (f > most)
      most = f, at = a;
  }
  t = (struct dc_tyres){0};
  const float gone = -settled(&t, car(35, 0.25f), 1);
  CHECK(at > 0.02f && at < 0.09f, "the most at %f", at);
  CHECK(gone < 0.7f * most && gone > 0.1f, "past the grip it is light: %f of %f", gone, most);
  CHECK(t.slip > 0.5f && t.hz >= 20 && t.hz <= 50, "and shakes: %f at %f", t.slip, t.hz);
  t = (struct dc_tyres){0};
  const float weak = settled(&t, car(30, 0.03f), 0.4f);
  t = (struct dc_tyres){0};
  const float strong = settled(&t, car(30, 0.03f), 1.6f);
  t = (struct dc_tyres){0};
  CHECK(settled(&t, car(30, 0.03f), 0) == 0, "strength 0: nothing");
  CHECK(weak > strong && weak < 0 && strong > -1, "the strength counts: %f %f", weak, strong);
  /* in the air, with rubbish, in the pause menu, another car */
  struct dc_car c = car(40, 0.05f);
  t = (struct dc_tyres){0};
  settled(&t, c, 1);
  for (int i = 0; i < 4; i++)
    c.load[i] = c.side[i] = 0;
  const u64 now = t.us + 16667;
  c.us = now;
  float f = 0;
  for (u64 n = now; n < now + 300000; n += 16667)
    c.us = n, c.rpm += 1, dc_tyres_step(&t, &c, 1, n), f = t.force;
  CHECK(near(f, 0, 0.02f), "in the air: %f", f);
  c = car(40, 0.05f);
  t = (struct dc_tyres){0};
  settled(&t, c, 1);
  f = t.force, c.side[0] = NAN, c.us = t.us + 16667;
  CHECK(dc_tyres_step(&t, &c, 1, c.us) == 1 && t.force == f, "a number that is none leaves it: %f", t.force);
  c = car(40, 0.05f);
  t = (struct dc_tyres){0};
  settled(&t, c, 1);
  c = t.last;
  int still = 0;
  for (; t.force != 0 && still < 60; still++)
    c.us = t.us + 16667, dc_tyres_step(&t, &c, 1, c.us);
  CHECK(still >= 6 && still <= 10, "a race that stands still: the force goes after %d frames", still);
  c.us = 0;
  CHECK(dc_tyres_step(&t, &c, 1, t.us + 16667) == 0 && t.force == 0, "nobody drives");
  /* a kerb hit by the right wheel turns it right for a moment, and is never the whole force */
  t = (struct dc_tyres){0};
  c = car(30, 0);
  settled(&t, c, 1);
  c.load[0] = 9000, c.us = t.us + 16667;
  dc_tyres_step(&t, &c, 1, c.us);
  CHECK(t.force > 0.05f && t.force < 0.6f, "a kerb: %f", t.force);

  /* Let go of at speed: the wheel must come to rest in the middle, not run away. A G29's rim: 2.2 Nm of motor, about
   * 0.03 kg m2, its own friction; the front wheels follow it 1 to 14; the wheel is told 8 ms late. */
  for (int k = 0; k < 4; k++) {
    const float speed = (float[]){10, 25, 50, 80}[k];
    float angle = 1.5f, turn = 0, late[4] = {0}, biggest = 0;
    struct dc_tyres w = {0};
    u64 now2 = 5000000;
    for (int i = 0; i < 6000; i++) {
      now2 += 1000;
      if (i % 16 == 0) {
        c = car(speed, dc_clamp(angle / 14, -0.6f, 0.6f)), c.us = now2, c.rpm = 5000 + (float)i;
        dc_tyres_step(&w, &c, 1, now2);
      }
      if (i % 4 == 0)
        late[3] = late[2], late[2] = late[1], late[1] = late[0], late[0] = w.force;
      /* the damper the wheel runs by itself, of the size it is given */
      const float damper = dc_clamp(turn * 0.05f, -0.1f, 0.1f) * 2.2f, friction = dc_clamp(turn * 5, -0.12f, 0.12f);
      turn += (late[2] * 2.2f - damper - friction) / 0.03f * 0.001f;
      angle += turn * 0.001f;
      if (i > 4000)
        biggest = dc_max(biggest, dc_abs(angle));
    }
    CHECK(biggest < 0.35f, "let go of at %.0f m/s: still %.2f rad off after 4 s", speed, biggest);
  }

  /* the game's own */
  const struct dc_effect g[5] = {fx(0, 40, 0, 0, 0, 0), fx(7, 5000, 255, 255, 120, 120), fx(8, 0, 255, 255, 90, 90), fx(2, 40, 82, 0, 0, 0), fx(2, 20, 30, 0, 0, 0)};
  t = (struct dc_tyres){0};
  settled(&t, car(30, 0.05f), 1);
  for (int i = 0; i < 5; i++) {
    struct dc_effect p = dc_effect_for(&g[i], DC_FORCE_GAME, 1, 0, 0);
    CHECK(!memcmp(&p, &g[i], sizeof p), "the game's own effect %d is as it was", i);
    p = dc_effect_for(&g[i], DC_FORCE_TYRES, 1, 0, 0);
    CHECK(!memcmp(&p, &g[i], sizeof p), "nobody drives: effect %d is the game's", i);
    p = dc_effect_for(&g[i], DC_FORCE_OFF, 1.6f, &t, 0);
    CHECK(p.type == g[i].type && p.b == g[i].b && (p.a == 0 || p.type == 7) && ((p.type != 7 && p.type != 8) || (!p.c && !p.d && !p.e && !p.f)), "off: effect %d", i);
    p = dc_effect_for(&g[i], DC_FORCE_GAME, 0.5f, 0, 0);
    CHECK(p.type == 7 ? p.a == 5000 && p.e == 60 && p.c == 128 : p.type == 8 ? p.e == 45 : p.a == g[i].a / 2, "half: effect %d (%d %d)", i, p.a, p.e);
  }
  struct dc_effect p = dc_effect_for(&g[1], DC_FORCE_GAME, 1.6f, 0, 1000);
  CHECK(p.c == 255 && p.e == 192 && p.a == 5000, "a stronger spring is stiffer: %d %d %d", p.a, p.c, p.e);
  struct dc_effect stiff = fx(7, 5000, 100, 100, 255, 255);
  p = dc_effect_for(&stiff, DC_FORCE_GAME, 1.6f, 0, 1000);
  CHECK(p.c == 160 && p.e == 255 && near((float)p.a, 1000 + 4000 * 1.6f, 1), "and one that is as stiff as they come pulls from further: %d %d %d", p.a, p.c, p.e);
  p = dc_effect_for(&stiff, DC_FORCE_GAME, 2, 0, -32768);
  CHECK(p.a == 32767, "within the steering: %d", p.a);
  p = dc_effect_for(&g[1], DC_FORCE_TYRES, 1, &t, 0);
  CHECK(!p.c && !p.d && !p.e && !p.f, "the tyres: no spring");
  p = dc_effect_for(&g[0], DC_FORCE_TYRES, 1, &t, 0);
  CHECK(p.a == dc_level(-255 * t.force) && p.a > 60 && p.b == 90, "the tyres push left where the car is steered right: %d", p.a);
}

int main(void) {
  setvbuf(stdout, 0, _IONBF, 0);
  g_say = getenv("DC128_SAY") ? atoi(getenv("DC128_SAY")) : 0;
  rules();

  orig_scePadOpenExt = pad_open_ext, orig_scePadGetExtControllerInformation = pad_ext_info, orig_scePadOutputReport = pad_output;
  g_dcp.ready = 1, g_dcp.out = (uint64_t)&g_dc_out;
  set(VRSET_WHEELPOWER, 1), set(VRSET_WHEELFORCE, 0), set(VRSET_WHEELWAY, 0);
  const char *lib = getenv("DC128_LOGI");
  g_real_lib = lib && *lib && load_lib(lib);
  if (lib && *lib && !g_real_lib)
    return printf("FAIL: %s isn't logiWheel.prx\n", lib), 1;
  if (!g_real_lib)
    lib_init = own_init, lib_create = own_create, lib_start = own_start, lib_update = own_update, lib_read = own_read, lib_range = own_set_range, lib_leds = lib_centre = own_byte_call;
  orig_logiWheelCreateEffect = lib_create, orig_logiWheelUpdateEffect = lib_update, orig_logiWheelReadState = lib_read;

  /* 1. Another PS4 game: nothing is ours */
  tgovr_hdr.module = 0;
  CHECK(!dc_wheel_handle(H_WHEEL) && h_scePadOpenExt(0x10000000, 2, 0, (const u16[4]){0x46d, 0xc200, 0xc2ff, 1}) == H_WHEEL && !dc_wheel_handle(H_WHEEL), "another game's handle is let alone");
  tgovr_hdr.module = MODULE_DC128;

  /* 2. The console takes the forces: a G29 plugged in, the game's own forces */
  g_g29.plugged = 1;
  g_serving = 1;
  pthread_t loop;
  pthread_create(&loop, 0, payload_loop, 0);
  CHECK(game_starts(), "the game finds the wheel and makes its effects");
  CHECK(dc_wheel_handle(H_WHEEL), "its handle is known as a wheel's");
  g_game.push = 0, g_game.to = 4000, g_game.most = 255, g_game.stiff = 120, g_game.damp = 60;
  play(20);
  CHECK(g_g29.range == 540, "the car's own steering lock is the wheel's: %d", g_g29.range);
  struct slot sp = g29_slot(0xb), da = g29_slot(0xc);
  CHECK(sp.on && sp.type == 0xb && sp.v[0] > 0x88 && sp.v[0] < 0x98 && sp.v[2] && sp.v[4], "the game's spring, right of the middle: type %x at %02x, clip %02x", sp.type, sp.v[0], sp.v[4]);
  CHECK(da.on && da.type == 0xc, "its damper: type %x", da.type);
  g_game.push = 100;
  int ms = plays_to(-100 / 255.0f, 0.03f);
  CHECK(ms >= 0 && ms < 60, "a push to the left is there after %d ms (%f)", ms, g29_push());
  g_game.push = -255;
  CHECK(plays_to(1, 0.03f) >= 0, "and to the right, whole: %f", g29_push());
  set(VRSET_WHEELPOWER, 0.4f);
  CHECK(plays_to(0.4f, 0.03f) >= 0, "lightest: %f", g29_push());
  set(VRSET_WHEELPOWER, 1), set(VRSET_WHEELFORCE, 2);
  CHECK(plays_to(0, 0.001f) >= 0, "off: %f", g29_push());
  play(10);
  sp = g29_slot(0xb);
  CHECK(!sp.on || sp.v[2] == 0 || sp.v[4] == 0, "off: no spring (%02x %02x)", sp.v[2], sp.v[4]);
  g_game.kerb = 60;
  float swing = 0;
  for (int i = 0; i < 20; i++)
    play(1), swing = dc_max(swing, dc_abs(g29_push()));
  CHECK(swing < 0.01f, "off: no kerbs (%f)", swing);
  set(VRSET_WHEELFORCE, 0);
  for (int i = 0; i < 25; i++)
    play(1), swing = dc_max(swing, dc_abs(g29_push() - 1));
  g_game.kerb = 0, g_game.push = 0;
  play(5);
  g_game.kerb = 60, swing = 0;
  for (int i = 0; i < 25; i++)
    play(1), swing = dc_max(swing, dc_abs(g29_push()));
  CHECK(swing > 0.1f, "on again: kerbs shake it (%f)", swing);
  g_game.kerb = 0;

  /* 3. Improved: the tyres. The game changes its constant force only now and then */
  g_game.push = 30, g_game.push_too = 1;
  play(3);
  g_game.push_too = 0;
  g_test_car = car(30, 0.05f);
  set(VRSET_WHEELFORCE, 1);
  struct dc_tyres t = {0};
  const float want = settled(&t, car(30, 0.05f), 1);
  ms = plays_to(want, 0.05f);
  CHECK(ms >= 0 && ms < 500, "steered right it pulls left with %f: %f after %d ms", want, g29_push(), ms);
  play(5);
  sp = g29_slot(0xb);
  CHECK(!sp.on || sp.v[2] == 0 || sp.v[4] == 0, "and the game's spring is out of it");
  g_test_car = car(30, -0.05f), g_test_car.rpm = 6000;
  CHECK(plays_to(-want, 0.05f) >= 0, "steered left: %f", g29_push());
  /* the pause menu: the game stops changing its effects, or goes on with a car that stands still */
  g_game.silent = 1;
  u64 from = real_us();
  while (g29_push() != 0 && real_us() - from < 1000000)
    game_frame(), usleep(16000);
  CHECK(g29_push() == 0 && real_us() - from < 400000, "the game is silent: the push ends by itself (%f)", g29_push());
  g_game.silent = 0;
  CHECK(plays_to(-want, 0.05f) >= 0, "and is back with the race");
  for (int i = 0; i < 25; i++)
    game_frame(), usleep(16000);
  CHECK(g29_push() == 0, "a car that stands still in every number: no push (%f)", g29_push());
  /* back to the game's own: what it last wanted is there, though it doesn't say it again */
  CHECK(plays_to(-want, 0.05f) >= 0, "driving on");
  set(VRSET_WHEELFORCE, 0);
  CHECK(plays_to(-30 / 255.0f, 0.02f) >= 0, "the game's own constant force is back: %f", g29_push());
  set(VRSET_WHEELFORCE, 1);
  CHECK(plays_to(-want, 0.05f) >= 0, "improved again");
  g_test_car.us = 0; /* out of the car: the menus */
  CHECK(plays_to(-30 / 255.0f, 0.02f) >= 0, "nobody drives: the game's own (%f)", g29_push());
  set(VRSET_WHEELFORCE, 0);
  CHECK(g_g29.wrong == 0, "%d packets of another shape", g_g29.wrong);
  CHECK(g_usb.opens == 0 && !g_dc_out.on && g_usb.sends == 0, "the console takes them: USB isn't touched");

  /* 4. A busy wheel gets the packet again */
  g_game.push_too = 1, g_pad.busy = 3, g_game.push = -120;
  CHECK(plays_to(120 / 255.0f, 0.03f) >= 0 && !g_dc_out.on, "busy: it comes through later (%f)", g29_push());

  /* 5. The console refuses from now on: over USB, nothing lost */
  g29_new();
  g_pad.refuses = 1;
  g_log[0] = 0;
  lib_range(900, 0);
  g_game.push = 80;
  ms = plays_to(-80 / 255.0f, 0.03f);
  CHECK(ms >= 0 && ms < 700, "refused: over USB after %d ms (%f)", ms, g29_push());
  CHECK(g_dc_out.on && g_dc_out.wheel == 0xc260046d && logged("over USB: the console refuses them") && logged("046d:c260 at /dev/ugen2.3"), "the wheel is found by its model");
  CHECK(g_g29.range == 900, "the first refused packet got there too: %d", g_g29.range);
  g_game.push = -80;
  ms = plays_to(80 / 255.0f, 0.03f);
  CHECK(ms >= 0 && ms < 90, "a change over USB: %d ms", ms);
  g_game.kerb = 60; /* a wave: a packet as often as the library gives one */
  play(5);
  int packets = g29_packets();
  from = real_us();
  play(60);
  const float rate = (float)(g29_packets() - packets) / ((float)(real_us() - from) * 1e-6f);
  CHECK(rate > 45 && rate < 140, "kerbs over USB: %.0f packets a second", rate);
  CHECK(g_dc_out.put - g_dc_out.taken < DC_OUT_RING, "none lost on the way");
  g_game.kerb = 0;

  /* 6. pulled out in the race, and in again */
  g_g29.plugged = 0;
  play(12);
  CHECK(game_frame() != 0, "the game knows that it is gone");
  g29_new();
  g_g29.plugged = 1;
  for (int i = 0; i < 200 && game_frame(); i++)
    usleep(10000);
  play(20);
  lib_range(540, 0);
  g_game.push = 100;
  CHECK(plays_to(-100 / 255.0f, 0.03f) >= 0, "in again: its forces are back (%f)", g29_push());

  /* 7. the console changes its mind (another wheel): back through it, USB let go */
  g_pad.refuses = 0;
  from = real_us();
  for (g_game.push = 40; g_dc_out.on && real_us() - from < 4000000; g_game.push = 100 - g_game.push)
    play(1);
  CHECK(!g_dc_out.on, "asked again now and then: the console takes them");
  play(10);
  CHECK(g_usb.open == 0 && g_usb.uninit > 0 && logged("wheel: let go"), "USB is let go");

  /* 8. the player wants USB (a wheel that steers and gives no force); a wheel that is there and can't be opened */
  set(VRSET_WHEELWAY, 1);
  u32 asked = g_pad.asked;
  g_game.push = 90;
  CHECK(plays_to(-90 / 255.0f, 0.03f) >= 0 && g_dc_out.on, "by hand: over USB (%f)", g29_push());
  play(5);
  g_game.push = -90;
  CHECK(plays_to(90 / 255.0f, 0.03f) >= 0 && g_pad.asked - asked <= 2, "and the console isn't asked (%u)", g_pad.asked - asked);
  set(VRSET_WHEELWAY, 0);
  g_game.push = 60;
  CHECK(plays_to(-60 / 255.0f, 0.03f) >= 0 && !g_dc_out.on, "automatic again: %f", g29_push());
  play(10);
  g_usb.no_open = 1, g_log[0] = 0;
  set(VRSET_WHEELWAY, 1);
  g_game.kerb = 60;
  play(50);
  CHECK(logged("wasn't opened for packets") && logged("no way to 046d:c260 over USB") && g_dc_out.state == DC_OUT_FAILED, "no way in: said, and the game goes on");
  g_usb.no_open = 0;
  play(15);
  g_game.kerb = 0, g_game.push = -40;
  CHECK(plays_to(40 / 255.0f, 0.04f) >= 0, "a way in after all: %f", g29_push());

  /* 9. a transfer that never ends doesn't hold the game */
  g_usb.wedged = 1;
  from = real_us();
  for (int i = 0; i < 30; i++)
    g_game.push = i & 1 ? 20 : 60, play(1);
  CHECK(real_us() - from < 900000, "the game waits for nothing: %llu ms for 30 frames", (real_us() - from) / 1000);
  g_usb.wedged = 0;
  g_game.push = 110;
  CHECK(plays_to(-110 / 255.0f, 0.03f) >= 0, "and goes on: %f", g29_push());

  /* 10. Options held on the wheel; the game is closed: no force stays */
  u8 d[0x78];
  g_pad.buttons = 8, sample(d);
  from = real_us();
  while (!g_recentres && real_us() - from < 1500000)
    dc_wheel_sample(d), usleep(16000);
  CHECK(g_recentres == 1 && real_us() - from > 900000, "Options held for a second is a recentre");
  g_pad.buttons = 0, sample(d), dc_wheel_sample(d);
  g_serving = 0;
  pthread_join(loop, 0);
  for (int i = 0; i < 100 && g_usb.open; i++)
    usleep(5000);
  pthread_mutex_lock(&g_g29.mu);
  const u8 *last = g_g29.log[(g_g29.packets + 511) % 512];
  CHECK(last[0] == 0x30 && last[1] == 0xf3 && !g_g29.slot[0].on && !g_g29.slot[1].on && !g_g29.slot[2].on, "the game is closed: every force ends (%02x %02x)", last[0], last[1]);
  CHECK(g_usb.open == 0, "and the wheel's node is closed");
  CHECK(g_g29.wrong == 0, "%d packets of another shape", g_g29.wrong);
  pthread_mutex_unlock(&g_g29.mu);
  printf("%s: %d checks of the racing wheel%s, %d failed\n", fails ? "FAIL" : "ok", checks, g_real_lib ? " with the game's own logiWheel" : "", fails);
  fflush(0);
  _exit(fails != 0);
}
