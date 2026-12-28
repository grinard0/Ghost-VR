// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Home's rows: what each one holds, which are shown and in what order. Customize Home changes both; a row added in a
// later version goes where it stands here, after the row before it. A row is drawn again only when what's in it changed.
import {DEVELOPERS, allGames, gameByKey, gamesOfList, gamesWhere, worksList} from '../catalog/index.js';
import {GENRES, find} from '../catalog/filter.js';
import {installedGames} from './console.js';
import {fixedGames, trendingGames} from './charts.js';
import {makers, modRows} from './community.js';
import {getState, prefs, setPref} from './state.js';
import {TYPES} from '../theme.js';

const MOST = 20;   // boxes in a row; the last one leads to the rest

/** The games on this console, the ones played last first. */
export function yourGames() {
  const {recent} = getState(), at = new Map(recent.map((key, i) => [key, i]));
  return installedGames().map((game, i) => [at.get(game.k) ?? 1000 + i, game]).sort((a, b) => a[0] - b[0]).map(([, game]) => game);
}
const favourites = () => getState().favourites.map(gameByKey).filter(Boolean);
const genre = letter => () => gamesWhere(`genre ${letter}`, game => !game.head && Boolean(game.g?.includes(letter)));

// kind: 'games' (covers), 'mods', 'makers', 'genres'. more: the list See all opens ({section, filters, order} or a tab).
export const ROWS = [
  {key: 'yours', title: 'On this console', color: '#4cc38a', kind: 'games', items: yourGames, more: {tab: 'library'}},
  {key: 'favourites', title: 'Favourites', color: '#ffcb45', kind: 'games', items: favourites, more: {tab: 'library'}},
  {key: 'trending', title: 'Trending this week', color: '#ff5d73', kind: 'games', ranked: true, items: trendingGames},
  {key: 'works', title: 'Community tested', color: '#4cc38a', kind: 'games', items: () => worksList(), more: {section: 'all', filters: {status: ['works']}}},
  {key: 'modsYours', title: 'Mods for your games', color: '#4cc38a', kind: 'mods', mods: 'yours', more: {section: 'mods', part: 'yours'}},
  {key: 'mods', title: 'Popular mods', color: '#ffcb45', kind: 'mods', mods: 'popular', more: {section: 'mods', part: 'all'}},
  {key: 'played', title: 'Most played VR games', color: '#5f9dff', kind: 'games', ranked: true, items: () => allGames('popular'), more: {section: 'all', order: 'popular'}},
  {key: 'modsNew', title: 'New and updated mods', color: '#18c6d0', kind: 'mods', mods: 'new', more: {section: 'mods', part: 'new'}},
  {key: 'genres', title: 'Genres', color: '#a77bff', kind: 'genres', items: () => Object.keys(GENRES)},
  {key: 'newest', title: 'New games', color: '#18c6d0', kind: 'games', items: () => allGames('newest'), more: {section: 'all', order: 'newest'}},
  {key: 'fixed', title: 'Recently fixed', color: '#2bd46b', kind: 'games', items: fixedGames},
  {key: 'free', title: 'Free games', color: '#4cc38a', kind: 'games', items: () => find('free', {}), more: {section: 'free'}},
  {key: 'psvr', title: 'PS VR', color: TYPES.psvr.color, kind: 'games', items: () => gamesOfList('psvr'), more: {section: 'psvr'}},
  {key: 'pc', title: 'PC VR', color: TYPES.openvr.color, kind: 'games', items: () => find('pc', {}), more: {section: 'pc'}},
  {key: 'uevr', title: 'Flat games in VR', color: TYPES.uevr.color, kind: 'games', items: () => find('flat', {}), more: {section: 'flat'}},
  {key: 'quest', title: 'Quest', color: TYPES.quest.color, kind: 'games', items: () => gamesOfList('quest'), more: {section: 'quest'}},
  {key: 'ps5vr', title: 'PS VR2', color: TYPES.ps5vr.color, kind: 'games', items: () => gamesOfList('ps5vr'), more: {section: 'ps5vr'}},
  {key: 'makers', title: 'Mod creators', color: '#a77bff', kind: 'makers', items: makers, more: {section: 'mods', part: 'makers'}},
  {key: 'horror', title: 'Horror', color: GENRES.h.color, kind: 'games', off: true, items: genre('h'), more: {section: 'all', filters: {genre: ['h']}}},
  {key: 'shooter', title: 'Shooters', color: GENRES.s.color, kind: 'games', off: true, items: genre('s'), more: {section: 'all', filters: {genre: ['s']}}},
  {key: 'racing', title: 'Racing', color: GENRES.r.color, kind: 'games', off: true, items: genre('r'), more: {section: 'all', filters: {genre: ['r']}}},
  {key: 'flying', title: 'Flying', color: GENRES.f.color, kind: 'games', off: true, items: genre('f'), more: {section: 'all', filters: {genre: ['f']}}},
];
const byKey = Object.fromEntries(ROWS.map(row => [row.key, row]));

/** Every row in the player's order: [{key, on}]. */
export function rowOrder(saved = prefs.homeRows) {
  const order = (Array.isArray(saved) ? saved : []).filter(one => byKey[one?.key]).map(({key, on}) => ({key, on: Boolean(on)}));
  ROWS.forEach((row, i) => {
    if (order.some(one => one.key === row.key)) return;
    const before = order.findIndex(one => one.key === ROWS[i - 1]?.key);
    order.splice(before < 0 ? (i ? order.length : 0) : before + 1, 0, {key: row.key, on: !row.off});
  });
  return order;
}
export const setRowOrder = order => setPref('homeRows', order);
export const rowOf = key => byKey[key];

const same = (a, b) => a.length === b.length && a.every((one, i) => one === b[i]);
const made = new Map();

/** The rows to show, without empty ones: [{...ROWS entry, items, total}]. A row that hasn't changed is the same object. */
export function homeRows() {
  const mods = Object.fromEntries(modRows().map(row => [row.key, row.mods]));
  const out = [];
  for (const {key, on} of rowOrder()) {
    if (!on) continue;
    const row = byKey[key], all = row.kind === 'mods' ? mods[row.mods] || [] : row.items();
    if (!all.length) continue;
    const items = row.kind === 'genres' ? all : all.slice(0, MOST), last = made.get(key);
    if (!last || last.total !== all.length || !same(last.items, items)) made.set(key, {...row, items, total: all.length});
    out.push(made.get(key));
  }
  return out;
}

/** The developers with most games here, [{index, name, count}]. */
let studios = null;
export function topDevelopers(count = 12) {
  if (!studios) {
    const counts = new Map();
    for (const game of allGames()) if (game.e !== undefined) counts.set(game.e, (counts.get(game.e) || 0) + 1);
    studios = [...counts].sort((a, b) => b[1] - a[1]).map(([index, n]) => ({index, name: DEVELOPERS[index], count: n}));
  }
  return studios.slice(0, count);
}
