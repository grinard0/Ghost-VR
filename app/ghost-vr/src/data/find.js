// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Finding games and mods as letters go in. Names are folded a slice at a time after the app has started, so the first
// letter typed doesn't wait for seventeen thousand of them; a longer search only looks through what the shorter one found.
import {allGames, familyOf, nameMatcher, VERSIONS} from '../catalog/index.js';
import {SECTIONS} from '../catalog/filter.js';
import {allMods, byPopular, titleOf} from './community.js';
import {getState, setPref} from './state.js';

/** Folds every name in the background, `slice` at a time. */
export function warmNames(slice = 250, wait = setTimeout) {
  const match = nameMatcher('a');
  let at = 0;
  const step = () => {
    for (const end = Math.min(VERSIONS.length, at + slice); at < end; at++) match(VERSIONS[at]);
    if (at < VERSIONS.length) wait(step, 30);
  };
  step();
}

let last = {query: '', games: null, from: null};
/** Every game with all the words in its name: those that start with the first word before the others, else best first. */
export function findGames(query) {
  const match = nameMatcher(query);
  if (!match) { last = {query: '', games: null, from: null}; return []; }
  const all = allGames();
  const narrower = last.games && last.from === all && last.query && query.startsWith(last.query);
  const hits = (narrower ? last.games : all).filter(game => match(game) || (game.v && familyOf(game).some(match)));
  last = {query, games: hits, from: all};
  return [...hits.filter(match.starts), ...hits.filter(game => !match.starts(game))];
}

export function findMods(query) {
  const match = nameMatcher(query);
  if (!match) return [];
  return allMods().filter(mod => match({k: `mod:${mod.id}`, n: `${titleOf(mod)} ${mod.game.n} ${mod.by}`})).sort(byPopular);
}

/** Names a search could go on to: the games found, then the mods, each once and never what's typed already. */
export function suggestions(query, games, mods, most = 6) {
  const typed = query.trim().toLowerCase(), names = new Map();
  for (const name of [...games.slice(0, most * 2).map(game => game.n), ...mods.slice(0, most).map(titleOf)]) {
    const key = name.toLowerCase();
    if (key !== typed && !names.has(key)) names.set(key, name);
    if (names.size === most) break;
  }
  return [...names.values()];
}

/** How many of the games found are in each part of the Catalog: {pc: 12, ...}. */
export function countSections(games) {
  const counts = {all: games.length};
  for (const {key, test} of SECTIONS) if (test) counts[key] = games.filter(game => familyOf(game).some(test)).length;
  return counts;
}

const KEPT = 8;
export const recentSearches = () => getState().prefs.searches || [];
export function rememberSearch(text) {
  const clean = text.trim();
  if (clean.length > 1) setPref('searches', [clean, ...recentSearches().filter(one => one.toLowerCase() !== clean.toLowerCase())].slice(0, KEPT));
}
export const forgetSearch = text => setPref('searches', recentSearches().filter(one => one !== text));
