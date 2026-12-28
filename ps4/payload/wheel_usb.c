/* Force packets to a racing wheel over USB.
 *
 * The way is VIVR's (thenayr/vivr 7c79aeb, native/auto/wheel_usb.inc, GPL-3.0), which had it from OmniPad-PS5: FreeBSD's
 * usbfs calls on /dev/ugenB.A, the wheel's HID interface and its interrupt OUT endpoint alone. The console's own driver
 * keeps the wheel and goes on reading it; nothing is detached. It was seen to work on a console of 13.60 with a Logitech
 * G29 (046d:c260), whose packets are the ones a PS4 game gives libScePad: report 0x30, then Logitech's own commands.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "wheel_usb.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <dev/usb/usb.h>
#include <dev/usb/usb_ioctl.h>

#ifndef WHEEL_LOOK_MS
#define WHEEL_LOOK_MS 2000 /* between two looks for the wheel */
#endif
#define SEND_MS 200u
#define LOOKS 5 /* this many looks without the wheel, or a way into it: failed (the looking goes on) */

void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
#define QUEUE 64u
static struct {
  int runs, want, state;
  uint32_t wheel;
  unsigned put, got; /* packets, in all */
  uint8_t len[QUEUE], packet[QUEUE][WHEEL_PACKET];
} g_q;

/* the thread's alone */
static struct {
  int fd, out, open, looks;
  uint32_t model;
  char path[24];
  struct usb_fs_endpoint ep[1];
  void *frame[1];
  uint32_t length[1];
  uint8_t bytes[WHEEL_PACKET];
} g_dev = {.fd = -1, .out = -1};

static void dev_close(void) {
  if (g_dev.fd >= 0) {
    if (g_dev.open) {
      struct usb_fs_uninit u;
      memset(&u, 0, sizeof u);
      ioctl(g_dev.fd, USB_FS_UNINIT, &u);
    }
    close(g_dev.fd);
  }
  g_dev.fd = g_dev.out = -1, g_dev.open = 0;
}

/* A HID interface's interrupt OUT endpoint in a configuration's descriptors, or -1. */
static int endpoint_of(const uint8_t *d, int n) {
  int hid = 0;
  for (int i = 0; i + 2 <= n && d[i] >= 2 && i + d[i] <= n; i += d[i]) {
    if (d[i + 1] == 4 && d[i] >= 9) /* an interface */
      hid = d[i + 5] == 3;
    else if (d[i + 1] == 5 && d[i] >= 7 && hid && !(d[i + 2] & 0x80) && (d[i + 3] & 3) == 3)
      return d[i + 2];
  }
  return -1;
}
static int out_endpoint(int fd) {
  uint8_t cfg[1024];
  struct usb_gen_descriptor g;
  memset(&g, 0, sizeof g);
  memset(cfg, 0, sizeof cfg);
  g.ugd_data = cfg, g.ugd_maxlen = sizeof cfg;
  g.ugd_config_index = USB_UNCONFIG_INDEX; /* the one it is in */
  if (ioctl(fd, USB_GET_FULL_DESC, &g) != 0)
    return -1;
  int n = cfg[2] | cfg[3] << 8;
  return endpoint_of(cfg, n < (int)sizeof cfg ? n : (int)sizeof cfg);
}

/* A model the game's own two wheel libraries drive: Logitech's wheels, and Thrustmaster's. */
static int a_wheel(uint32_t model) {
  return ((model & 0xffff) == 0x046d && model >> 24 == 0xc2) || (model & 0xffff) == 0x044f;
}

/* the wheel's node, opened: the very model, else another wheel. 0: found */
static int dev_find(uint32_t want) {
  int refused = 0;
  for (int exact = want != 0; exact >= 0; exact--)
    for (int bus = 0; bus <= 5; bus++)
      for (int at = 1; at <= 20; at++) {
        char path[24];
        snprintf(path, sizeof path, "/dev/ugen%d.%d", bus, at);
        const int fd = open(path, O_RDWR | O_NONBLOCK);
        if (fd < 0) {
          refused = errno != ENOENT && errno != ENXIO ? errno : refused;
          continue;
        }
        struct usb_device_descriptor dd;
        memset(&dd, 0, sizeof dd);
        if (ioctl(fd, USB_GET_DEVICE_DESC, &dd) == 0) {
          const uint32_t model = (uint32_t)UGETW(dd.idVendor) | (uint32_t)UGETW(dd.idProduct) << 16;
          const int out = (exact ? model == want : a_wheel(model)) ? out_endpoint(fd) : -1;
          if (out >= 0) {
            g_dev.fd = fd, g_dev.out = out, g_dev.model = model;
            snprintf(g_dev.path, sizeof g_dev.path, "%s", path);
            return 0;
          }
        }
        close(fd);
      }
  return refused ? refused : ENODEV;
}

static int dev_open(void) {
  struct usb_fs_init init;
  struct usb_fs_open o;
  memset(g_dev.ep, 0, sizeof g_dev.ep);
  memset(&init, 0, sizeof init);
  memset(&o, 0, sizeof o);
  init.pEndpoints = g_dev.ep, init.ep_index_max = 1;
  if (ioctl(g_dev.fd, USB_FS_INIT, &init) != 0)
    return errno;
  g_dev.open = 1;
  o.max_bufsize = sizeof g_dev.bytes, o.max_frames = 1, o.ep_index = 0, o.ep_no = (uint8_t)g_dev.out;
  if (ioctl(g_dev.fd, USB_FS_OPEN, &o) != 0)
    return errno;
  g_dev.frame[0] = g_dev.bytes;
  g_dev.ep[0].ppBuffer = g_dev.frame, g_dev.ep[0].pLength = g_dev.length;
  g_dev.ep[0].nFrames = 1, g_dev.ep[0].flags = USB_FS_FLAG_SINGLE_SHORT_OK;
  return 0;
}

/* 0: the wheel took it; else the transfer's own status, or -errno */
static int dev_send(const uint8_t *packet, unsigned len) {
  struct usb_fs_start s;
  memset(&s, 0, sizeof s);
  memcpy(g_dev.bytes, packet, len);
  g_dev.length[0] = len;
  g_dev.ep[0].timeout = SEND_MS, g_dev.ep[0].status = -1;
  if (ioctl(g_dev.fd, USB_FS_START, &s) != 0)
    return -errno;
  for (unsigned waited = 0; waited < SEND_MS + 40; waited++) {
    struct usb_fs_complete c;
    memset(&c, 0, sizeof c);
    if (ioctl(g_dev.fd, USB_FS_COMPLETE, &c) == 0)
      return g_dev.ep[0].status;
    if (errno != EBUSY)
      return -errno;
    usleep(1000);
  }
  struct usb_fs_stop st;
  memset(&st, 0, sizeof st);
  ioctl(g_dev.fd, USB_FS_STOP, &st);
  return -ETIMEDOUT;
}

static void state(int now) {
  pthread_mutex_lock(&g_mu);
  g_q.state = now;
  pthread_mutex_unlock(&g_mu);
}

static void look(uint32_t want) {
  int rc = dev_find(want);
  if (rc == 0 && (rc = dev_open()) != 0) {
    if (g_dev.looks < LOOKS)
      say("wheel: %s (%04x:%04x) wasn't opened for packets: error %d", g_dev.path, g_dev.model & 0xffff, g_dev.model >> 16, rc);
    dev_close();
  }
  if (rc == 0) {
    say("wheel: %04x:%04x at %s, endpoint 0x%02x: its forces go over USB", g_dev.model & 0xffff, g_dev.model >> 16, g_dev.path, g_dev.out);
    g_dev.looks = 0;
    state(WHEEL_SENDS);
    return;
  }
  if (g_dev.looks < LOOKS && ++g_dev.looks == LOOKS) {
    say("wheel: no way to %04x:%04x over USB (error %d); still looking", want & 0xffff, want >> 16, rc);
    state(WHEEL_FAILED);
  }
}

static void until(struct timespec *t, unsigned ms) {
  clock_gettime(CLOCK_REALTIME, t);
  t->tv_nsec += (long)(ms % 1000) * 1000000, t->tv_sec += ms / 1000;
  if (t->tv_nsec >= 1000000000)
    t->tv_nsec -= 1000000000, t->tv_sec++;
}

static void *wheel_thread(void *arg) {
  (void)arg;
  unsigned bad = 0, sent = 0;
  int looked = 0;
  pthread_mutex_lock(&g_mu);
  for (;;) {
    if (!g_q.want) {
      if (g_dev.fd >= 0) {
        g_q.got = g_q.put;
        pthread_mutex_unlock(&g_mu);
        if ((g_dev.model & 0xffff) == 0x046d) { /* Logitech's command that ends every force */
          static const uint8_t STOP[32] = {0x30, 0xf3};
          dev_send(STOP, sizeof STOP);
        }
        say("wheel: let go after %u packets", sent);
        dev_close();
        pthread_mutex_lock(&g_mu);
        continue;
      }
      g_q.state = WHEEL_LOOKS, g_dev.looks = 0, looked = 0, sent = 0;
      pthread_cond_wait(&g_cv, &g_mu);
      continue;
    }
    if (g_dev.fd < 0) {
      const uint32_t want = g_q.wheel;
      if (!looked) {
        looked = 1;
        pthread_mutex_unlock(&g_mu);
        look(want);
        pthread_mutex_lock(&g_mu);
        continue;
      }
      struct timespec t;
      until(&t, WHEEL_LOOK_MS);
      while (g_q.want && pthread_cond_timedwait(&g_cv, &g_mu, &t) == 0) /* packets for a wheel that isn't there */
        ;
      looked = 0;
      if (g_q.put - g_q.got > 8) /* old forces are of no use; the first packets set the wheel up */
        g_q.got = g_q.put - 8;
      continue;
    }
    if (g_q.got == g_q.put) {
      pthread_cond_wait(&g_cv, &g_mu);
      continue;
    }
    uint8_t packet[WHEEL_PACKET];
    const unsigned at = g_q.got++ % QUEUE, len = g_q.len[at];
    memcpy(packet, g_q.packet[at], len);
    pthread_mutex_unlock(&g_mu);
    const int rc = dev_send(packet, len);
    if (rc == 0) {
      bad = 0, sent++;
    } else if (rc == -ENXIO || rc == -ENODEV || rc == -EBADF || ++bad >= 5) {
      say("wheel: %s doesn't take packets (%d): it is looked for again", g_dev.path, rc);
      dev_close();
      bad = 0, looked = 0;
      state(WHEEL_LOOKS);
    }
    pthread_mutex_lock(&g_mu);
  }
  return NULL;
}

static void wanted(uint32_t wheel) { /* the lock is held */
  g_q.want = 1;
  if (wheel)
    g_q.wheel = wheel;
  if (!g_q.runs) {
    pthread_t t;
    g_q.runs = pthread_create(&t, NULL, wheel_thread, NULL) == 0;
    if (g_q.runs)
      pthread_detach(t);
    else
      g_q.state = WHEEL_FAILED;
  }
}
void wheel_usb_want(uint32_t wheel) {
  pthread_mutex_lock(&g_mu);
  if (!g_q.want || (wheel && wheel != g_q.wheel)) {
    wanted(wheel);
    pthread_cond_signal(&g_cv);
  }
  pthread_mutex_unlock(&g_mu);
}
void wheel_usb_give(uint32_t wheel, const uint8_t *packet, unsigned len) {
  if (!len || len > WHEEL_PACKET)
    return;
  pthread_mutex_lock(&g_mu);
  wanted(wheel);
  if (g_q.put - g_q.got >= QUEUE)
    g_q.got = g_q.put - QUEUE + 1; /* the oldest goes */
  g_q.len[g_q.put % QUEUE] = (uint8_t)len;
  memcpy(g_q.packet[g_q.put % QUEUE], packet, len);
  g_q.put++;
  pthread_cond_signal(&g_cv);
  pthread_mutex_unlock(&g_mu);
}
int wheel_usb_state(void) {
  pthread_mutex_lock(&g_mu);
  const int s = g_q.state;
  pthread_mutex_unlock(&g_mu);
  return s;
}
void wheel_usb_end(void) {
  pthread_mutex_lock(&g_mu);
  if (g_q.want) {
    g_q.want = 0, g_q.wheel = 0;
    pthread_cond_signal(&g_cv);
  }
  pthread_mutex_unlock(&g_mu);
}
