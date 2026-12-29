/* The performance view (core/perf.h) inside PS5XR: what each frame measured, the console's sensors and the view's own
 * panel. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "perf.h"
#include "psvr2.h"
#include "xr_cost.h"

/* one composed frame, with the numbers of the one before it (ms; < 0: not measured) */
typedef struct {
    uint64_t now_us, shown; /* shown: pictures the headset got since the start, 0 = not counted */
    float hz, game_gpu, our_gpu, game_cpu;
    int game_w, game_h, out_w, out_h;
} perf_measured;

void perf_start(void); /* a session's output starts */
void perf_stop(void);  /* it ends: the sensors' thread is gone when this returns */
void perf_controllers(const psvr2_controller c[2]); /* both hands: is one held upside down? */
void perf_frame(const perf_measured *m);            /* once a frame that has a picture */
void perf_made(unsigned pictures);                  /* pictures Ghost VR put between the game's (xr_vulkan.c) */
void perf_made_off(const char *what);               /* made pictures asked for and off this run: the view's word for them */
int perf_level(void);                               /* PRF_OFF, PRF_FPS or PRF_ALL: what is to be seen now */
const char *perf_strip(void);                       /* its one line for the open menu, "" without the view */
void perf_look(prf_numbers *out);                   /* the numbers it shows */
bool perf_new(void);                                /* the numbers changed since the last perf_draw */
int perf_rows(void);                                /* how high its picture is now */
int perf_draw(uint8_t *rgba, int pitch);            /* the picture; back: perf_rows() */

/* Where a frame's time goes (xr_cost.h), in the log 20 s after a session's output starts and every minute from there:
 * cost_at at a call's start and end (FC_WAIT_IN ...), on the thread that makes it; cost_add in xrEndFrame what it spent
 * handing work to the GPU (FC_HAND) and waiting for it (FC_GPU); cost_behind how long the GPU was still at the game's. */
void cost_at(int point);
void cost_add(int what, uint64_t us);
void cost_behind(float ms);
extern unsigned cost_first_s, cost_every_s;

/* The console's temperatures, clock and (power: also) power. xr_sensors.c on the console; nothing elsewhere. */
void perf_sensors(prf_sensors *out, bool power);
