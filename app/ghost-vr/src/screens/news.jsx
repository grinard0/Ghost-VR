// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What's new: the versions on the left, and what the one in focus changed beside them, a heading at a time.
import {memo, useCallback, useEffect, useRef, useState} from 'react';
import {View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {COLOR, CONTENT_X, Icon, Shade, Spinner, px, soft} from '../ui/kit.jsx';
import {Pane} from '../ui/pane.jsx';
import {PANE_INK} from '../ui/look.js';
import {Empty} from '../ui/empty.jsx';
import {Prose} from '../ui/prose.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {HintBar} from '../../ui.jsx';
import {news, refreshNews} from '../data/news.js';
import {isNewer} from '../data/update.js';
import {VERSION} from '../version.js';

const TOP = 48, RAIL_W = 230;

export function dayText(day) {
  const [year, month, date] = day.split('-').map(Number);
  return month ? `${date} ${['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'][month - 1]} ${year}` : '';
}

const Version = memo(function Version({one, selected, onPick, autoFocus}) {
  const [focused, setFocused] = useState(false);
  const running = one.version === VERSION, coming = isNewer(one.version, VERSION);
  return (
    <View focusKey={`news:${one.version}`} autoFocus={autoFocus} nextFocusRight="news:part:0" onPress={() => focusKey('news:part:0')} onFocus={() => { setFocused(true); onPick(one.version); }} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[52px] px-[14px] gap-[10px] rounded-xl" style={{backgroundColor: selected && !focused ? COLOR.glass : 'transparent'}}>
      {focused ? <Pane radius={12} focused follow={false} /> : null}
      <View className="flex-1">
        <Text className="font-heavy text-[17px]" style={{color: focused ? PANE_INK : selected ? COLOR.snow : COLOR.soft}}>{one.version}</Text>
        <Text className="font-mid text-[12px]" style={{color: focused ? `${PANE_INK}b3` : COLOR.muted}}>{dayText(one.day)}</Text>
      </View>
      {running ? <Icon name="check" size={16} color={focused ? PANE_INK : '#4cc38a'} /> : coming ? <Icon name="download" size={16} color={focused ? PANE_INK : COLOR.accentHi} /> : null}
    </View>
  );
});

const Part = memo(function Part({part, index, width, side}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusKey={`news:part:${index}`} focusable nextFocusLeft={side} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="p-[18px] gap-[9px] rounded-2xl border-2" style={{width: px(width), ...soft(focused)}}>
      {part.title ? <Text className="font-heavy text-[17px] text-snow">{part.title}</Text> : null}
      {part.lines.map((line, i) => (
        <View key={i} className="flex-row gap-[10px]">
          {line.point ? <View className="w-[5px] h-[5px] rounded-full mt-[9px]" style={{backgroundColor: COLOR.accentHi}} /> : null}
          <Prose text={line.text} />
        </View>
      ))}
    </View>
  );
});

export const NewsScreen = memo(function NewsScreen({params, covered}) {
  const nav = useNav();
  const [all, setAll] = useState(news);
  const [asked, setAsked] = useState(false);
  const alive = useRef(true);
  const [picked, setPicked] = useState(null);
  const startOf = list => (list.find(one => one.version === params.version) || list.find(one => one.version === VERSION) || list[0])?.version;
  const first = startOf(all), now = useRef({});
  now.current = {first, picked};
  useEffect(() => {
    refreshNews().then(next => {
      if (!alive.current) return;
      const {first: was, picked: on} = now.current, start = startOf(next);
      setAll(next);
      setAsked(true);
      // notes that weren't here yet when the page opened: they get the focus if it's still where it began
      if (was && start !== was && (!on || on === was)) setTimeout(() => { if (alive.current && focusKey.is(`news:${was}`)) focusKey(`news:${start}`); }, 60);
    });
    return () => { alive.current = false; };
  }, []); // eslint-disable-line react-hooks/exhaustive-deps
  const at = all.find(one => one.version === (picked || first)) || all[0];
  const pick = useCallback(version => setPicked(version), []);
  const close = useCallback(() => { nav.pop(); return true; }, [nav]);
  const width = 760, x = CONTENT_X + RAIL_W + 28, side = `news:${at?.version}`;
  return (
    <FocusScope autoFocus trap focusKey="news" inert={covered} onBack={close}>
      <Shade kind="list" />
      <Text className="absolute font-heavy text-[26px] text-snow" style={{left: px(CONTENT_X), top: px(TOP)}}>What’s new</Text>
      {all.length ? (
        <>
          <FocusScope focusKey="news-rail">
            <ScrollView className="absolute bottom-0" style={{left: px(CONTENT_X), top: px(TOP + 52), width: px(RAIL_W + 6)}}>
              <View className="gap-[4px] pb-[60px]" style={{width: px(RAIL_W)}}>
                {all.map(one => <Version key={one.version} one={one} selected={one === at} autoFocus={one.version === first} onPick={pick} />)}
              </View>
            </ScrollView>
          </FocusScope>
          <FocusScope key={at.version} focusKey="news-parts" onBack={() => { focusKey(side); return true; }}>
            <ScrollView className="absolute bottom-0" style={{left: px(x), top: px(TOP + 52), width: px(width + 6)}}>
              <View className="gap-[10px] pb-[90px]">{at.parts.map((part, i) => <Part key={i} part={part} index={i} width={width} side={side} />)}</View>
            </ScrollView>
          </FocusScope>
        </>
      ) : asked ? <Empty icon="bell" title="Couldn’t load the notes" line="They’re on GitHub, and it didn’t answer." action={{icon: 'refresh', label: 'Try again', onPress: () => { setAsked(false); refreshNews().then(next => { setAll(next); setAsked(true); }); }}} />
        : <View focusKey="news-wait" focusable autoFocus className="absolute left-0 right-0 items-center" style={{top: px(300)}}><Spinner /></View>}
      <HintBar items={[['circle', 'Back']]} />
    </FocusScope>
  );
});
