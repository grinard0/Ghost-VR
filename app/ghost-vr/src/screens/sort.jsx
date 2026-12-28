// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Sort and Filter: a sheet over the list it belongs to, which follows every press behind it. Choices of one filter are
// "any of"; the filters hold together. params.store is the list's own (screens/catalog.jsx).
import {memo, useCallback} from 'react';
import {View} from '@ps5-react/core';
import {Button, COLOR} from '../ui/kit.jsx';
import {Toggle} from '../ui/chips.jsx';
import {SheetTitle, SideSheet} from '../ui/sheet.jsx';
import {useNav} from '../ui/nav.jsx';
import {useStore} from '../ui/store.js';
import {cue} from '../../sounds.js';
import {FILTERS, GENRES, ORDERS, activeFilters, find, toggleFilter} from '../catalog/filter.js';
import {MOD_ORDERS} from './catalog.jsx';
import {plural} from '../ui/nexus.jsx';

export const SortScreen = memo(function SortScreen({params, covered}) {
  const {store} = params;
  const nav = useNav();
  const at = useStore(store);
  const mods = at.section === 'mods';
  const {filters} = at;
  const setOrder = useCallback(order => { cue('filter'); store.set({...store.get(), order}); }, [store]);
  const flip = useCallback(id => {
    cue('filter');
    const [key, value] = id.split('=');
    const now = store.get();
    store.set({...now, filters: toggleFilter(now.filters, key, value)});
  }, [store]);
  const clear = useCallback(() => { cue('filter'); store.set({...store.get(), filters: {}, order: 'standing'}); }, [store]);
  const done = useCallback(() => { cue('close'); nav.pop(); }, [nav]);
  const switches = FILTERS.filter(filter => !filter.choices);
  return (
    <SideSheet covered={covered} title="Sort and filter" line={mods ? '' : plural(find(at.section, filters, at.order).length, 'game')} width={470}
      footer={(
        <View className="flex-row gap-[10px]">
          <Button icon="check" label="Show them" primary onPress={done} focusKey="sort-done" />
          {activeFilters(filters).length ? <Button icon="close" label="Clear all" onPress={clear} focusKey="sort-clear" /> : null}
        </View>
      )}>
      <SheetTitle>Order</SheetTitle>
      <View className="flex-row flex-wrap gap-[8px]">
        {Object.entries(mods ? MOD_ORDERS : ORDERS).map(([key, label]) => (
          <Toggle key={key} id={key} prefix="order" label={label} on={at.order === key} autoFocus={at.order === key} onPress={setOrder} />))}
      </View>
      {mods ? null : FILTERS.filter(filter => filter.choices).map(filter => (
        <View key={filter.key}>
          <SheetTitle>{filter.label}</SheetTitle>
          <View className="flex-row flex-wrap gap-[8px]">
            {Object.entries(filter.choices).map(([value, label]) => (
              <Toggle key={value} id={`${filter.key}=${value}`} prefix="filter" label={label} icon={filter.key === 'genre' ? GENRES[value].icon : undefined}
                color={filter.key === 'genre' ? GENRES[value].color : COLOR.accent} on={Boolean(filters[filter.key]?.includes(value))} onPress={flip} />))}
          </View>
        </View>
      ))}
      {mods ? null : (
        <>
          <SheetTitle>Only</SheetTitle>
          <View className="flex-row flex-wrap gap-[8px] pb-[20px]">
            {switches.map(filter => <Toggle key={filter.key} id={filter.key} prefix="filter" label={filter.label} on={Boolean(filters[filter.key])} onPress={flip} />)}
          </View>
        </>
      )}
    </SideSheet>
  );
});
SortScreen.overlay = true;
