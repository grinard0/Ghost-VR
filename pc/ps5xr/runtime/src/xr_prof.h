/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#ifndef PS5XR_PROF_H
#define PS5XR_PROF_H
#include <stddef.h>
#include <stdint.h>

/* Where a game's thread really is, for the debug port's `prof` (a console run's stand-in only). Reading a running thread
 * from outside shows its last way into the kernel and nothing since; here a signal stops it for a moment, `hz` times a
 * second, and the handler writes down the program counter and the top of the Windows stack it was on. */
enum { PROF_WAIT = 0,   /* the thread that calls xrWaitFrame: the game's own */
       PROF_END = 1,    /* the one that calls xrEndFrame: the one that draws */
       PROF_THREADS = 2,
       PROF_STACK = 60 };

typedef struct {
    uint64_t t_us, pc, sp;       /* where it was */
    uint64_t call_pc, call_sp;   /* inside a system call or a Unix call: the Windows code that made it, else 0 */
    uint64_t rax;
    uint64_t stack[PROF_STACK];  /* from call_sp (or sp) up; 0 past the stack's end */
} prof_sample;

uint64_t prof_frame(uint64_t sp, uint64_t last, uint64_t limit, uint64_t base); /* Wine's call frame between the two, or 0 */
void prof_here(int which);       /* called by that thread, each frame */
/* Samples `which` for ms milliseconds; the samples (to free) and how many, or NULL with *why. */
prof_sample *prof_run(int which, unsigned hz, unsigned ms, size_t *n, const char **why);
#endif
