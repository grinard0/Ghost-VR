/* DRIVECLUB 1.28 in PS VR2, a game module of the agent's: what its parts share.
 *   dc128.c      the cameras, the field of view, the start
 *   dc128_gpu.c  the game's frames to the headset, the other eye, the HUD's panel
 *   dc128_car.c  the player's car: the triggers, the Sense controllers as a wheel
 *   dc128_wheel.c a racing wheel's forces
 *   dc128_pro.c  as on a PS4 Pro: its display's layout, more memory, the depth
 *   dc128_look.c the exposure, the texture filter, how far things are drawn
 *   dc128_cam.h, dc128_pm4.h, dc128_car.h, dc128_wheel.h, dc128_look.h   the maths and the command buffer reader, on their own for the Mac's tests
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "vr2.h"
#include "dc128_cam.h"
#include "dc128_pm4.h"
#include "dc128_sites.h"

/* the game's registers where one of its jumps came from (dc128_tramp.s CALL_C) */
struct dc_regs {
  u64 r15, r14, r13, r12, rbp, rbx, r11, r10, r9, r8, rdi, rsi, rdx, rcx, rax, flags;
};

extern struct dc_cfg g_dc; /* written by the payload before the game starts */

/* what the game draws */
#ifndef DC_W /* (the Mac's tests draw smaller ones too) */
#define DC_W 1920u
#define DC_H 1080u
#endif
static inline u32 dc_wide(void) { return g_dc.shape ? g_dc.shape & 0xffff : DC_W; }
static inline u32 dc_high(void) { return g_dc.shape ? g_dc.shape >> 16 : DC_H; }

static inline int dc_on(void) { return tgovr_hdr.module == MODULE_DC128 && g_dc.on; }

/* ---- a short lock: the game's threads and ours, a few instructions each ---- */
static inline void dc_lock(volatile u32 *l) {
  while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE))
#ifdef __x86_64__
    __builtin_ia32_pause();
#else
    ;
#endif
}
static inline void dc_unlock(volatile u32 *l) { __atomic_store_n(l, 0, __ATOMIC_RELEASE); }

/* ---- dc128.c ---- */
int dc_calls(struct dc_call out[DC_CALLS]);     /* the cameras set lately; 0: none in the last half second */
void dc_view_of(struct dc_view *v);             /* half the picture's extents each eye is drawn with */
void dc_delay_seen(u64 pose_us, u64 handed_us); /* a frame's head was read then and it is on its way now */
void dc_game_tick(u64 now);                     /* once a frame, from our frame thread */
int dc_thread(void *(*fn)(void *), size_t stack, const char *name);
void dc_close(const char *why); /* the game closes itself, before a graphics chip that waits for nothing hangs the console */
void dc_threads(void);                          /* both our threads, once: at the game's first frame */
int dc_in_car(u64 now);                         /* a camera of ours was drawn lately */

/* ---- dc128_car.c ---- */
struct dc_car;
void dc_car_of(struct dc_car *out);             /* the car as the game last had it */
enum { DC_RACING, DC_REPLAY, DC_AFTER }; /* a race, its preparation and any menu over it; a replay; its results and the film behind them */
int dc_race_part(void);
void dc_steer(u8 *pad, u64 now);                /* a pad sample: steered by the hands, when the player wants that */

/* ---- dc128_wheel.c ---- */
int dc_wheel_handle(s32 h);                     /* a racing wheel's, opened by the game's wheel libraries */
void dc_wheel_closed(s32 h);
void dc_wheel_sample(const u8 *pad);            /* one of its samples, as the console gave it */

/* ---- dc128_look.c ---- */
/* how bright a frame is, in DC_METER_W x DC_METER_H places, where its camera and the car look (dc128_look.h); eye -1: both */
void dc_metered(const float *lum, int pitch, const struct dc_view *v, const float *axes, const float *car, int eye, u64 now);
void dc_look_log(void);

/* ---- dc128_pro.c ---- */
struct dc_depth;
void dc_pro_depth(struct dc_depth *o);          /* the scene's depth, as the game said lately */
void dc_pro_tick(u64 now, int (*mapped)(u64 at, u32 n, s32 prot)); /* once a frame, until its shaders have the size */

/* ---- dc128_gpu.c ---- */
int dc_gpu_memory(void);                        /* at the start: what the game's commands are read into */
int dc_gpu_start(void);                         /* our frame thread */
int dc128_frame(struct vr_frame *f);            /* the VR thread, before a frame is composed: the other eye; -1: drop it */
/* the HUD in one eye's picture, for the compositor: 0 none, 1 colours blended in light, 2 as they are */
int dc128_panel(const struct vr_frame *f, int eye, u32 tsharp[8], u32 sampler[4], float row[3][4]);
int dc_recording(void);                         /* one was asked for and isn't there yet */
void dc_record_next(void);                      /* checks: the next frame of the game's is recorded */
