// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A value screens can follow without drawing again themselves: the focused game, the letter jumped to.
import {useSyncExternalStore} from 'react';

export function createStore(initial) {
  let value = initial;
  const listeners = new Set();
  return {
    get: () => value,
    set(next) { if (next === value) return; value = next; for (const listener of [...listeners]) listener(); },
    subscribe(listener) { listeners.add(listener); return () => listeners.delete(listener); },
  };
}
export const useStore = store => useSyncExternalStore(store.subscribe, store.get);
