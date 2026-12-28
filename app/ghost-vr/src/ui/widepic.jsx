// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A game's wide picture at the start of a line; its cover when it has none that loads.
import {memo, useState} from 'react';
import {View, Image} from '@ps5-react/core';
import {px} from './kit.jsx';
import {coverOf, wideOf} from '../art.js';

export const WidePic = memo(function WidePic({game, height, radius = 0, dormant}) {
  const [broken, setBroken] = useState(false);
  const uri = game ? (!broken && wideOf(game)) || coverOf(game)?.uri : null, box = {width: px(height * 16 / 9), height: px(height)};
  return (
    <View className="bg-raised overflow-hidden" style={{...box, borderRadius: px(radius)}}>
      {uri && !dormant ? <Image key={uri} source={{uri}} resizeMode="cover" onError={() => setBroken(true)} style={{...box, borderRadius: px(radius)}} /> : null}
    </View>
  );
});
