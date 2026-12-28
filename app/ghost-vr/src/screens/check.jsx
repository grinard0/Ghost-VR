// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Check this PS5: everything VR needs from the console on one page, each line with its answer and, where there is one,
// what to press to put it right.
import {memo, useCallback, useEffect, useRef, useState} from 'react';
import {View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {Button, COLOR, CONTENT_X, Icon, Shade, Spinner, px, soft} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {HintBar} from '../../ui.jsx';
import {cue, sound} from '../../sounds.js';
import {CHECKS} from '../data/check.js';
import {openSettings} from './settings.jsx';

const LOOK = {
  ok: {icon: 'check', color: '#4cc38a'}, warn: {icon: 'warning', color: '#ffcb45'}, bad: {icon: 'close', color: '#ff5d73'}, idle: {icon: 'info', color: '#8c9bb8'},
};
const FIXES = {
  news: {label: 'What’s new', run: nav => nav.push('news')}, library: {label: 'Library', run: nav => nav.enterTab('library')}, psvr: {label: 'Settings', run: nav => openSettings(nav, 'psvr')},
  steam: {label: 'Sign in', run: nav => nav.push('add', {mode: 'steam'})}, meta: {label: 'Sign in', run: nav => nav.push('add', {mode: 'meta'})},
};
const WIDTH = 860, STEP_MS = 90;

const Line = memo(function Line({check, answer, autoFocus, onFix, onAgain}) {
  const [focused, setFocused] = useState(false);
  const look = LOOK[answer?.state] || LOOK.idle, fix = answer?.fix && FIXES[answer.fix];
  return (
    <View focusKey={`check:${check.key}`} autoFocus={autoFocus} onPress={() => (fix ? onFix(fix) : onAgain(check))} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[50px] px-[16px] gap-[14px] rounded-xl border-2" style={{...soft(focused)}}>
      <Icon name={check.icon} size={19} color={focused ? COLOR.snow : COLOR.accentHi} />
      <Text numberOfLines={1} className="w-[205px] font-semi text-[16px] text-snow">{check.label}</Text>
      <Text numberOfLines={1} className="flex-1 font-mid text-[14px] text-soft">{answer?.line || ''}</Text>
      {fix ? <Text className="font-semi text-[13px]" style={{color: focused ? COLOR.snow : COLOR.accentHi}}>{fix.label}</Text> : null}
      <View className="w-[24px] h-[24px] items-center justify-center">
        {answer ? <View className="w-[24px] h-[24px] rounded-full items-center justify-center" style={{backgroundColor: `${look.color}33`}}><Icon name={look.icon} size={13} color={look.color} /></View> : <Spinner size={20} />}
      </View>
    </View>
  );
});

/** The page's one line at the top, from the answers so far. */
export function verdict(answers, total = CHECKS.length) {
  const all = Object.values(answers), count = state => all.filter(one => one.state === state).length;
  if (all.length < total) return {state: 'idle', text: 'Looking…'};
  if (count('bad')) return {state: 'bad', text: count('bad') === 1 ? 'One thing is missing' : `${count('bad')} things are missing`};
  if (count('warn')) return {state: 'warn', text: count('warn') === 1 ? 'Ready, one thing to look at' : `Ready, ${count('warn')} things to look at`};
  return {state: 'ok', text: 'Everything is ready for VR'};
}

export const CheckScreen = memo(function CheckScreen({covered}) {
  const nav = useNav();
  const [answers, setAnswers] = useState({});
  const run = useRef(0);
  const ask = useCallback(async (check, round) => {
    let answer;
    try { answer = await check.look(); } catch (error) { answer = {state: 'idle', line: error?.message || 'Couldn’t be read'}; }
    if (round === run.current) setAnswers(now => ({...now, [check.key]: answer}));
    return answer;
  }, []);
  const all = useCallback(async () => {
    const round = ++run.current;
    setAnswers({});
    const found = [];
    for (const check of CHECKS) {
      if (round !== run.current) return;
      found.push(ask(check, round));
      await new Promise(resolve => { setTimeout(resolve, STEP_MS); });
    }
    const states = (await Promise.all(found)).map(one => one.state);
    if (round === run.current) sound(states.includes('bad') ? 'warn' : 'done');
  }, [ask]);
  useEffect(() => { all(); return () => { run.current++; }; }, [all]);
  const again = useCallback(check => { setAnswers(now => { const next = {...now}; delete next[check.key]; return next; }); ask(check, run.current); }, [ask]);
  const fix = useCallback(one => { cue('open'); one.run(nav); }, [nav]);
  const close = useCallback(() => { nav.pop(); return true; }, [nav]);
  const now = verdict(answers), look = LOOK[now.state];
  return (
    <FocusScope autoFocus trap focusKey="check" inert={covered} onBack={close}>
      <Shade kind="list" />
      <View className="absolute flex-row items-center gap-[16px]" style={{left: px(CONTENT_X), top: px(40)}}>
        <View className="w-[52px] h-[52px] rounded-2xl items-center justify-center" style={{backgroundColor: `${look.color}2e`}}>
          {now.text === 'Looking…' ? <Spinner size={26} /> : <Icon name={look.icon} size={26} color={look.color} />}
        </View>
        <View>
          <Text className="font-heavy text-[25px] leading-[33px] text-snow">{now.text}</Text>
          <Text className="font-mid text-[14px] text-muted">Check this PS5</Text>
        </View>
      </View>
      <ScrollView className="absolute bottom-0" style={{left: px(CONTENT_X), top: px(108), width: px(WIDTH + 6)}}>
        <View className="gap-[6px] pb-[70px]" style={{width: px(WIDTH)}}>
          {CHECKS.map((check, i) => <Line key={check.key} check={check} answer={answers[check.key]} autoFocus={i === 0} onFix={fix} onAgain={again} />)}
          <View className="flex-row gap-[10px] mt-[8px]">
            <Button icon="refresh" label="Check again" onPress={all} focusKey="check-again" />
            <Button icon="note" label="Guide" onPress={() => nav.push('beta')} focusKey="check-guide" />
          </View>
        </View>
      </ScrollView>
      <HintBar items={[['cross', 'Look again'], ['circle', 'Back']]} />
    </FocusScope>
  );
});
