// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The lower half of a game's page: tiles with what's known about it, what it is about with its screenshots, games like it
// and others by its maker. It comes in after the page is up, and each part only when there is something for it.
import {memo, useCallback, useEffect, useMemo, useState} from 'react';
import {View, FocusScope} from '@ps5-react/core';
import {SectionTitle, px} from './kit.jsx';
import {GameCard} from './card.jsx';
import {Row, Shot, Tile, dayName} from './pageparts.jsx';
import {Prose} from './prose.jsx';
import {useNav} from './nav.jsx';
import {DEVELOPERS, gamesWhere} from '../catalog/index.js';
import {similar} from '../catalog/similar.js';
import {aboutNow, loadAbout} from '../data/about.js';
import {fixOf} from '../data/charts.js';
import {isInstalled} from '../data/console.js';
import {worksCount} from '../data/works.js';

const byMaker = game => (game.e === undefined ? [] : gamesWhere(`dev ${game.e}`, other => other.e === game.e).filter(other => other.k !== game.k));

/** `head`: the game that stands for its versions in the lists. */
export const GameAbout = memo(function GameAbout({game, head, color, hide}) {
  const nav = useNav();
  const [about, setAbout] = useState(() => aboutNow(game));
  const [late, setLate] = useState(false);   // the rows of covers, once the page has settled
  useEffect(() => {
    let there = true;
    loadAbout(game).then(next => { if (there) setAbout(next); });
    const id = setTimeout(() => setLate(true), 260);
    return () => { there = false; clearTimeout(id); };
  }, [game]);
  const like = useMemo(() => (late ? similar(head) : []), [head, late]);
  const others = useMemo(() => (late ? byMaker(head) : []), [head, late]);
  const maker = head.e !== undefined ? DEVELOPERS[head.e] : about?.maker || '', works = worksCount(game.k), fix = fixOf(game.k);
  const open = useCallback(list => one => nav.push('game', {key: one.k, from: list.map(other => other.k)}), [nav]);
  const openLike = useMemo(() => open(like), [open, like]), openOther = useMemo(() => open(others), [open, others]);
  const look = useCallback(index => nav.push('shots', {title: game.n, shots: aboutNow(game)?.shots || [], at: index}), [nav, game]);
  const all = useCallback(() => nav.push('list', {title: maker, icon: 'people', filters: {dev: [head.e]}}), [nav, maker, head]);
  const tiles = [
    works ? <Tile key="works" icon="check" color="#4cc38a" title={String(works)} line={works === 1 ? 'player says it works' : 'players say it works'} /> : null,
    fix ? <Tile key="fix" icon="shield" color="#2bd46b" title={fix.version} line={`fixed on ${dayName(fix.day)}`} name="about-fix" onPress={() => nav.push('news', {version: fix.version})} /> : null,
    maker ? <Tile key="maker" icon="people" color="#a77bff" title={maker.length > 26 ? `${maker.slice(0, 25).trimEnd()}…` : maker} line={others.length ? `${others.length + 1} games here` : 'made it'} name="about-maker" onPress={others.length ? all : undefined} /> : null,
    about?.size ? <Tile key="size" icon="drive" color="#18c6d0" title={about.size} line="on the drive" /> : null,
    about?.released ? <Tile key="date" icon="clock" color="#ffcb45" title={about.released} line="released" /> : null,
  ].filter(Boolean);
  return (
    <View className="gap-[22px]">
      {about?.text || tiles.length ? (
        <View className="gap-[14px]">
          {about?.text ? <><SectionTitle title="About" color={color} /><View style={{width: px(820)}}><Prose text={about.text} /></View></> : null}
          {tiles.length ? <FocusScope focusKey="about-tiles"><View className="flex-row flex-wrap gap-[10px]">{tiles}</View></FocusScope> : null}
        </View>
      ) : null}
      {about?.shots.length ? <Row title="Screenshots" count={about.shots.length} color={color} name="about-shots">{about.shots.map((shot, i) => <Shot key={shot.thumb} shot={shot} index={i} color={color} onPress={look} dormant={hide} />)}</Row> : null}
      {like.length > 3 ? <Row title="More like this" color={color} name="about-like">{like.map(one => <GameCard key={one.k} game={one} focusKey={`like:${one.k}`} installed={isInstalled(one)} open={openLike} dormant={hide} />)}</Row> : null}
      {others.length ? <Row title={`More by ${maker}`} count={others.length} color={color} name="about-others">{others.slice(0, 16).map(one => <GameCard key={one.k} game={one} focusKey={`by:${one.k}`} installed={isInstalled(one)} open={openOther} dormant={hide} />)}</Row> : null}
    </View>
  );
});
