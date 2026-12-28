// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Nexus Mods for one game: its mods as Nexus lists them (the most liked, the last updated, the newest, or what's in the game
// here), a search, and each one's page. Every game with them is in the Catalog, under Mods. A flat game played in VR (UEVR, REFramework) lists the mods that say VR only: the rest are for its flat screen.
import {memo, useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {View, Text, Image, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {Button, COLOR, CONTENT_X, Icon, Segmented, Shade, Spinner, px, unit} from '../ui/kit.jsx';
import {view} from '../ui/look.js';
import {TypeBadge} from '../ui/badges.jsx';
import {NEXUS_COLOR, fit, plural, shortCount, useNexus} from '../ui/nexus.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {HintBar} from '../../ui.jsx';
import {gameByKey} from '../catalog/index.js';
import {typeOf} from '../theme.js';
import {listMods} from '../data/nexus.js';
import {nexusGame, nexusModsIn} from '../data/nexusmods.js';
import {useJobs} from './downloads.jsx';
import {askText} from './keyboard.jsx';
import {note} from '../data/state.js';

const LEFT = CONTENT_X, TOP = 62, LIST_Y = 206, ROW_H = 96, GAP = 12;
const columnsNow = () => (view.w >= 1400 ? 3 : 2), widthNow = () => Math.floor((view.w - 2 * LEFT - (columnsNow() - 1) * GAP) / columnsNow());
const SORTS = [{value: 'popular', label: 'Popular'}, {value: 'updated', label: 'Updated'}, {value: 'new', label: 'New'}, {value: 'in', label: 'In the game'}];

const ModRow = memo(function ModRow({mod, index, inside, onPress, onFocus}) {
  const [broken, setBroken] = useState(false);
  const box = {width: px(widthNow()), height: px(ROW_H - 10)};
  return (
    <View focusKey={`nexus-row-${index}`} onPress={() => onPress(mod)} onFocus={() => onFocus(index)}
      className="flex-row items-center px-[10px] gap-[14px] rounded-2xl bg-raised/65 border-2 border-transparent focused:border-pane/70 focused:bg-lifted/90" style={box}>
      <View className="rounded-lg overflow-hidden bg-raised" style={{width: px(118), height: px(66)}}>
        {mod.card && !broken ? <Image source={{uri: mod.card}} resizeMode="cover" onError={() => setBroken(true)} style={{width: px(118), height: px(66)}} />
          : <View className="flex-1 items-center justify-center"><Icon name="addon" size={26} color={COLOR.muted} /></View>}
      </View>
      <View className="flex-1 gap-[4px]">
        <View className="flex-row items-center gap-[10px]">
          <Text numberOfLines={1} className="flex-1 font-heavy text-[16px] text-snow">{fit(mod.name, 120)}</Text>
          {inside ? <Icon name="check" size={18} color={NEXUS_COLOR} /> : null}
        </View>
        <Text numberOfLines={1} className="font-mid text-[13px] text-soft">{fit(mod.summary || ' ', 200)}</Text>
        <Text numberOfLines={1} className="font-mid text-[12px] text-muted">{fit([mod.by && `by ${mod.by}`, mod.version && `v${mod.version.replace(/^v/i, '')}`, mod.updated && `updated ${mod.updated}`].filter(Boolean).join('  ·  '), 200)}</Text>
      </View>
      <View className="items-end gap-[6px]" style={{width: px(66)}}>
        <View className="flex-row items-center gap-[6px]"><Icon name="star" size={16} color={COLOR.gold} /><Text className="font-semi text-[14px] text-snow">{shortCount(mod.likes)}</Text></View>
        <View className="flex-row items-center gap-[6px]"><Icon name="download" size={16} color={COLOR.muted} /><Text className="font-semi text-[14px] text-muted">{shortCount(mod.downloads)}</Text></View>
      </View>
    </View>
  );
});

/** One game's mods. */
function GameList({game, covered, hide}) {
  const nav = useNav();
  const rule = nexusGame(game);
  const there = useMemo(() => ({...rule, key: game.k}), [rule, game.k]);
  const jobs = useJobs();
  const settled = jobs.filter(job => job.key === game.k && (job.state === 'done' || job.state === 'failed')).length;
  const [sort, setSort] = useState('popular');
  const [words, setWords] = useState('');
  const [page, setPage] = useState({mods: [], next: 0, total: 0, loading: true, error: null});
  const asked = useRef(0);
  const inside = useMemo(() => nexusModsIn(game), [game, settled]); // eslint-disable-line react-hooks/exhaustive-deps
  const insideIds = useMemo(() => new Set(inside.map(mod => mod.id)), [inside]);
  const load = useCallback((offset, more) => {
    const mine = ++asked.current;
    setPage(now => ({...now, loading: true, error: null, ...(more ? {} : {mods: []})}));
    listMods(there, {sort, words, offset}).then(found => {
      if (mine !== asked.current) return;
      setPage(now => {
        const seen = new Set(more ? now.mods.map(mod => mod.id) : []);
        return {mods: [...(more ? now.mods : []), ...found.mods.filter(mod => !seen.has(mod.id))], next: found.next, total: found.total, loading: false, error: null};
      });
    }, error => {
      if (mine !== asked.current) return;
      note(`nexus list ${game.k}: ${error.message}`);
      setPage(now => ({...now, loading: false, error: error.message}));
    });
  }, [there, sort, words, game.k]);
  useEffect(() => { if (sort !== 'in') load(0, false); }, [load, sort]);
  // A list that says VR only can come back short: the next page until there's enough to scroll.
  useEffect(() => { if (sort !== 'in' && !page.loading && !page.error && page.next && page.mods.length < 12) load(page.next, true); }, [page, sort, load]);
  const shown = sort === 'in' ? inside.map(mod => ({id: mod.id, gid: mod.gid, domain: mod.domain, name: mod.name, by: mod.by, summary: mod.files.map(file => file.name).join(', '),
    version: mod.files[0]?.version, likes: 0, downloads: 0, card: ''})) : page.mods;
  const listed = useRef([]);
  listed.current = shown;
  const open = useCallback(mod => nav.push('nexusMod', {key: game.k, id: mod.id, from: listed.current.slice(0, 200).map(one => one.id)}), [nav, game.k]);
  const onFocus = useCallback(index => {
    if (sort !== 'in' && index >= page.mods.length - 3 * columnsNow() && page.next && !page.loading) load(page.next, true);
  }, [sort, page, load]);
  const search = useCallback(async () => {
    const text = await askText(nav, {title: `Look for a mod for ${game.n}`, value: words, placeholder: 'A word in its name'});
    if (text !== null) { setWords(text.trim()); if (sort === 'in') setSort('popular'); }
  }, [nav, game.n, words, sort]);
  const renderItem = useCallback(({item, index}) => <ModRow mod={item} index={index} inside={insideIds.has(item.id)} onPress={open} onFocus={onFocus} />, [insideIds, open, onFocus]);
  const type = typeOf(game);
  const count = sort === 'in' ? `${plural(inside.length, 'mod')} in it` : page.total ? `${plural(page.total, 'mod')}${rule.vr ? ', VR ones shown' : ''}` : '';
  return (
    <View className={hide ? 'hidden' : 'absolute inset-0'}>
      <Shade />
      <View className="absolute gap-[8px]" style={{left: px(LEFT), top: px(TOP), right: px(LEFT)}}>
        <View className="flex-row items-center gap-[10px] h-[28px]">
          <TypeBadge game={game} />
          <Text numberOfLines={1} className="font-semi text-[16px] text-soft">{fit(game.n, 120)}</Text>
          {count ? <Text numberOfLines={1} className="font-mid text-[14px] text-muted">{fit(`·  ${count}`, 120)}</Text> : null}
        </View>
        <Text className="font-heavy text-[30px] leading-[36px] text-snow">{rule.vr ? 'VR mods on Nexus Mods' : 'Mods on Nexus Mods'}</Text>
        <FocusScope focusKey="nexus-tools">
          <View className="flex-row items-center gap-[16px]">
            <Segmented options={SORTS} value={sort} onPick={setSort} width={124} keyPrefix="nexus-sort" autoFocus={!covered} />
            <Button focusKey="nexus-search" icon="search" label={words ? fit(`“${words}”`, 60) : 'Search'} lit={words ? NEXUS_COLOR : null} onPress={search} />
            {words ? <Button focusKey="nexus-clear" icon="close" label="All" onPress={() => setWords('')} /> : null}
          </View>
        </FocusScope>
      </View>
      <ScrollView className="absolute left-0 right-0 bottom-0" revealInsets={{top: 20, bottom: 80}} style={{top: px(LIST_Y), paddingLeft: px(LEFT), paddingRight: px(LEFT)}}>
        <VirtualList key={columnsNow()} data={shown} keyExtractor={mod => String(mod.id)} renderItem={renderItem} numColumns={columnsNow()} columnGap={unit(GAP)} itemHeight={unit(ROW_H - 10)} rowGap={unit(10)} />
        {page.loading && sort !== 'in' ? <View className="flex-row items-center gap-[12px] h-[60px]"><Spinner color={type.color} /><Text className="font-mid text-[15px] text-soft">Asking Nexus Mods…</Text></View> : null}
        {page.error && sort !== 'in' ? (
          <View className="gap-[10px] pt-[10px]">
            <Text numberOfLines={2} className="font-semi text-[15px] text-bad">{fit(page.error)}</Text>
            <View className="flex-row"><Button focusKey="nexus-retry" icon="refresh" label="Try again" onPress={() => load(page.mods.length ? page.next : 0, Boolean(page.mods.length))} /></View>
          </View>
        ) : null}
        {!shown.length && !page.loading && !page.error ? (
          <Text className="font-mid text-[15px] leading-[22px] text-soft pt-[10px]" style={{width: px(760)}}>{sort === 'in' ? 'None yet. Pick one from Popular, Updated or New.'
            : words ? 'Nothing by that name.' : 'Nexus Mods has none listed for it.'}</Text>
        ) : null}
        <View style={{height: px(100)}} />
      </ScrollView>
      <HintBar items={[['cross', 'Open'], ['circle', 'Back']]} />
    </View>
  );
}

export function NexusScreen({params, hide, covered}) {
  const nav = useNav();
  useNexus();
  const game = params.key ? gameByKey(params.key) : null;
  const there = game && nexusGame(game);
  useEffect(() => { if (game && !covered) lightFor(game); }, [game, covered]);
  useEffect(() => { if (!there) nav.pop(); }, [there, nav]);
  if (!there) return null;
  return (
    <FocusScope autoFocus restoreFocus focusKey={`nexus-${params.key}`} inert={covered} onBack={() => { nav.pop(); return true; }}>
      <GameList game={game} hide={hide} covered={covered} />
    </FocusScope>
  );
}
