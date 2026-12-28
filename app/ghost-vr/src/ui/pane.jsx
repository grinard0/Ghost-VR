// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The one way something is chosen or in focus in the app's small boxes (tabs, chips, buttons, keys): a pale pane with dark
// words on it, in the palest shades of the focused game's colour, lit from above as if through the lens. In focus it has a soft halo
// around it. The boxes themselves are a quiet fill without an outline (COLOR.glass).
import {memo, useMemo, useSyncExternalStore} from 'react';
import {View} from '@ps5-react/core';
import {ambient} from './backdrop.jsx';
import {ColorFade} from './fade.jsx';
import {COLOR, ownAccent, paleOf, px} from './look.js';
import {typeOf} from '../theme.js';

const HALO = 4, PALE = 0.74;

export function usePaneColor(follow = true) {
  const {game, color} = useSyncExternalStore(ambient.subscribe, ambient.get);
  if (ownAccent() || !follow || !game) return COLOR.pane;
  const type = typeOf(game).color;
  return type !== '#ffffff' ? paleOf(type, PALE) : color ? paleOf(color, PALE) : COLOR.pane;   // PS VR2's colour is white: its cover's then
}

/** Fills its parent. `radius`: the parent's, logical px. */
export const Pane = memo(function Pane({radius = 10, focused, follow, color}) {
  const own = usePaneColor(follow), pale = color || own;
  const halo = useMemo(() => ({position: 'absolute', left: -px(HALO), top: -px(HALO), right: -px(HALO), bottom: -px(HALO), borderRadius: px(radius + HALO), borderWidth: px(HALO), borderColor: `${pale}4d`}), [radius, pale]);
  return (
    <View pointerEvents="none" className="absolute inset-0">
      {focused ? <View style={halo} /> : null}
      <ColorFade value={pale} render={c => <View className="absolute inset-0" style={{borderRadius: px(radius), backgroundGradient: {type: 'linear', angle: 180, stops: [{color: paleOf(c, 0.62)}, {color: c}]}}} />} />
    </View>
  );
});
