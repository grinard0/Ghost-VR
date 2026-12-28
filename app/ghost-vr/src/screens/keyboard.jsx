// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Asking for a line of text: the question, the field and the keys (ui/keys.jsx) in the middle of the screen. Links and
// addresses get ready keys of their own; a password is hidden until its eye key shows it. Options is done.
import {memo, useCallback, useEffect, useRef, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {Shade, px} from '../ui/kit.jsx';
import {Keys, TypeField, typingAction, useTyping} from '../ui/keys.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {view} from '../ui/look.js';
import {HintBar} from '../../ui.jsx';
import {cue, setSoftPress} from '../../sounds.js';

const READY = {
  url: ['https://', 'http://', 'www.', '.com', '.net', '/', ':'],
  address: ['192.168.', '10.', '.', ':', '.local'],   // a computer on the home network (Stream from PC)
  email: ['@', '.com', '@gmail.com', '@outlook.com', '_'],
};
const WIDTH = 760;

export const KeyboardScreen = memo(function KeyboardScreen({params, covered}) {
  const nav = useNav();
  const {title, kind = 'text', placeholder, onDone} = params;
  const [reveal, setReveal] = useState(kind !== 'password');
  const typing = useTyping(params.value || '');
  const {text} = typing;
  useEffect(() => { setSoftPress(true); return () => setSoftPress(false); }, []);
  // Backing out answers too, with null: the question before this one shouldn't wait for ever.
  const answered = useRef(false);
  const answer = useCallback(value => { if (!answered.current) { answered.current = true; onDone?.(value); } }, [onDone]);
  useEffect(() => () => answer(null), [answer]);
  const done = useCallback(() => { cue('confirm'); nav.pop(); answer(text.trim()); }, [nav, answer, text]);
  const onAction = useCallback(action => {
    if (action === 'options') { done(); return true; }
    return typingAction(action, typing, {field: 'type-field', keys: 'type-keys'});
  }, [typing, done]);
  const extra = kind === 'password' ? [{key: 'eye', icon: reveal ? 'eyeoff' : 'eye', onPress: () => { cue(reveal ? 'off' : 'on'); setReveal(r => !r); }}] : null;
  return (
    <FocusScope autoFocus trap focusKey="keyboard" inert={covered} onBack={() => { nav.pop(); return true; }} onAction={onAction}>
      <View className="absolute inset-0 items-center">
        <Shade kind="centre" />
        <View className="gap-[14px]" style={{width: px(WIDTH + 8), marginTop: px((view.h - 440) / 2)}}>
          <Text numberOfLines={2} className="font-heavy text-[24px] leading-[29px] text-snow ml-[4px]">{title}</Text>
          <TypeField typing={typing} name="type-field" width={WIDTH} height={56} placeholder={placeholder} hidden={!reveal} down="type-keys" />
          <View style={{marginLeft: px(4)}}>
            <Keys typing={typing} prefix="type" width={WIDTH} keyH={48} gap={7} more={READY[kind]} capitals start={kind} extra={extra} done={{onPress: done}} />
          </View>
        </View>
        <HintBar items={[['shoulders', 'Move the caret'], ['circle', 'Cancel']]} />
      </View>
    </FocusScope>
  );
});

/** Opens the keyboard and resolves with the text, or null when the player backs out. */
export function askText(nav, {title, value = '', kind = 'text', placeholder = ''}) {
  return new Promise(resolve => {
    nav.push('keyboard', {title, value, kind, placeholder, onDone: resolve});
    setTimeout(() => focusKey('type-keys'), 40);
  });
}
