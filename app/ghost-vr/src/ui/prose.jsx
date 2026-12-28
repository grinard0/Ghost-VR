// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Longer texts: one Text holds 255 bytes, so a paragraph goes in as several, broken after a sentence where there is one.
import {memo, useMemo} from 'react';
import {View, Text} from '@ps5-react/core';
import {piecesOf} from '../data/pieces.js';

/** `pieces`: how many of its pieces at most. */
export const Prose = memo(function Prose({text, pieces = 0}) {
  const all = useMemo(() => piecesOf(text), [text]);
  return <View className="flex-1">{(pieces ? all.slice(0, pieces) : all).map((piece, i) => <Text key={i} className="font-mid text-[15px] leading-[22px] text-soft">{piece}</Text>)}</View>;
});
