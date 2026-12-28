/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <sys/types.h>
/* This game runs as on a PS4 Pro: 1, 0, or -1 when the console doesn't say. */
int pro_is(pid_t pid);
/* The mark of a start that was cut short is taken off again (when TGOVR starts, and before each game). */
void pro_heal(void);
/* A game that has only just started is closed and started again as on a PS4 Pro. 1: it was closed, so the one that comes
 * next is another process; 0: it goes on as it is. */
int pro_restart(pid_t pid, const char *tid);
/* This process was started by pro_restart, with the mark in the list. */
int pro_ours(pid_t pid);
/* It is closed, and played as on a PS4 until TGOVR is loaded anew. */
void pro_close(pid_t pid, const char *tid);
