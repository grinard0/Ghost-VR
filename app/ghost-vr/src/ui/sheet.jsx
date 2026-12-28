// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Sheets: a panel that comes in from the right over the screen it belongs to, which stays in view. A screen that is a
// sheet sets `overlay` (ui/nav.jsx keeps what's under it drawn and out of reach). Circle closes it, and so does the
// button that opened it. SheetRow is one line to press.
import {useCallback, useState} from 'react';
import {View, Text, FocusScope, ScrollView, motion} from '@ps5-react/core';
import {COLOR, Icon, Switch, px, tint, unit} from './kit.jsx';
import {mix} from './look.js';
import {useNav} from './nav.jsx';
import {cue} from '../../sounds.js';
import {prefs} from '../data/state.js';

const GLIDE = {type: 'tween', duration: 0.2, ease: 'easeOut'};

export function SideSheet({title, line, color = COLOR.accent, width = 430, closeOn, onAction, onClose, footer, head, children, covered}) {
  const nav = useNav();
  const close = useCallback(() => { cue('close'); onClose?.(); nav.pop(); return true; }, [nav, onClose]);
  return (
    <FocusScope autoFocus trap inert={covered} focusKey="sheet" onBack={close}
      onAction={action => (action === closeOn ? close() : Boolean(onAction?.(action)))}>
      <View className="absolute inset-0" style={{backgroundGradient: {type: 'linear', angle: 90, stops: [{color: tint('#070a1566')}, {color: tint('#070a15b3')}]}}} />
      <motion.View className="absolute top-[14px] bottom-[14px] right-[14px] rounded-[20px] overflow-hidden" initial={{x: prefs.motion ? unit(width / 2) : 0}} animate={{x: 0}} transition={GLIDE}
        style={{width: px(width), backgroundGradient: {type: 'linear', angle: 180, stops: [{color: `${mix(color, COLOR.panel, 0.16)}fa`}, {color: `${COLOR.panel}fa`, offset: 0.24}, {color: `${COLOR.ink}fa`}]}}}>
        <View className="pt-[30px] px-[26px] pb-[12px] gap-[4px]">
          {head}
          <Text numberOfLines={2} className="font-heavy text-[23px] leading-[27px] text-snow">{title}</Text>
          {line ? <Text numberOfLines={1} className="font-mid text-[14px] text-muted">{line}</Text> : null}
        </View>
        <ScrollView className="flex-1 px-[20px]" revealInsets={{top: 40, bottom: 40}}>{children}</ScrollView>
        {footer ? <View className="px-[20px] pt-[12px] pb-[24px]">{footer}</View> : <View className="h-[20px]" />}
      </motion.View>
    </FocusScope>
  );
}

export function SheetRow({icon, label, value, color = COLOR.accentHi, on, tone, opens, autoFocus, focusKey, onPress, onFocus}) {
  const [focused, setFocused] = useState(false);
  const ink = tone || (on ? color : focused ? COLOR.snow : COLOR.soft);
  return (
    <View focusKey={focusKey} autoFocus={autoFocus} onPress={onPress} onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[46px] px-[14px] gap-[12px] rounded-xl border-2 border-transparent focused:border-pane/70 focused:bg-lifted/90">
      {icon ? <Icon name={icon} size={18} color={ink} /> : null}
      <Text numberOfLines={1} className="flex-1 font-mid text-[16px]" style={{color: tone || COLOR.snow}}>{label}</Text>
      {value ? <Text numberOfLines={1} className="font-mid text-[14px] text-muted">{value}</Text> : null}
      {on !== undefined ? <Switch on={on} /> : null}
      {opens ? <Icon name="chevron" size={15} color={focused ? COLOR.snow : COLOR.muted} /> : null}
    </View>
  );
}

export const SheetTitle = ({children}) => <Text className="font-mid text-[14px] text-muted mt-[16px] mb-[9px] ml-[4px]">{children}</Text>;
