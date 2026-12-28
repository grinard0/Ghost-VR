// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Focus from code without drawing screens again: useFocus() redraws whatever calls it on every move, so only this empty
// component does.
import {useEffect} from 'react';
import {useFocus} from '@ps5-react/core';

const bridge = {focus: () => false, key: null};
const watchers = new Set();

export function FocusBridge() {
  const {focusedKey, focus} = useFocus();
  bridge.focus = focus;
  bridge.key = focusedKey;
  useEffect(() => { for (const watcher of [...watchers]) watcher(focusedKey); }, [focusedKey]);
  return null;
}

/** Focuses an element or a scope by its key; false when there's nothing there. */
export const focusKey = key => (key ? bridge.focus(key) : false);
/** The key that has focus. */
focusKey.at = () => bridge.key;
focusKey.is = key => bridge.key === key;
/** Calls back with the key each time focus moves; gives the way to stop. */
focusKey.watch = watcher => { watchers.add(watcher); return () => watchers.delete(watcher); };
