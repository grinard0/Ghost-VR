// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
import {View, Text, FocusScope, useFocus} from '@ps5-react/core';
import {COLOR, px} from './kit.jsx';
import {mix} from './look.js';

/** A dialog over the page: a title in the game's colour and its own focus. `over`: a second window on top (FocusCall). */
export function Dialog({focusKey, title, color, onClose, width = 620, over = null, children}) {
  return (
    <View className="absolute inset-0 items-center justify-center bg-gradient-to-b from-ink/60 via-ink/80 to-ink/60">
      <FocusScope autoFocus trap focusKey={focusKey} onBack={() => { onClose(); return true; }}>
        <View className="gap-[14px] p-[28px] rounded-[20px]" style={{width: px(width), backgroundGradient: {type: 'linear', angle: 180, stops: [{color: mix(color || COLOR.accent, COLOR.raised, 0.16)}, {color: COLOR.raised, offset: 0.36}, {color: mix(COLOR.panel, COLOR.raised, 0.5)}]}}}>
          <Text className="font-heavy text-[22px] text-snow">{title}</Text>
          {children}
        </View>
        {over}
      </FocusScope>
    </View>
  );
}

/**
 * Puts the focus on a key, from `call.current(key)`. A second window hands the focus back this way before it goes: a
 * focus that is lost and found again makes the toolkit forget where the first window was opened from. An element of its
 * own, so only this draws again as the focus moves.
 */
export function FocusCall({call}) {
  call.current = useFocus().focus;
  return null;
}
