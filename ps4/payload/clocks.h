/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
int clocks_tick(int on); /* every 2 s while a game runs; on: its setting. 1, once: the console keeps to its usual ones */
void clocks_end(void);    /* the game is gone, or another TGOVR takes over */
