// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A maker's page: who they are, how much of theirs is here, their own links as codes for a phone, and every mod of
// theirs. L1 and R1 go to the maker before and after.
import {memo, useCallback, useEffect, useRef, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {Button, CONTENT_X, Shade, px} from '../ui/kit.jsx';
import {CAPTION_H, MakerFace, ModCard} from '../ui/modcard.jsx';
import {Grid, columnsFor} from '../ui/grid.jsx';
import {LinkDialog, countText, linksOf, useModUpdates} from '../ui/modparts.jsx';
import {Tile, goBeside, hasBeside} from '../ui/pageparts.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {view} from '../ui/look.js';
import {useNav} from '../ui/nav.jsx';
import {HintBar} from '../../ui.jsx';
import {iconHere, makerOf} from '../data/community.js';
import {typeOf} from '../theme.js';

const GAP = 14, TOP = 190;
const keyOf = mod => mod.id;
const sum = (mods, of) => mods.reduce((all, mod) => all + (of(mod) || 0), 0);

export const MakerScreen = memo(function MakerScreen({params, hide, covered}) {
  const nav = useNav();
  useModUpdates();
  const maker = makerOf(params.slug);
  const [link, setLink] = useState(null);
  const closeLink = useCallback(() => setLink(null), []);
  const place = useRef(null), focused = useRef(null);
  const onFocusItem = useCallback(mod => { focused.current = mod; lightFor(mod.game, {banner: mod.banner}); }, []);
  useEffect(() => { if (!covered && focused.current) onFocusItem(focused.current); }, [covered, onFocusItem]);
  const mods = maker?.mods || [];
  const now = useRef(mods);
  now.current = mods;
  const open = useCallback(mod => nav.push('mod', {id: mod.id, from: now.current.map(keyOf)}), [nav]);
  const {columns, itemW} = columnsFor(view.w - 2 * CONTENT_X, 230, GAP), height = Math.round(itemW * 9 / 16);
  const render = useCallback(({item, index, ...same}) => <ModCard mod={item} on={iconHere(item)} width={itemW} height={height} open={open} {...same} />, [itemW, height, open]);
  const onAction = useCallback(action => {
    if (action === 'square' && focused.current && place.current === 'grid') { nav.push('options', {mod: focused.current.id}); return true; }
    return goBeside(nav, 'maker', params, 'slug', action);
  }, [nav, params]);
  if (!maker) return null;
  // Their own page for mods that only say where the files are (their GitHub), when they've set no links of their own.
  const links = linksOf(maker.links), color = typeOf(maker.mods[0].game).color;
  const pop = sum(mods, mod => mod.pop), works = sum(mods, mod => mod.works), games = new Set(mods.map(mod => mod.game.k)).size;
  return (
    <FocusScope autoFocus restoreFocus focusKey={`maker-${maker.slug}`} inert={covered} onAction={onAction} onBack={() => { nav.pop(); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <Shade />
        <Grid items={mods} list={`maker:${maker.slug}`} prefix="maker-mod" columns={columns} itemW={itemW} itemH={height + CAPTION_H} gap={GAP} rowGap={14} left={CONTENT_X} top={TOP}
          up={links.length ? `maker-link-${links[0].key}` : undefined} keyOf={keyOf} render={render} dormant={hide} covered={covered} place={place} onFocusItem={onFocusItem} enter />
        <View className="absolute flex-row items-center gap-[20px]" style={{left: px(CONTENT_X), top: px(66), right: px(CONTENT_X)}}>
          <MakerFace maker={maker} size={92} />
          <View className="gap-[12px]">
            <Text numberOfLines={1} className="font-heavy text-[34px] leading-[40px] text-snow tracking-[-0.5px]" style={{maxWidth: px(520)}}>{maker.name}</Text>
            <View className="flex-row gap-[12px]">
              {links.map(({key, icon, label, url}) => (
                <Button key={key} focusKey={`maker-link-${key}`} icon={icon} label={label} onFocus={() => { place.current = 'links'; }}
                  onPress={() => setLink({title: key === 'donate' ? `Support ${maker.name}` : `${maker.name}: ${label}`, url})} />
              ))}
            </View>
          </View>
          <View className="flex-1" />
          <Tile icon="addon" color="#c6e03a" title={String(mods.length)} line={mods.length === 1 ? 'mod' : 'mods'} />
          {games > 1 && games !== mods.length ? <Tile icon="library" color="#8fb0ff" title={String(games)} line="games" /> : null}
          {pop ? <Tile icon="download" color="#18c6d0" title={countText(pop)} line="downloads" /> : null}
          {works ? <Tile icon="check" color="#4cc38a" title={countText(works)} line="It works" /> : null}
        </View>
        <HintBar items={[['square', 'Options'], ...(hasBeside(params, 'slug') ? [['shoulders', 'Previous and next maker']] : []), ['circle', 'Back']]} />
        {link ? <LinkDialog title={link.title} url={link.url} color={color} onClose={closeLink} /> : null}
      </View>
    </FocusScope>
  );
});
