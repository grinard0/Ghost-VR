// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A button that keeps doing its thing while it's held, faster as it goes on. The engine tells of a press once and never of
// a release, so the pad is asked. Used for deleting text with Square.
import {Controller} from '@ps5-react/core';

const FIRST_MS = 380, POLL_MS = 16;
/** The wait before the next step, after `steps` of them. */
export const pace = steps => (steps < 4 ? 110 : steps < 12 ? 70 : 40);

/** Runs step() again and again while `button` is down; step returns false when there's nothing left. Gives a stop(). */
export function whileHeld(button, step, {held = () => Controller.getState().buttons.includes(button), now = Date.now,
  every = setInterval, clear = clearInterval} = {}) {
  let next = now() + FIRST_MS, steps = 0;
  const id = every(() => {
    if (!held()) { clear(id); return; }
    if (now() < next) return;
    if (step() === false) { clear(id); return; }
    next = now() + pace(steps++);
  }, POLL_MS);
  return () => clear(id);
}
