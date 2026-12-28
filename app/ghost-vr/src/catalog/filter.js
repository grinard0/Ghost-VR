// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What the Catalog can be narrowed to. A section is one of the chips across its top; the filters come from Sort and
// Filter, a genre tile, a developer or a search, and all of them hold at once. Choices of one filter are "any of".
import {DEVELOPERS, allGames, familyOf, gamesWhere, nameMatcher, statusOf} from './index.js';
import {isInstalled} from '../data/console.js';
import {hasMods} from '../data/community.js';
import {CONTROLLERS, TYPES} from '../theme.js';

/** Letters of a game's `g` (tools/catalog/steam_facts.py), in the order they are offered. */
export const GENRES = {
  a: {label: 'Action', icon: 'fire', color: '#e5484d'}, s: {label: 'Shooter', icon: 'target', color: '#f2782a'},
  h: {label: 'Horror', icon: 'ghost', color: '#8a4bd8'}, v: {label: 'Adventure', icon: 'compass', color: '#2aa876'},
  p: {label: 'Puzzle', icon: 'puzzle', color: '#2f8fe8'}, m: {label: 'Music', icon: 'music', color: '#e0509f'},
  r: {label: 'Racing', icon: 'flag', color: '#d9a21b'}, f: {label: 'Flying', icon: 'plane', color: '#39a7c9'},
  i: {label: 'Simulation', icon: 'cube', color: '#6d7de0'}, o: {label: 'Sports', icon: 'ball', color: '#4fae45'},
  t: {label: 'Strategy', icon: 'chess', color: '#a9744a'}, g: {label: 'Role-playing', icon: 'sword', color: '#b8475f'},
  c: {label: 'Social', icon: 'people', color: '#25a9a0'}, x: {label: 'Experiences', icon: 'eye', color: '#7f8aa8'},
};

const type = game => game.t;
const wantsMod = game => game.t === 'other' && game.w === 'mod';
const FLAT = new Set(['uevr', 'refw', 'realvr', 'mod']);

export const SECTIONS = [
  {key: 'all', label: 'All'},
  {key: 'pc', label: 'PC VR', color: TYPES.openvr.color, test: game => type(game) === 'openvr' || type(game) === 'openxr' || (type(game) === 'other' && game.w !== 'mod')},
  {key: 'psvr', label: 'PS VR', color: TYPES.psvr.color, test: game => type(game) === 'psvr'},
  {key: 'ps5vr', label: 'PS VR2', color: TYPES.ps5vr.color, test: game => type(game) === 'ps5vr'},
  {key: 'flat', label: 'Flat to VR', color: TYPES.uevr.color, test: game => FLAT.has(type(game)) || wantsMod(game) || Boolean(game.m?.includes('mod'))},
  {key: 'quest', label: 'Quest', color: TYPES.quest.color, test: game => type(game) === 'quest'},
  {key: 'mods', label: 'Mods', color: '#ffcb45'},
  {key: 'free', label: 'Free', color: '#4cc38a', test: game => isFree(game)},
];

/** Free to play for good: not a demo or a program. */
export const isFree = game => Boolean(game.f?.includes('free') && !game.f.includes('demo') && !game.f.includes('app'));

const platformOf = game => ({psvr: 'ps4', ps5vr: 'ps5', quest: 'quest'}[game.t] || 'pc');

/** The rows of Sort and Filter: each has choices of which several can be on, or is a switch. */
export const FILTERS = [
  {key: 'platform', label: 'Platform', choices: {pc: 'PC', ps5: 'PS5', ps4: 'PS4', quest: 'Quest'}, has: (game, value) => platformOf(game) === value},
  {key: 'type', label: 'VR type', choices: Object.fromEntries(['openvr', 'openxr', 'uevr', 'refw', 'realvr', 'mod', 'psvr', 'ps5vr', 'quest'].map(key => [key, TYPES[key].label])),
    has: (game, value) => type(game) === value},
  {key: 'genre', label: 'Genre', choices: Object.fromEntries(Object.entries(GENRES).map(([key, {label}]) => [key, label])), has: (game, value) => Boolean(game.g?.includes(value))},
  {key: 'status', label: 'Status', choices: {works: 'Works', untested: 'Not tried yet', fails: 'Doesn’t work', parked: 'On hold'}, has: (game, value) => statusOf(game) === value},
  {key: 'controls', label: 'Controllers', choices: Object.fromEntries(['mc', 'pad', 'move', 'ds4', 'aim', 'kbm'].map(key => [key, CONTROLLERS[key]])), has: (game, value) => Boolean(game.c?.includes(value))},
  {key: 'mods', label: 'Has mods', on: hasMods},
  {key: 'coop', label: 'Multiplayer', on: game => Boolean(game.f?.includes('coop'))},
  {key: 'free', label: 'Free', on: isFree},
  {key: 'away', label: 'Hide what’s installed', on: game => !isInstalled(game)},
];

export const ORDERS = {standing: 'Best first', popular: 'Most played', newest: 'Newest', name: 'A to Z'};

const byKey = Object.fromEntries(FILTERS.map(filter => [filter.key, filter]));
const chosen = value => (Array.isArray(value) ? value.length > 0 : Boolean(value));

/** Turns a choice (or a switch, without a value) of a filter on or off; gives the new filters. */
export function toggleFilter(filters, key, value) {
  const next = {...filters};
  if (value === undefined) next[key] = !filters[key];
  else {
    const on = filters[key] || [];
    next[key] = on.includes(value) ? on.filter(one => one !== value) : [...on, value];
  }
  if (!chosen(next[key])) delete next[key];
  return next;
}

/** What is on, as chips to take off again: {key, value, label}. */
export function activeFilters(filters) {
  const out = [];
  if (filters.query) out.push({key: 'query', label: `“${filters.query}”`});
  if (filters.dev !== undefined) out.push({key: 'dev', label: DEVELOPERS[filters.dev]});
  for (const {key, label, choices} of FILTERS) {
    if (!chosen(filters[key])) continue;
    if (choices) for (const value of filters[key]) out.push({key, value, label: choices[value]});
    else out.push({key, label});
  }
  return out;
}

export function dropFilter(filters, {key, value}) {
  if (value !== undefined) return toggleFilter(filters, key, value);
  const next = {...filters};
  delete next[key];
  return next;
}

/** One test for all of them, or null when nothing narrows the list. */
export function testOf(filters) {
  const tests = [];
  for (const [key, value] of Object.entries(filters)) {
    if (!chosen(value) && key !== 'dev') continue;
    if (key === 'query') { const match = nameMatcher(value); if (match) tests.push(match); }
    else if (key === 'dev') tests.push(game => game.e === value);
    else if (byKey[key]?.choices) tests.push(game => value.some(one => byKey[key].has(game, one)));
    else if (byKey[key]) tests.push(byKey[key].on);
  }
  return tests.length ? game => tests.every(test => test(game)) : null;
}

/**
 * The games of a section that pass the filters, in an order. One entry per game: of a game whose versions fit in
 * more than one way, the best of those that do.
 */
export function find(section, filters, order = 'standing') {
  const part = SECTIONS.find(one => one.key === section)?.test, test = testOf(filters);
  if (!part && !test) return allGames(order);
  const fits = game => (!part || part(game)) && (!test || test(game));
  const list = part ? gamesWhere(section, part, order) : gamesWhere('every', () => true, order);
  const found = test ? list.filter(test) : list;
  return found.filter(game => familyOf(game).find(fits) === game);
}
