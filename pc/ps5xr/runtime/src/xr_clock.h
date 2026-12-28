/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#ifndef PS5XR_CLOCK_H
#define PS5XR_CLOCK_H
#include <stdbool.h>

/* The console starts a title with the graphics at 2230 MHz, its full clock, and puts them down to 1800, a PS4 game's,
 * once the game shows in the headset. Its driver takes 2230 again from a program that asks (core/clocks.h: the rules, and
 * whose finding it is). RESIDENT EVIL 7, 12-28, 14.23: at 2200 a frame went from 18.7 to 16.5 ms with nothing else changed.
 * ps5xr.ini clocks = 0 leaves them alone. */
void clock_start(void);     /* the first session; a thread of its own looks every 2 s */
void clock_stop(void);      /* before this module goes: the graphics back where they were */
typedef struct { bool on; unsigned was, gpu, core, again; } clock_state;
void clock_get(clock_state *out);
void clock_set(bool on);    /* the debug port */
#endif
