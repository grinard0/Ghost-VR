// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Catalog's ready-made orders and its filters against plain slow versions over the real catalog: the same games in
// the same places, one entry per game, a game added later or one that starts working in its place.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {app} from './appmodules.mjs';

const index = await app('catalog/index.js'), {createOrders, unpack} = await app('catalog/order.js');
const LISTED = [...index.VERSIONS];   // before the filters load the mods, which add games of their own
const filter = await app('catalog/filter.js');
const {similar, likeness} = await app('catalog/similar.js');
const {VERSIONS, GAMES, DEVELOPERS, familyOf} = index;
const data = (await app('catalog/catalog.json')).default;

// The plain versions, written on their own.
const plain = n => { const p = n.normalize('NFKD').replace(/\p{M}/gu, '').toLowerCase(); return p.replace(/^[^a-z0-9]+/, '') || `\uffff${p}`; };
const names = new Map(VERSIONS.map(g => [g, plain(g.n)])), nameOf = g => names.get(g) ?? plain(g.n);
const text = (a, b) => (a < b ? -1 : a > b ? 1 : 0);
const Q = {well: 0, ok: 1, poor: 2}, R = {works: 0, untested: 1, fails: 2, parked: 3};
const day = g => g.d || (g.y ? Math.trunc((g.y - 2010) * 365.25) + 182 : -9999);
const name = (a, b) => text(nameOf(a), nameOf(b)) || text(a.n, b.n);
const popular = (a, b) => ((b.p || 0) - (a.p || 0)) || ((Q[a.q] ?? 3) - (Q[b.q] ?? 3)) || name(a, b);
const newest = (a, b) => (day(b) - day(a)) || name(a, b);
const status = g => g.s || 'untested';
const standing = (a, b) => (R[status(a)] - R[status(b)]) || popular(a, b);
const SLOW = {name, popular, newest, standing};
/** The same games, in an order the slow comparison agrees with. */
const same = (fast, slow, compare, what) => {
  assert.equal(fast.length, slow.length, `${what}: how many`);
  assert.equal(new Set(fast).size, fast.length, `${what}: each once`);
  const wanted = new Set(slow);
  assert.ok(fast.every(g => wanted.has(g)), `${what}: the same games`);
  for (let i = 1; i < fast.length; i++) if (compare(fast[i - 1], fast[i]) > 0) assert.fail(`${what} at ${i}: ${fast[i - 1].n} before ${fast[i].n}`);
};

for (const key of Object.keys(SLOW)) test(`${key}: every version once, as a plain sort has them`, () => {
  const orders = createOrders(LISTED, data.orders, {status, before: SLOW});
  same(orders.all(key), LISTED, SLOW[key], key);
  same(orders.of(key, g => g.t === 'uevr'), LISTED.filter(g => g.t === 'uevr'), SLOW[key], `${key}, one type`);
});

test('packed orders hold every place once', () => {
  for (const [key, packed] of Object.entries(data.orders)) {
    const places = unpack(packed);
    assert.equal(places.length, LISTED.length, key);
    assert.equal(new Set(places).size, places.length, key);
  }
});

test('games added later land in their place, before and after an order was used', () => {
  const versions = [...LISTED], orders = createOrders(versions, data.orders, {status, before: SLOW});
  orders.all('standing'); orders.all('name');
  versions.push({k: 'x:1', n: 'mIDDLE of the alphabet', t: 'mod', y: 2024, p: 5000}, {k: 'x:2', n: '(Zz)', t: 'mod'});
  for (const key of Object.keys(SLOW)) same(orders.all(key), versions, SLOW[key], key);
});

test('a game that starts working moves up after refresh', () => {
  const works = new Set(), orders = createOrders(LISTED, data.orders, {status: g => (works.has(g.k) ? 'works' : status(g)), before: SLOW});
  orders.all('standing');
  const late = LISTED.find(g => status(g) === 'untested' && !g.p);
  works.add(late.k); orders.refresh();
  const all = orders.all('standing');
  assert.ok(all.indexOf(late) < all.findIndex(g => status(g) === 'untested' && g !== late));
});

// --- sections and filters
const platform = g => ({psvr: 'ps4', ps5vr: 'ps5', quest: 'quest'}[g.t] || 'pc');
const FLAT = ['uevr', 'refw', 'realvr', 'mod'];
const isFree = g => (g.f || []).includes('free') && !g.f.includes('demo') && !g.f.includes('app');
const IN = {
  all: () => true, pc: g => g.t === 'openvr' || g.t === 'openxr' || (g.t === 'other' && g.w !== 'mod'), psvr: g => g.t === 'psvr', ps5vr: g => g.t === 'ps5vr',
  flat: g => FLAT.includes(g.t) || (g.t === 'other' && g.w === 'mod') || (g.m || []).includes('mod'), quest: g => g.t === 'quest', free: isFree,
};
const CASES = [{}, {platform: ['pc']}, {platform: ['ps4', 'quest']}, {type: ['uevr', 'openxr']}, {genre: ['h']}, {genre: ['h', 's'], status: ['works']}, {controls: ['pad']},
  {coop: true}, {free: true}, {dev: 0}, {dev: 3, platform: ['pc']}, {query: 'half life'}, {query: 'the', genre: ['r'], free: true}, {away: true, status: ['fails']}];
const FILTER = {
  platform: (g, v) => v.includes(platform(g)), type: (g, v) => v.includes(g.t), genre: (g, v) => v.some(one => (g.g || '').includes(one)), status: (g, v) => v.includes(status(g)),
  controls: (g, v) => v.some(one => (g.c || []).includes(one)), coop: g => (g.f || []).includes('coop'), free: isFree, away: () => true, dev: (g, v) => g.e === v,
  query: (g, v) => v.split(' ').every(word => g.n.normalize('NFKD').toLowerCase().replace(/[^a-z0-9]+/g, '').includes(word)),
};
for (const section of Object.keys(IN)) test(`${section}: each filter finds the same games as going through all of them`, () => {
  for (const filters of CASES) for (const order of ['standing', 'name']) {
    const fits = g => IN[section](g) && Object.entries(filters).every(([key, value]) => FILTER[key](g, value));
    const slow = GAMES.map(head => familyOf(head).find(fits)).filter(Boolean);
    same(filter.find(section, filters, order), slow, SLOW[order], `${section} ${JSON.stringify(filters)} ${order}`);
  }
});

test('every section and every choice of a filter has a label, and finds something', () => {
  for (const {key, label, test: part} of filter.SECTIONS) { assert.ok(label, key); if (part) assert.ok(filter.find(key, {}).length > 20, key); }
  for (const one of filter.FILTERS) {
    assert.ok(one.label, one.key);
    for (const [value, label] of Object.entries(one.choices || {})) assert.ok(label && filter.find('all', {[one.key]: [value]}).length, `${one.key} ${value}`);
  }
  assert.ok(Object.values(filter.ORDERS).every(Boolean));
  assert.ok(Object.keys(filter.GENRES).every(letter => GAMES.some(g => g.g?.includes(letter))), 'every genre has games');
  assert.ok(GAMES.every(g => [...(g.g || '')].every(letter => filter.GENRES[letter])), 'every game’s genres are known');
  assert.ok(DEVELOPERS.length > 100 && GAMES.every(g => g.e === undefined || DEVELOPERS[g.e]));
});

test('filters go on and off, and their chips take them off one at a time', () => {
  let on = filter.toggleFilter({}, 'genre', 'h');
  on = filter.toggleFilter(filter.toggleFilter(on, 'genre', 's'), 'free');
  on = {...on, query: 'zero', dev: 0};
  assert.deepEqual(filter.activeFilters(on).map(chip => chip.label), ['“zero”', DEVELOPERS[0], 'Horror', 'Shooter', 'Free']);
  for (const chip of filter.activeFilters(on)) on = filter.dropFilter(on, chip);
  assert.deepEqual(on, {});
  assert.equal(filter.testOf(on), null);
  assert.ok(filter.testOf({dev: 0}), 'the first developer is a filter too');
});

test('favourites and installed games in an order, with the player’s own games first', () => {
  const some = [VERSIONS[500], VERSIONS[20], VERSIONS[9000]], own = {k: 'pc:mine', n: 'Mine', t: 'other', i: {}};
  same(index.inOrder(some, 'name'), some, name, 'some');
  const all = index.inOrder([...some, own], 'name');
  assert.equal(all[0], own);
  assert.equal(all.length, 4);
});

test('letters from A to Z', () => {
  assert.equal(index.letterOf({n: '!N1GHT'}), 'N');
  assert.equal(index.letterOf({n: 'Élan'}), 'E');
  assert.equal(index.letterOf({n: '2MD'}), '#');
  assert.equal(index.letterOf({n: '新'}), '#');
});

test('more like this: alike, never itself, never one that doesn’t work', () => {
  const wanted = GAMES.filter(g => g.g && g.p).sort(popular).slice(0, 60);
  for (const game of wanted) {
    const found = similar(game), own = new Set(familyOf(game));
    assert.ok(found.length > 0 && found.length <= 16, game.n);
    assert.ok(found.every(other => !own.has(other) && other.s !== 'fails' && other.t !== 'other' && likeness(game, other) > 0), game.n);
    assert.equal(new Set(found).size, found.length);
  }
  assert.deepEqual(similar({k: 'none', n: 'No genre', t: 'openvr'}), []);
});
