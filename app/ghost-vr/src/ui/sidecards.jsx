// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The list down a screen's left side: its groups as soft cards, each line with a tile in its own colour, its name and what it is
// set to now. One pane glides from line to line, across the cards; with the focus elsewhere it stays as a quiet box. The
// lines share out the height there is, so the whole list is always in sight.
import {memo, useCallback, useRef, useState} from 'react';
import {View, Text, motion, transitions} from '@ps5-react/core';
import {COLOR, Icon, px, unit} from './kit.jsx';
import {PANE_INK, view} from './look.js';
import {inkOn} from '../theme.js';
import {Pane} from './pane.jsx';
import {focusKey} from './focus.jsx';

const PAD = 5, BETWEEN = 10, TALLEST = 52, RADIUS = 12, TILE = 30;
export const SIDE_W = 262;

const Line = memo(function Line({item, value, name, height, selected, focused, onFocused, entry}) {
  const ink = focused ? PANE_INK : selected ? COLOR.snow : COLOR.soft;
  return (
    <View focusKey={name} nextFocusRight={entry} onPress={() => (entry ? focusKey(entry) : null)} onFocus={() => onFocused(item.key, true)} onBlur={() => onFocused(item.key, false)}
      className="flex-row items-center px-[10px] gap-[12px]" style={{height: px(height)}}>
      <View className="items-center justify-center rounded-[9px]" style={{width: px(TILE), height: px(TILE), backgroundColor: focused ? item.color : `${item.color}${selected ? '4d' : '2b'}`}}>
        <Icon name={item.icon} size={17} color={focused ? inkOn(item.color) : item.color} />
      </View>
      <View className="flex-1">
        <Text numberOfLines={1} className="font-semi text-[15px] leading-[19px]" style={{color: ink}}>{item.label}</Text>
        {value ? <Text numberOfLines={1} className="font-mid text-[12px] leading-[16px]" style={{color: focused ? `${PANE_INK}b3` : COLOR.muted}}>{value}</Text> : null}
      </View>
    </View>
  );
});

/**
 * groups: [[{key, label, icon, color}]]; values: {key: what it's set to}; `prefix` begins the focus keys; `room` the
 * height there is; `entry` the first line beside the list, where Right and Cross lead.
 */
export const SideCards = memo(function SideCards({groups, values, selected, onPick, prefix, entry, room = view.h}) {
  const [focused, setFocused] = useState(null);
  const lines = groups.flat(), rest = groups.length * 2 * PAD + (groups.length - 1) * BETWEEN;
  const height = Math.min(TALLEST, Math.floor((room - rest) / lines.length));
  const now = useRef(null);
  now.current = {selected, onPick};
  const onFocused = useCallback((key, on) => {
    setFocused(at => (on ? key : at === key ? null : at));
    if (on && key !== now.current.selected) now.current.onPick(key);
  }, []);
  const at = lines.findIndex(item => item.key === selected), card = groups.findIndex(group => group.some(item => item.key === selected));
  const y = at * height + PAD + card * (2 * PAD + BETWEEN);
  return (
    <View className="relative" style={{width: px(SIDE_W), gap: px(BETWEEN)}}>
      {groups.map(group => <View key={group[0].key} className="rounded-2xl" style={{height: px(group.length * height + 2 * PAD), backgroundColor: COLOR.glass}} />)}
      <motion.View className="absolute top-0" pointerEvents="none" initial={false} animate={{y: unit(y)}} transition={transitions.focus} style={{left: px(PAD), width: px(SIDE_W - 2 * PAD), height: px(height)}}>
        {focused ? <Pane radius={RADIUS} focused follow={false} /> : <View className="absolute inset-0" style={{borderRadius: px(RADIUS), backgroundColor: COLOR.glassHi}} />}
      </motion.View>
      <View className="absolute inset-0" style={{gap: px(BETWEEN)}}>
        {groups.map(group => (
          <View key={group[0].key} style={{padding: px(PAD)}}>
            {group.map(item => <Line key={item.key} item={item} value={values[item.key]} name={`${prefix}:${item.key}`} height={height} selected={item.key === selected}
              focused={focused === item.key} onFocused={onFocused} entry={item.key === selected ? entry : undefined} />)}
          </View>
        ))}
      </View>
    </View>
  );
});
