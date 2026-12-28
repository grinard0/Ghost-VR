// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Customize Home: every row Home can have. Cross shows or hides one; Square picks it up, Up and Down carry it, Square or
// Cross puts it down. The small Home on the right follows each change.
import {memo, useCallback, useMemo, useRef, useState} from 'react';
import {View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {Button, COLOR, CONTENT_X, Icon, Shade, Switch, px, soft} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {HintBar} from '../../ui.jsx';
import {cue, sound} from '../../sounds.js';
import {rowOf, rowOrder, setRowOrder} from '../data/homerows.js';

const LIST_W = 560, LINE_H = 46;
const SHAPES = {games: [18, 27, 11], mods: [38, 22, 6], makers: [30, 18, 7], genres: [30, 17, 7]};   // a box in the small Home: width, height, how many

const Line = memo(function Line({one, held, first, last, onFlip, onGrab, onCarry, onFocus, autoFocus}) {
  const [focused, setFocused] = useState(false);
  const row = rowOf(one.key), name = `czrow:${one.key}`;
  return (
    <View className="relative" style={{height: px(LINE_H)}}>
      {held ? <View focusKey="czrow^" focusable className="absolute left-0 right-0 top-0 h-[2px]" onFocus={() => onCarry(one.key, -1)} /> : null}
      <View focusKey={name} autoFocus={autoFocus} onPress={() => (held ? onGrab(one.key) : onFlip(one.key))} nextFocusUp={held ? 'czrow^' : undefined} nextFocusDown={held ? 'czrow_' : undefined}
        nextFocusLeft={held ? name : undefined} nextFocusRight={held ? name : undefined}
        onFocus={() => { setFocused(true); onFocus(one.key); }} onBlur={() => setFocused(false)}
        className="flex-row items-center px-[14px] gap-[13px] rounded-xl border-2" style={{height: px(LINE_H), marginLeft: held ? px(14) : 0, ...soft(focused, held ? row.color : COLOR.pane), opacity: one.on || focused ? 1 : 0.6}}>
        <Icon name={held ? 'sort' : 'rows'} size={17} color={held ? row.color : COLOR.muted} />
        <View className="w-[9px] h-[9px] rounded-full" style={{backgroundColor: row.color}} />
        <Text numberOfLines={1} className="flex-1 font-semi text-[16px] text-snow">{row.title}</Text>
        {held ? (
          <View className="flex-row gap-[8px]">
            <View style={{transform: [{rotate: '-90deg'}]}}><Icon name="chevron" size={14} color={first ? `${COLOR.muted}55` : COLOR.snow} /></View>
            <View style={{transform: [{rotate: '90deg'}]}}><Icon name="chevron" size={14} color={last ? `${COLOR.muted}55` : COLOR.snow} /></View>
          </View>
        ) : <Switch on={one.on} />}
      </View>
      {held ? <View focusKey="czrow_" focusable className="absolute left-0 right-0 bottom-0 h-[2px]" onFocus={() => onCarry(one.key, 1)} /> : null}
    </View>
  );
});

/** Home in small: its top, and the rows that are on in their order. */
const Small = memo(function Small({order, at}) {
  const on = order.filter(one => one.on), index = Math.max(0, on.findIndex(one => one.key === at)), from = Math.max(0, Math.min(index - 2, on.length - 7));
  return (
    <View className="overflow-hidden rounded-2xl p-[16px] gap-[9px]" style={{width: px(400), height: px(470), backgroundColor: `${COLOR.ink}d9`}}>
      {from === 0 ? (
        <View className="h-[74px] rounded-lg p-[10px] gap-[6px] justify-end" style={{backgroundGradient: {type: 'linear', angle: 90, stops: [{color: `${COLOR.accent}59`}, {color: `${COLOR.accentHi}14`}]}}}>
          <View className="w-[120px] h-[9px] rounded-full bg-white/60" /><View className="flex-row gap-[6px]"><View className="w-[44px] h-[11px] rounded" style={{backgroundColor: COLOR.accent}} /><View className="w-[44px] h-[11px] rounded bg-white/20" /></View>
        </View>) : null}
      {on.slice(from, from + 8).map(one => {
        const row = rowOf(one.key), [w, h, n] = SHAPES[row.kind], here = one.key === at;
        return (
          <View key={one.key} className="gap-[4px]" style={{opacity: here ? 1 : 0.55}}>
            <Text numberOfLines={1} className="font-semi text-[11px]" style={{color: here ? COLOR.snow : COLOR.soft}}>{row.title}</Text>
            <View className="flex-row gap-[4px]">{Array.from({length: n}, (_, i) => <View key={i} style={{width: px(w * 1.35), height: px(h * 1.35), borderRadius: px(3), backgroundColor: here ? row.color : `${row.color}73`}} />)}</View>
          </View>
        );
      })}
    </View>
  );
});

export const CustomizeScreen = memo(function CustomizeScreen({covered}) {
  const nav = useNav();
  const [order, setOrder] = useState(rowOrder);
  const [held, setHeld] = useState(null);
  const [at, setAt] = useState(order[0].key);
  const now = useRef({});
  now.current = {order, held, at};
  const keep = useCallback(next => { setOrder(next); setRowOrder(next); }, []);
  const flip = useCallback(key => {
    const next = now.current.order.map(one => (one.key === key ? {...one, on: !one.on} : one));
    cue(next.find(one => one.key === key).on ? 'on' : 'off');
    keep(next);
  }, [keep]);
  const grab = useCallback(key => { const lift = now.current.held !== key; cue(lift ? 'grab' : 'drop'); setHeld(lift ? key : null); }, []);
  const carry = useCallback((key, by) => {
    const next = [...now.current.order], from = next.findIndex(one => one.key === key), to = from + by;
    if (to < 0 || to >= next.length) cue('error');
    else { next.splice(to, 0, ...next.splice(from, 1)); cue('row'); keep(next); }
    focusKey(`czrow:${key}`);
  }, [keep]);
  const reset = useCallback(() => { cue('filter'); setHeld(null); const next = rowOrder([]); keep(next); }, [keep]);
  const close = useCallback(() => { if (now.current.held) { sound('drop'); setHeld(null); return true; } nav.pop(); return true; }, [nav]);
  const onAction = useCallback(action => {
    if (action !== 'square') return false;
    if (focusKey.at()?.startsWith('czrow')) { const lift = !now.current.held; sound(lift ? 'grab' : 'drop'); setHeld(lift ? now.current.at : null); }
    return true;
  }, []);
  const on = useMemo(() => order.filter(one => one.on).length, [order]);
  return (
    <FocusScope autoFocus trap focusKey="customize" inert={covered} onBack={close} onAction={onAction}>
      <Shade kind="list" />
      <View className="absolute flex-row items-end gap-[14px]" style={{left: px(CONTENT_X), top: px(40)}}>
        <Text className="font-heavy text-[26px] text-snow">Customize Home</Text>
        <Text className="font-semi text-[15px] text-muted mb-[5px]">{`${on} rows`}</Text>
      </View>
      <ScrollView className="absolute bottom-0" style={{left: px(CONTENT_X), top: px(92), width: px(LIST_W + 6)}} revealInsets={{top: 90, bottom: 130}}>
        <View className="gap-[5px] pb-[90px]" style={{width: px(LIST_W)}}>
          {order.map((one, i) => <Line key={one.key} one={one} held={held === one.key} first={i === 0} last={i === order.length - 1} autoFocus={i === 0} onFlip={flip} onGrab={grab} onCarry={carry} onFocus={setAt} />)}
          <View className="flex-row mt-[8px]"><Button icon="refresh" label="As it came" onPress={reset} focusKey="customize-reset" /></View>
        </View>
      </ScrollView>
      <View className="absolute" style={{left: px(CONTENT_X + LIST_W + 70), top: px(92)}} pointerEvents="none"><Small order={order} at={at} /></View>
      <HintBar items={held ? [['square', 'Put down']] : [['cross', 'Show or hide'], ['square', 'Pick up'], ['circle', 'Back']]} />
    </FocusScope>
  );
});
