// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Options (Square on any game or mod): what can be done with it without opening its page. Favourite is first, so Square
// and Cross is all it takes. Params: {key} for a game, {mod} for a mod.
import {memo, useCallback, useState} from 'react';
import {COLOR} from '../ui/kit.jsx';
import {Badges} from '../ui/badges.jsx';
import {SheetRow, SheetTitle, SideSheet} from '../ui/sheet.jsx';
import {useNav} from '../ui/nav.jsx';
import {playGame} from '../ui/play.js';
import {plural} from '../ui/nexus.jsx';
import {cue} from '../../sounds.js';
import {DEVELOPERS, gameByKey, gamesWhere} from '../catalog/index.js';
import {GENRES} from '../catalog/filter.js';
import {creditOf, hasMaker, iconHere, modById, modsFor, titleOf} from '../data/community.js';
import {installedVersion} from '../data/console.js';
import {isFavourite, toggleFavourite} from '../data/state.js';
import {worksCount} from '../data/works.js';
import {typeOf} from '../theme.js';

export const OptionsScreen = memo(function OptionsScreen({params, covered}) {
  const nav = useNav();
  const mod = params.mod ? modById(params.mod) : null;
  const game = mod ? mod.game : gameByKey(params.key);
  const [favourite, setFavourite] = useState(() => Boolean(game && isFavourite(game.k)));
  // Opening something from here takes the sheet's place, so Circle goes back to the list and not to this.
  const go = useCallback((name, to) => { cue('open'); nav.replace(name, to); }, [nav]);
  if (!game) return null;
  const color = typeOf(game).color, here = installedVersion(game);
  const mods = mod ? [] : modsFor(game), works = worksCount(game.k);
  const genres = (game.g || '').slice(0, 2).split('').filter(letter => GENRES[letter]);
  const studio = game.e === undefined ? null : DEVELOPERS[game.e];
  const more = studio ? gamesWhere(`dev ${game.e}`, one => one.e === game.e && !one.head).length : 0;
  return (
    <SideSheet covered={covered} title={mod ? titleOf(mod) : game.n} line={mod ? creditOf(mod) : works ? `${plural(works, 'player')} ${works === 1 ? 'says' : 'say'} it works` : ''} color={color} closeOn="square"
      head={<Badges game={game} here={Boolean(here)} />}>
      <SheetRow icon="star" label={favourite ? 'Remove from Favourites' : mod ? 'Add the game to Favourites' : 'Add to Favourites'} tone={favourite ? COLOR.gold : undefined} autoFocus
        focusKey="opt-favourite" onPress={() => { cue(favourite ? 'off' : 'favourite'); setFavourite(toggleFavourite(game.k)); }} />
      {here ? <SheetRow icon="play" label={here.t === 'psvr' ? 'Play in VR' : 'Play'} focusKey="opt-play" onPress={() => { nav.pop(); playGame(here); }} /> : null}
      {mod ? <SheetRow icon="addon" label="The mod’s page" value={iconHere(mod) ? 'On this PS5' : ''} opens focusKey="opt-mod" onPress={() => go('mod', {id: mod.id})} /> : null}
      <SheetRow icon="info" label="The game’s page" opens focusKey="opt-page" onPress={() => go('game', {key: game.k})} />
      {mods.length ? <SheetTitle>MODS</SheetTitle> : null}
      {mods.slice(0, 5).map(one => <SheetRow key={one.id} icon="addon" label={titleOf(one) === game.n ? 'UEVR profile' : titleOf(one)} value={iconHere(one) ? 'On' : ''} opens focusKey={`opt-mod:${one.id}`} onPress={() => go('mod', {id: one.id})} />)}
      {genres.length || more > 1 || (mod && hasMaker(mod)) ? <SheetTitle>More like it</SheetTitle> : null}
      {genres.map(letter => <SheetRow key={letter} icon={GENRES[letter].icon} label={`${GENRES[letter].label} games`} opens focusKey={`opt-genre:${letter}`}
        onPress={() => go('list', {title: GENRES[letter].label, icon: GENRES[letter].icon, color: GENRES[letter].color, filters: {genre: [letter]}})} />)}
      {more > 1 ? <SheetRow icon="people" label={`By ${studio}`} value={String(more)} opens focusKey="opt-studio" onPress={() => go('list', {title: studio, icon: 'people', filters: {dev: game.e}, order: 'newest'})} /> : null}
      {mod && hasMaker(mod) ? <SheetRow icon="person" label={`Mods by ${mod.by}`} opens focusKey="opt-maker" onPress={() => go('maker', {slug: mod.maker})} /> : null}
    </SideSheet>
  );
});
OptionsScreen.overlay = true;
