// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What the pages show and where it comes from: a saved state of 1.4.16 opened as it was, Home's rows and their order,
// the charts and the news with no, a wrong and a good answer, a store's text and screenshots, Check this PS5's answers,
// a download's error in words, long texts in pieces.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {app, ps5} from './appmodules.mjs';

// As 1.4.16 writes it (app/ghost-vr/src/data/state.js there): favourites, reports, an added game and every setting.
const OLD = {
  favourites: ['steam:546560', 'gone:1'], recent: ['steam:546560'], swapped: ['ps4:CUSA12392'], sent: [{id: 12, key: 'steam:546560'}],
  custom: [{k: 'pc:my-game', n: 'My game', t: 'uevr', custom: true, i: {}}],
  prefs: {sounds: false, vibration: true, motion: false, lightBar: false, music: false, installTo: 'usb0', howTo: true, tvSound: true, steamKeep: true,
    sfpcAddress: '192.168.1.20', tgovrAutoload: false, fixesUsed: {'steam:546560': 5}, nexusKeyHint: 'x'},
};
ps5.files.set('/data/ghostvr/state.json', JSON.stringify(OLD));
const state = await app('data/state.js'), index = await app('catalog/index.js');

test('a saved state of 1.4.16 opens as it was, with the new settings beside it', () => {
  const now = state.getState();
  for (const key of ['favourites', 'recent', 'swapped', 'sent', 'custom']) assert.deepEqual(now[key], OLD[key], key);
  for (const [key, value] of Object.entries(OLD.prefs)) assert.deepEqual(state.prefs[key], value, key);
  assert.deepEqual([state.prefs.menuMusic, state.prefs.musicVolume, state.prefs.uiSize, state.prefs.theme, state.prefs.startTab], [true, 30, 'medium', 'night', 'home']);
  assert.equal(index.gameByKey('pc:my-game').n, 'My game');
});

test('it is saved whole, with nothing lost', async () => {
  state.setPref('theme', 'plum');
  await new Promise(done => setTimeout(done, 500));
  const saved = JSON.parse(ps5.files.get('/data/ghostvr/state.json'));
  assert.deepEqual(saved.prefs, {...state.prefs, theme: 'plum'});
  for (const [key, value] of Object.entries(OLD.prefs)) assert.deepEqual(saved.prefs[key], value, key);
  assert.deepEqual(saved.favourites, OLD.favourites);
  assert.ok(!ps5.files.has('/data/ghostvr/state.json.tmp'));
});

test('a setting that isn’t one falls back', async () => {
  const look = await app('ui/look.js');
  assert.equal(look.themeKey(), 'plum');
  state.prefs.theme = 'neon'; state.prefs.uiSize = 'huge'; state.prefs.accent = 'none';
  assert.deepEqual([look.themeKey(), look.sizeKey(), look.accentKey()], ['night', 'medium', 'game']);
  Object.assign(state.prefs, {theme: 'night', uiSize: 'medium', accent: 'game'});
});

test('every look has all colours, and its text can be read on them', async () => {
  const {THEMES, SIZES, COLOR, PANE_INK, paleOf, ACCENTS, setLook, px, tint, fontSize, view} = await app('ui/look.js');
  const light = hex => { const [r, g, b] = [1, 3, 5].map(i => parseInt(hex.slice(i, i + 2), 16) / 255).map(c => (c <= 0.03928 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4)); return 0.2126 * r + 0.7152 * g + 0.0722 * b; };
  const contrast = (a, b) => { const [x, y] = [light(a), light(b)].sort((m, n) => n - m); return (x + 0.05) / (y + 0.05); };
  for (const [key, {colors, label}] of Object.entries(THEMES)) {
    assert.ok(label && Object.values(colors).every(color => /^#[0-9a-f]{6}$/.test(color)), key);
    for (const on of ['ink', 'panel', 'raised']) { assert.ok(contrast(colors.snow, colors[on]) > 10, `${key} snow on ${on}`); assert.ok(contrast(colors.soft, colors[on]) > 7, `${key} soft on ${on}`); assert.ok(contrast(colors.muted, colors[on]) > 4.5, `${key} muted on ${on}: ${contrast(colors.muted, colors[on])}`); }
  }
  for (const color of ['#ffffff', '#ff8a00', '#22c3dd', '#101010', ...Object.values(ACCENTS).map(one => one.color).filter(Boolean)]) assert.ok(contrast(PANE_INK, paleOf(color, 0.74)) > 7, `ink on a pane of ${color}`);
  for (const size of Object.keys(SIZES)) {
    setLook('uiSize', size);
    assert.ok(fontSize(18) >= 15 && fontSize(24) <= 24 * 1.1, size);
    assert.ok(Math.abs(px(view.w) - 1920) <= 2 && Math.abs(px(view.h) - 1080) <= 2, `${size} fills the screen`);
  }
  setLook('uiSize', 'medium'); setLook('theme', 'black');
  assert.equal(tint('#070a15cc'), '#000000cc'); assert.equal(tint('#123456'), '#123456'); assert.equal(COLOR.ink, '#000000');
  setLook('theme', 'night');
});

const rows = await app('data/homerows.js'), charts = await app('data/charts.js');
const keys = order => order.map(one => one.key);

test('Home’s rows: as made, then as the player put them', () => {
  assert.deepEqual(keys(rows.rowOrder(undefined)), keys(rows.ROWS));
  assert.deepEqual(rows.rowOrder(undefined).filter(one => !one.on).map(one => one.key), rows.ROWS.filter(one => one.off).map(one => one.key));
  const mine = rows.rowOrder(undefined).toReversed().map((one, i) => ({...one, on: i % 2 === 0}));
  assert.deepEqual(rows.rowOrder(mine), mine);
  for (const broken of [null, 'x', 5, {}, [null, 3, {key: 'nothing'}]]) assert.deepEqual(keys(rows.rowOrder(broken)), keys(rows.ROWS));
});

test('a row a later version adds goes after the one before it', () => {
  for (const [i, added] of rows.ROWS.entries()) {
    const saved = rows.rowOrder(undefined).filter(one => one.key !== added.key), order = keys(rows.rowOrder(saved));
    assert.equal(order.length, rows.ROWS.length);
    assert.equal(order[order.indexOf(added.key) - 1], rows.ROWS[i - 1]?.key, added.key);
  }
  const moved = [{key: 'quest', on: true}, {key: 'yours', on: false}];
  assert.deepEqual(keys(rows.rowOrder(moved)).slice(0, 2), ['quest', 'ps5vr']);
  assert.equal(new Set(keys(rows.rowOrder(moved))).size, rows.ROWS.length);
});

test('a row shows what its list holds, no row is empty, and one that didn’t change stays the same', () => {
  const first = rows.homeRows(), again = rows.homeRows();
  assert.ok(first.length >= 10);
  assert.ok(first.every((row, i) => row === again[i] && row.items.length && row.items.length <= Math.max(20, row.kind === 'genres' ? 99 : 0) && row.total >= row.items.length));
  assert.ok(!first.some(row => ['trending', 'fixed'].includes(row.key)), 'no charts yet: no rows for them');
  assert.ok(first.find(row => row.key === 'favourites').total === 1, 'a favourite that’s gone from the catalog is left out');
  assert.ok(rows.topDevelopers(12).every((one, i, all) => one.name && (!i || one.count <= all[i - 1].count)));
});

test('charts: none, broken, wrong and good answers', async () => {
  const some = index.allGames('popular').slice(0, 40).map(game => game.k);
  for (const bad of [null, 5, 'x', [], {}, {trending: 'x', fixed: 3}, {trending: [1, null, {}, 'nothing:1'], fixed: [['nothing:1', '1.0.0', '2026-01-01'], [some[0], 'v1', '2026-01-01'], [some[0], '1.0.0', 'today'], 'x', null]}])
    assert.deepEqual(charts.checkCharts(bad), {trending: [], fixed: []});
  const good = charts.checkCharts({trending: [...some, some[0]], fixed: [[some[1], '1.4.9', '2026-12-21'], [some[1], '1.4.2', '2026-12-19'], [some[2], '1.4.2', '2026-12-19']]});
  assert.deepEqual(good, {trending: some.slice(0, 30), fixed: [[some[1], '1.4.9', '2026-12-21'], [some[2], '1.4.2', '2026-12-19']]});
  let told = 0; const stop = charts.subscribeCharts(() => { told += 1; });
  for (const answer of [null, {status: 500}, {body: '<html>'}]) { ps5.answer = () => answer; await charts.refreshCharts(); }
  assert.equal(told, 0); assert.match(ps5.notes(), /charts: /);
  ps5.answer = () => ({body: {trending: some.slice(0, 5), fixed: [[some[1], '1.4.9', '2026-12-21']]}});
  await charts.refreshCharts(); await charts.refreshCharts();
  assert.equal(told, 1, 'the same answer again draws nothing');
  assert.deepEqual(charts.trendingGames().map(game => game.k), some.slice(0, 5));
  assert.deepEqual(charts.fixOf(some[1]), {version: '1.4.9', day: '2026-12-21'}); assert.equal(charts.fixOf(some[2]), null);
  assert.deepEqual(rows.homeRows().filter(row => ['trending', 'fixed'].includes(row.key)).map(row => row.total), [5, 1]);
  assert.ok(ps5.files.has('/data/ghostvr/charts.json'));
  ps5.answer = () => ({status: 502}); await charts.refreshCharts();
  assert.equal(charts.trendingGames().length, 5, 'what is known stays');
  stop();
});

const news = await app('data/news.js');
test('release notes: headings, points, wrapped lines, links; tables and code left out', () => {
  assert.deepEqual(news.partsOf('Intro **bold**\nwrapped.\n\n## New\n- One [link](https://x.y) `code`\n  goes on\n* Two\n\n| a | b |\n|---|---|\n\n### Empty\n\n## Fixed\r\n1.4 text ![p](u) *soft*\n'), [
    {title: '', lines: [{text: 'Intro bold wrapped.', point: false}]},
    {title: 'New', lines: [{text: 'One link code goes on', point: true}, {text: 'Two', point: true}]},
    {title: 'Fixed', lines: [{text: '1.4 text soft', point: false}]},
  ]);
  assert.deepEqual(news.partsOf('## After\n1. Open it\n   and wait.\n2. Look at 3. too\n'), [
    {title: 'After', lines: [{text: '1. Open it and wait.', point: false}, {text: '2. Look at 3. too', point: false}]},
  ]);
  for (const nothing of [null, undefined, '', '\n\n', '---']) assert.deepEqual(news.partsOf(nothing), []);
});

test('news: GitHub’s list, drafts and other tags left out, kept for later', async () => {
  assert.deepEqual(news.checkNews({message: 'rate limit'}), []);
  ps5.answer = () => null; assert.deepEqual(await news.refreshNews(), []);
  ps5.answer = url => (/api\.github\.com/.test(url) ? {body: [{tag_name: 'v1.4.16', published_at: '2026-12-27T23:28:00Z', body: '## Firmware\n- 14.00'}, {tag_name: 'v9.9.9', draft: true, body: 'x'}, {tag_name: 'fix-1.4.15-1', body: 'x'}, null]} : null);
  const list = await news.refreshNews();
  assert.deepEqual(list, [{version: '1.4.16', day: '2026-12-27', parts: [{title: 'Firmware', lines: [{text: '14.00', point: true}]}]}]);
  ps5.answer = () => ({status: 403, body: {message: 'rate limit'}});
  assert.equal(await news.refreshNews(), list, 'what is known stays');
  assert.deepEqual(JSON.parse(ps5.files.get('/data/ghostvr/news.json')), list);
});

const about = await app('data/about.js');
test('a store’s text without its markup, cut after a sentence', () => {
  assert.equal(about.plainText('<b>A &amp; B</b>&nbsp;&#39;c&#x27; &rsquo;s &unknown; &trade;'), 'A & B \'c\' ’s &unknown; ™');
  assert.equal(about.opening('Short.'), 'Short.');
  const long = `${'One sentence here. '.repeat(40)}`;
  assert.ok(about.opening(long).length <= 420 && about.opening(long).endsWith('here.'));
  assert.ok(about.opening('word '.repeat(200)).endsWith('word…'));
});

test('Steam’s answer, and one that isn’t', () => {
  const shot = n => ({path_thumbnail: `https://s/${n}.jpg`, path_full: `https://s/${n}-full.jpg`});
  const answer = {620: {success: true, data: {short_description: 'A &quot;game&quot;.', developers: ['Valve'], release_date: {date: '18 Apr, 2011'}, screenshots: [shot(1), {path_thumbnail: 'http://s/x.jpg', path_full: 'https://s/x'}, null, ...Array.from({length: 20}, (_, i) => shot(i + 2))],
    pc_requirements: {minimum: '<li><strong>Storage:</strong> 8 GB available space</li>'}}}};
  const read = about.fromSteam(answer, 620);
  assert.deepEqual({...read, shots: read.shots.length}, {text: 'A "game".', shots: 12, maker: 'Valve', released: '18 Apr, 2011', size: '8 GB'});
  assert.ok(read.shots.every(one => one.thumb.startsWith('https://')));
  for (const bad of [null, {}, {620: {success: false}}, [], 'x']) assert.equal(about.fromSteam(bad, 620), null);
  assert.deepEqual(about.fromSteam({1: {success: true, data: {pc_requirements: []}}}, 1), {text: '', shots: [], maker: '', released: '', size: ''});
  assert.deepEqual(['3000 MB', '900 mb', '1500MB', '12 GB', '7.5 gb', '1,5 GB'].map(about.sizeText), ['3 GB', '900 MB', '1.5 GB', '12 GB', '7.5 GB', '1,5 GB']);
  assert.equal(about.fromMeta(null), null);
  assert.deepEqual(about.fromMeta({display_long_description: '# Loud\n**SHOUT**\nA *calm* line.\n- point', publisher_name: 'Me', release_date: 1600000000, requiredSpaceAdjustedFormatted: '1.2 GB'}),
    {text: 'A calm line.', shots: [], maker: 'Me', released: '2020', size: '1.2 GB'});
});

test('a game’s page asks once, keeps the answer, and shows it without a network', async () => {
  const game = index.gameByKey('steam:546560'); assert.ok(game);
  assert.equal(about.aboutNow(game), null);
  ps5.answer = () => null; assert.equal(await about.loadAbout(game), null);
  ps5.asked.length = 0;
  ps5.answer = () => ({body: {546560: {success: true, data: {short_description: 'Kept.'}}}});
  const [one, two] = await Promise.all([about.loadAbout(game), about.loadAbout(game)]);
  assert.equal(one.text, 'Kept.'); assert.equal(two, one); assert.equal(ps5.asked.length, 1);
  assert.doesNotMatch(ps5.asked[0], /console|id=(?!s)/, 'nothing about the console goes along');
  ps5.answer = () => null;
  assert.equal((await about.loadAbout(game)).text, 'Kept.'); assert.equal(ps5.asked.length, 1);
  assert.equal(about.sourceOf({k: 'pc:x', n: 'x', t: 'other', i: {}}), null);
});

const check = await app('data/check.js');
test('Check this PS5: firmware and space in words', () => {
  const answer = text => { const {state: how, line} = check.firmwareAnswer(text); assert.ok(line); return how; };
  for (const known of check.PROFILED) assert.equal(answer(known), 'ok', known);
  assert.deepEqual(['14.23', '14.00', '14.42', '13.60', '9.00', '7.61'].map(answer), Array(6).fill('ok'));
  assert.equal(answer('14.10'), 'warn'); assert.equal(answer('4.03'), 'warn'); assert.equal(answer(''), 'idle');
  const GB = 1024 ** 3, drive = (label, free) => ({label, free: free * GB, total: 1000 * GB});
  assert.deepEqual([[], [drive('a', 2)], [drive('a', 2), drive('b', 20)], [drive('a', 200)], [{label: 'x'}]].map(list => check.spaceAnswer(list).state), ['idle', 'bad', 'warn', 'ok', 'idle']);
  assert.match(check.spaceAnswer([drive('a', 2), drive('M.2', 20)]).line, /20 GB.*M\.2/);
});

test('Check this PS5: every line answers, with and without a network', async () => {
  for (const answer of [null, {body: ''}, {status: 503}]) {
    ps5.answer = () => answer;
    for (const {key, icon, label, look} of check.CHECKS) {
      const found = await look().catch(error => ({state: 'idle', line: error.message}));   // as the page does
      assert.ok(icon && label && ['ok', 'warn', 'bad', 'idle'].includes(found.state) && found.line, `${key}: ${JSON.stringify(found)}`);
      assert.ok(Buffer.byteLength(found.line) < 255, key);
    }
  }
});

test('the firmwares it knows are the manual’s', async () => {
  const {readFileSync} = await import('node:fs');
  const manual = readFileSync(new URL('../../MANUAL.md', import.meta.url), 'utf8');
  assert.deepEqual(check.PROFILED, /^14\.\d\d(, \d+\.\d\d)+$/m.exec(manual)[0].split(', '));
});

const {plainError} = await app('data/plainerror.js');
test('a download’s error in words, ours left as it is', () => {
  const said = (raw, words) => assert.equal(plainError(raw), words, raw);
  said('Downloads.enqueue /data/x: HTTP 404', 'The file isn’t there any more');
  said('Downloads.enqueue /data/x: No space left on device', 'The drive is full');
  said('Http.request: Could not resolve host: x.y', 'The server wasn’t found. Check the console’s internet');
  said('Downloads.enqueue: Operation timed out', 'The server took too long to answer');
  said('Archives.extract /data/x: Not enough memory to extract.', 'Ghost VR is short of memory. Close it and open it again, then try once more');
  said('Archives.extract /data/x: This archive needs more memory to extract than the console app can use.', 'Ghost VR can’t unpack this archive. Unpack it on a computer, then add the folder');
  said('Archives.extract /data/x: something new', 'It stopped before it was done');
  said('Pick the folder with the game’s exe.', 'Pick the folder with the game’s exe');
  said('', ''); said(null, '');
});

const {piecesOf} = await app('data/pieces.js');
test('a long text goes in as pieces of one Text each, nothing lost', () => {
  const texts = ['Short.', `${'A sentence with a few words. '.repeat(30)}`, 'wort '.repeat(300), '日本語の文章です。'.repeat(60).split('。').join('。 '), `${'é'.repeat(100)} end`];
  for (const text of texts) {
    const pieces = piecesOf(text);
    assert.ok(pieces.every(piece => piece && Buffer.byteLength(piece) <= 240));
    assert.equal(pieces.join(' '), text.trim().split(/\s+/).join(' '));
  }
  assert.deepEqual(piecesOf(''), []); assert.deepEqual(piecesOf(null), []);
  assert.ok(Buffer.byteLength(piecesOf('x'.repeat(5000))[0]) <= 240);
});

const mods = await app('data/community.js'), {similarMods} = await app('data/alikemods.js');
test('mods like one: its game’s own first, never itself', () => {
  for (const mod of mods.allMods().slice(0, 80)) {
    const found = similarMods(mod);
    assert.ok(found.length <= 14 && !found.includes(mod) && new Set(found).size === found.length, mod.id);
    const own = new Set(index.familyOf(mod.game).map(game => game.k)), at = found.map(other => other.games.some(key => own.has(key)));
    assert.ok(!at.includes(false) || at.lastIndexOf(true) < at.indexOf(false), mod.id);
  }
});
