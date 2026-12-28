// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Typing: what each key does to the text (data/edittext.js), Square held (ui/hold.js), what a search finds as letters go
// in and the searches it remembers (data/find.js), against a plain string and a plain search.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {app, appFile} from './appmodules.mjs';

const {LAYOUTS, after, before, edit, editor, textOf} = await app('data/edittext.js');
const {pace, whileHeld} = await app('ui/hold.js');
const index = await app('catalog/index.js'), find = await app('data/find.js');
const typed = (text, state = editor()) => [...text].reduce((s, key) => edit(s, {type: 'insert', text: key}), state);

test('letters, deleting and the caret against a plain string', () => {
  let state = editor(), text = [], at = 0, seed = 7;
  const next = most => { seed = (seed * 1103515245 + 12345) % 2147483648; return seed % most; };
  for (let i = 0; i < 4000; i++) {
    const what = next(10);
    if (what < 5) { const key = ['a', 'Z', ' ', '😀', 'é', '7'][next(6)]; state = edit(state, {type: 'insert', text: key}); text.splice(at, 0, key); at += 1; }
    else if (what < 7) { state = edit(state, {type: 'delete'}); if (at) { text.splice(at - 1, 1); at -= 1; } }
    else if (what < 9) { const by = next(2) ? 1 : -1; state = edit(state, {type: 'move', by}); at = Math.max(0, Math.min(text.length, at + by)); }
    else if (text.length > 30) { state = edit(state, {type: 'clear'}); text = []; at = 0; }
    assert.equal(textOf(state), text.join(''));
    assert.equal(before(state), text.slice(0, at).join(''));
    assert.equal(after(state), text.slice(at).join(''));
  }
});

test('a capital counts once; a ready text goes in whole, as it is', () => {
  const state = edit(editor(), {type: 'shift'});
  assert.equal(textOf(typed('ab', state)), 'Ab');
  assert.equal(textOf(edit(edit(editor(), {type: 'shift'}), {type: 'insert', text: '.com'})), '.com');
  assert.equal(edit(edit(editor(), {type: 'shift'}), {type: 'shift'}).shift, false);
});

test('nothing to do changes nothing, so nothing is drawn again', () => {
  const empty = editor();
  for (const action of [{type: 'delete'}, {type: 'move', by: 1}, {type: 'move', by: -1}, {type: 'clear'}, {type: 'other'}]) assert.equal(edit(empty, action), empty);
  const end = editor('ab');
  assert.equal(edit(end, {type: 'move', by: 1}), end);
  assert.equal(textOf(edit(end, {type: 'set', text: 'xyz'})), 'xyz');
});

test('every layout has four rows of ten different keys, letters and digits in both', () => {
  for (const [name, rows] of Object.entries(LAYOUTS)) {
    assert.deepEqual(rows.map(row => [...row].length), [10, 10, 10, 10], name);
    assert.equal(new Set(rows.join('')).size, 40, name);
  }
  for (const name of ['abc', 'qwerty']) for (const key of 'abcdefghijklmnopqrstuvwxyz0123456789-.') assert.ok(LAYOUTS[name].join('').includes(key), `${name} ${key}`);
  const all = LAYOUTS.abc.join('') + LAYOUTS.symbols.join('');
  for (const key of ':/@_-+=&?%#.') assert.ok(all.includes(key), `${key} for links and passwords`);
});

test('Square held: one press waits, then it goes on faster and faster, and stops with the button', () => {
  let time = 0, tick = null, held = true, steps = [];
  const options = {held: () => held, now: () => time, every: run => { tick = run; return 1; }, clear: () => { tick = null; }};
  const run = ms => { for (const end = time + ms; time < end && tick; time += 16) tick(); };
  whileHeld('square', () => { steps.push(time); return true; }, options);
  run(360); assert.equal(steps.length, 0, 'a tap deletes one only');
  run(3000);
  const waits = steps.slice(1).map((at, i) => at - steps[i]);
  assert.ok(waits[0] >= 110 && waits.at(-1) <= 48 && waits.every((wait, i) => !i || wait <= waits[i - 1] + 16), waits.join(' '));
  assert.ok(pace(0) > pace(5) && pace(5) > pace(20));
  held = false; const count = steps.length; run(500);
  assert.equal(steps.length, count); assert.equal(tick, null);
  held = true; steps = []; let left = 3;
  whileHeld('square', () => { steps.push(time); return --left > 0; }, options);
  run(3000); assert.equal(steps.length, 3, 'stops when nothing is left');
  const stop = whileHeld('square', () => { throw new Error('stopped'); }, options); stop(); assert.equal(tick, null);
});

test('a search finds what a plain search finds, while typing and while deleting', () => {
  const fold = index.fold, names = new Map(index.VERSIONS.map(g => [g, fold(g.n)]));
  const plain = query => { const words = query.split(' ').map(fold).filter(Boolean); return index.GAMES.filter(g => index.familyOf(g).some(one => words.every(word => names.get(one).includes(word)))); };
  for (const query of ['half life', 'resident evil', 'zz top', 'é', '7']) {
    const steps = [...query].map((_, i) => query.slice(0, i + 1));
    for (const text of [...steps, ...steps.toReversed().slice(1), 'h']) {
      const found = find.findGames(text), slow = text.trim() ? plain(text) : [];
      assert.equal(new Set(found).size, found.length);
      assert.equal(found.length, slow.length, text);
      const have = new Set(found);
      assert.ok(slow.every(g => have.has(g)), text);
    }
  }
  assert.deepEqual(find.findGames('  '), []);
  assert.match(find.findGames('beat')[0].n, /^beat/i);
});

test('mods are found by their name, game and maker', () => {
  const mods = find.findMods('vr'); assert.ok(mods.length > 5);
  const one = mods[0];
  assert.ok(find.findMods(one.game.n).includes(one) && find.findMods(one.by).includes(one));
  assert.deepEqual(find.findMods(''), []);
});

test('suggestions: each name once, never what is typed', () => {
  const games = find.findGames('beat saber'), names = find.suggestions('Beat Saber', games, []);
  assert.ok(names.every(name => name.toLowerCase() !== 'beat saber'));
  assert.equal(new Set(names.map(name => name.toLowerCase())).size, names.length);
  assert.ok(find.suggestions('a', find.findGames('a'), find.findMods('a')).length === 6);
});

test('the chips count what the Catalog shows', async () => {
  const filter = await app('catalog/filter.js'), games = find.findGames('dead'), counts = find.countSections(games);
  for (const {key, test: part} of filter.SECTIONS) if (part) assert.equal(counts[key], games.filter(g => index.familyOf(g).some(part)).length, key);
  assert.equal(counts.all, games.length);
});

test('recent searches: newest first, once each, eight at most, forgotten one at a time', () => {
  for (const text of ['a', ' alyx ', 'beat', 'Alyx', 'c1', 'c2', 'c3', 'c4', 'c5', 'c6', 'c7']) find.rememberSearch(text);
  assert.deepEqual(find.recentSearches(), ['c7', 'c6', 'c5', 'c4', 'c3', 'c2', 'c1', 'Alyx']);
  find.forgetSearch('c4');
  assert.equal(find.recentSearches().length, 7);
});

test('names fold in the background without stopping', () => {
  let slices = 0;
  find.warmNames(1000, step => { slices += 1; step(); });
  assert.equal(slices, Math.ceil(index.VERSIONS.length / 1000) - 1);
});

test('every question the app asks has a kind the keyboard knows', () => {
  const kinds = new Set(['text', 'password', 'number', ...Object.keys({url: 1, address: 1, email: 1})]), asked = [];
  for (const file of ['ui/sharefix.jsx', 'screens/add.jsx', 'screens/game.jsx', 'screens/settings.jsx', 'screens/nexus.jsx', 'screens/stream.jsx'])
    for (const [, kind] of appFile(file).matchAll(/kind: '(\w+)'(?=[^}]*placeholder)/g)) asked.push(kind);
  assert.ok(asked.length >= 2 && asked.every(kind => kinds.has(kind)), asked.join(' '));
  const keyboard = appFile('screens/keyboard.jsx');
  for (const kind of ['url', 'address', 'email']) assert.match(keyboard, new RegExp(`^  ${kind}: \\[`, 'm'));
});
