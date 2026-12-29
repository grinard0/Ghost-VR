// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What a PC game's VR mod wrote about itself goes with the report, and which sizes the earlier runs drew at
// (app/ghost-vr/src/data/reports.js modFiles, kexFiles, pictureSizes). Turok 2 761 (1.4.12): "poor performance, i have to
// change an option to fullscreen to see it properly". Its mod logs its frame timing in turok2vr/turok2vr.log (52 KB, a
// name in files.txt) and has its settings in turok2vr.ini, the engine has the window's in kexengine.cfg, and the run
// before the option was changed was only frame rates in runs.txt, behind "(242 lines left out)".
import {mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, utimesSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-mod-logs-'));
const root = join(temp, 'console');
const put = (path, text) => { mkdirSync(dirname(join(root, path)), {recursive: true}); writeFileSync(join(root, path), text); };

globalThis.__gvFs = {
  readFile: path => readFileSync(path.startsWith(root) ? path : join(root, path), 'utf8'),
  readDir: path => readdirSync(join(root, path)).map(name => {
    const info = statSync(join(root, path, name));
    return {name, isDirectory: info.isDirectory(), size: info.size, modified: info.mtimeMs};
  }),
};
globalThis.__gvInstalled = {};
const stubs = join(temp, 'stubs');
mkdirSync(stubs);
writeFileSync(join(stubs, 'core.mjs'), 'export const FileSystem = globalThis.__gvFs, Http = {}, DeviceInfo = {get: () => ({firmware: "13.60", model: "CFI-1216A"})};');
writeFileSync(join(stubs, 'console.mjs'), 'export const ON_CONSOLE = false, installInfo = game => globalThis.__gvInstalled[game.k] || null;');
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = async () => ({});');
writeFileSync(join(stubs, 'state.mjs'), "export const note = () => {}, rotateAppLog = () => {}; export const DATA_DIR = '/data/ghostvr';");
writeFileSync(join(stubs, 'works.mjs'), "export const consoleId = () => '0'.repeat(32);");
writeFileSync(join(stubs, 'unityvr.mjs'), readFileSync(join(source, 'unityvr.js'), 'utf8'));
const url = name => pathToFileURL(join(stubs, name)).href;
const code = readFileSync(join(source, 'reports.js'), 'utf8')
  .replace("import {fixesVersion} from './fixes.js';", "const fixesVersion = () => 'abc123';")
  .replace("import {VERSION as APP_VERSION} from '../version.js';", "const APP_VERSION = '0.9.0';")
  .replace("import {tgovrLine} from './tgovr.js';", "const tgovrLine = () => 'tgovr';")
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./console.js'", `'${url('console.mjs')}'`)
  .replace("'./works.js'", `'${url('works.mjs')}'`)
  .replace("'./engine.js'", `'${url('engine.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./unityvr.js'", `'${url('unityvr.mjs')}'`);
writeFileSync(join(stubs, 'reports.mjs'), code);
const {collectLogs, LOG_ABOUT} = await import(url('reports.mjs'));

let failed = 0, passed = 0;
const expect = (what, ok, got = '') => { if (ok) passed++; else { failed++; console.log(`FAIL ${what}${got ? `: ${got}` : ''}`); } };

const TILE = 'FAKE79045', DIR = '/data/ghostvr/pc/steam-405830', USER = 'data/prospero-win/prefixes/fake79045/drive_c/users/prospero';
const GAME = {k: 'steam:405830', t: 'mod'};
const entryFor = (tile, dir, exe, method) => put(`data/ghostvr/games/${tile}/entry.ini`,
  `[game]\nprofile = ${tile.toLowerCase()}\ndir = ${dir}\nexe = ${exe}\nmethod = ${method}\nruntime = kit048\n`);
const old = (path, minutes) => { const when = Date.now() / 1000 - minutes * 60; utimesSync(join(root, path), when, when); };
const rec = (seq, t, text) => `REC seq=${seq} t=${t} ${text}`;
const run = (tile, dir, exe, pid, time, t0, ...said) => [`PW_REPORT/1 build=2692c7d-vr profile=${tile.toLowerCase()} cycle=0 pid=${pid} time=${time}`,
  rec(1, t0, `PW_WINE64 tile entry: /data/ghostvr/games/${tile}/entry.ini profile=${tile.toLowerCase()} dir=${dir} exe=${exe} launcher=`),
  ...said.map((text, i) => rec(i + 2, t0 + 1 + i, text)), ''].join('\n');
const turok = (pid, time, t0, ...said) => run(TILE, DIR, 'Turok2.exe', pid, time, t0, ...said);
const size = wh => [`WINE info:  Presenter: Actual swapchain properties:`, `WINE info:    Buffer size:  ${wh}`];
const eye = wh => `WINESERVER [ps5xr] compositor: eye image ${wh} of a ${wh} swapchain, output 3392x3456`;
const perf = fps => `WINESERVER [ps5xr] performance: ${fps} fps, 1% low 12, ${fps} shown of 120 Hz; GPU game 25.7 ms, ours 2.8; game CPU 26.4 ms`;
const pace = i => [`WINESERVER [ps5xr] pace: locked (game 8.${i % 10} ms a frame, peak 8.9; refresh 8.342 ms)`,
  'WINESERVER [ps5xr] pace: each frame on 2 refreshes, 59.9 fps', `WINESERVER [ps5xr] pace: unlocked (game 4.${i % 10} ms a frame, peak 4.7; refresh 8.342 ms)`];

entryFor(TILE, DIR, 'Turok2.exe', 'mod');
const GAMEDIR = DIR.slice(1);
// 761's own record and folder (install.json, files.txt)
const files = ['dxgi.dll', 'mods/Turok2VR_weapons.kpf', 'turok2vr/bindings.png', 'turok2vr/THIRD_PARTY_LICENSES.txt', 'turok2vr/turok2vr.ini']
  .map(path => ({path, original: false}));
put(`${GAMEDIR}/ghostvr.json`, JSON.stringify({key: 'steam:405830', method: 'mod', mod: 'Turok 2 VR', files: [...files, {path: 'Turok2.exe', original: true}]}));
for (const {path} of files) put(`${GAMEDIR}/${path}`, 'x');
put(`${GAMEDIR}/Turok2.exe`, 'MZ'), put(`${GAMEDIR}/game.kpf`, 'PK'), put(`${GAMEDIR}/mods/somebody.log`, 'another mod\n');
put(`${GAMEDIR}/turok2vr/turok2vr.ini`, '[render]\nwait_gpu=0\n');
put(`${GAMEDIR}/turok2vr/turok2vr.log`, 'frame timing: this run\n');
put(`${GAMEDIR}/turok2vr/turok2vr.prev.log`, 'frame timing: the run before\n');
put(`${GAMEDIR}/turok2vr/kexengine.prev.log`, 'KEX: the run before\n');
old(`${GAMEDIR}/turok2vr/turok2vr.prev.log`, 30), old(`${GAMEDIR}/turok2vr/kexengine.prev.log`, 31), old(`${GAMEDIR}/mods/somebody.log`, 500);
put('data/prospero-win/logs/session-2.log', turok(140, 1798266303, 2167, ...size('1920x1080'), eye('1920x1080'), perf(17)));
// the run before the option was changed: a window, no full screen, its frame rates behind a wall of pace lines (761's pid 117)
put('data/prospero-win/logs/session-1.log', turok(117, 1798265088, 989, 'WINESERVER [ps5xr] session: running, 3392x3456 per eye, mode 1',
  ...size('1280x720'), eye('1280x720'), perf(41), ...Array.from({length: 80}, (_, i) => pace(i)).flat(), ...size('1280x720'),
  'WINE info:  Setting display mode: 1920x1080@60', 'WINE info:  Setting display mode: 1920x1080@60', ...size('1920x1080'), eye('1920x1080'),
  perf(24), ...Array.from({length: 20}, (_, i) => pace(i)).flat(), perf(82)));
put('data/prospero-win/logs/session-0.log', turok(99, 1798264000, 300, 'WINESERVER [ps5xr] settings: perf 2', perf(30)));
put('data/prospero-win/logs/next.txt', '3\n');
globalThis.__gvInstalled[GAME.k] = {tile: TILE};

let logs = collectLogs(GAME).logs || {};
expect('the mod\'s own log of the last run', logs['mod.log'] === 'frame timing: this run\n', logs['mod.log'] ?? Object.keys(logs).join(' '));
const more = logs['mod-more.txt'] || '';
expect('its other logs, newest first, each named', more.indexOf('--- turok2vr/turok2vr.prev.log') === 0 && more.includes('frame timing: the run before') &&
  more.indexOf('--- turok2vr/kexengine.prev.log') > 0 && more.includes('KEX: the run before'), more);
// its maker may be sent mod.log: never the engine's, even when that was written last
old(`${GAMEDIR}/turok2vr/kexengine.prev.log`, -10);
{
  const later = collectLogs(GAME).logs;
  expect('mod.log is the mod\'s, also when the engine\'s is newer', later['mod.log'] === 'frame timing: this run\n' && later['mod-more.txt'].startsWith('--- turok2vr/kexengine.prev.log'));
  expect('and only it has a name the site sends on', Object.keys(later).filter(name => /^mod(-\w{1,20})?\.log$/.test(name)).join() === 'mod.log');
}
expect('a folder the mod shares with the game\'s other mods: not theirs', !Object.values(logs).some(text => text.includes('another mod')));
const set = logs['mod-settings.txt'] || '';
expect('its settings, not its licences', set.includes('--- turok2vr/turok2vr.ini\n[render]\nwait_gpu=0') && !set.includes('LICENSES'), set);

// the engine's own settings aren't there: the report says where it looked
expect('no kexengine.cfg: where it was looked for', /^kexengine\.cfg: not found/.test(logs['game-config.txt'] || ''), logs['game-config.txt']);
put(`${USER}/Saved Games/Nightdive Studios/Turok 2/kexengine.cfg`, ['seta v_windowed "1"', 'seta v_width "1280"', 'bind "w" "+forward"',
  'seta cl_accounttoken "abc"', 'seta v_height "720"'].join('\n'));
put(`${USER}/Saved Games/Nightdive Studios/Turok 2/kexengine.log`, 'KEX: this run\n');
logs = collectLogs(GAME).logs || {};
const config = logs['game-config.txt'] || '';
expect('kexengine.cfg: the window\'s settings and where it is', config.includes('--- Saved Games/Nightdive Studios/Turok 2/kexengine.cfg') &&
  config.includes('seta v_windowed "1"') && config.includes('seta v_height "720"'), config);
expect('without the keys and anything of an account', !config.includes('+forward') && !config.includes('abc'), config);
expect('the engine\'s log', logs['game-log.txt'] === 'KEX: this run\n', logs['game-log.txt']);
put(`${GAMEDIR}/kexengine.cfg`, 'seta v_windowed "0"\n'), old(`${GAMEDIR}/kexengine.cfg`, -5);
expect('an older build\'s, beside the game: the newest one counts', (collectLogs(GAME).logs['game-config.txt'] || '').startsWith('--- kexengine.cfg\nseta v_windowed "0"'));

const runs = logs['runs.txt'] || '';
const at117 = runs.indexOf('== run pid 117'), at99 = runs.indexOf('== run pid 99');
const its = runs.slice(at117, at99);
expect('the sizes a run drew at, each once, in order',
  its.includes('\npicture sizes: the game\'s window 1280x720, then 1920x1080; full screen 1920x1080@60; each eye 1280x720, then 1920x1080\n'), its.slice(0, 400));
expect('its frame rates come through the pace lines', ['41 fps', '24 fps', '82 fps'].every(fps => its.includes(`performance: ${fps}`)), its);
expect('the pace lines are thinned, and it says so', /\(\d+ pace lines left out\)/.test(its) && its.split('\n').length < 66, its.split('\n').length);
expect('a run with no window known: no line about it', !runs.slice(at99).includes('picture sizes'), runs.slice(at99));
expect('the send screen says what they are', ['mod.log', 'mod-more.txt', 'mod-settings.txt', 'game-config.txt'].every(name => LOG_ABOUT[name]));

// a mod with its files beside the program (Beyond: Two Souls 770, b2svr.ini): its log is the one named as its files are
const SOULS = {k: 'pc:beyond', t: 'mod'}, SDIR = '/data/pcvr/Beyond', sdir = SDIR.slice(1);
entryFor('FAKE79046', SDIR, 'Beyond.exe', 'mod'), globalThis.__gvInstalled[SOULS.k] = {tile: 'FAKE79046'};
put(`${sdir}/ghostvr.json`, JSON.stringify({files: [{path: 'b2svr.dll', original: false}, {path: 'b2svr.ini', original: false}, {path: 'dxgi.dll', original: false}]}));
put(`${sdir}/b2svr.ini`, 'scale=1\n'), put(`${sdir}/b2svr.log`, 'b2svr: up\n'), put(`${sdir}/game.log`, 'the game: up\n');
put('data/prospero-win/logs/session-3.log', run('FAKE79046', SDIR, 'Beyond.exe', 200, 1798270000, 9000, eye('2000x2040')));
put('data/prospero-win/logs/next.txt', '4\n');
logs = collectLogs(SOULS).logs || {};
expect('beside the program: the mod\'s by its name, the game\'s as before', logs['mod.log'] === 'b2svr: up\n' && logs['game-log.txt'] === 'the game: up\n' &&
  logs['mod-settings.txt'] === '--- b2svr.ini\nscale=1\n' && !logs['mod-more.txt'], JSON.stringify([logs['mod.log'], logs['game-log.txt'], logs['mod-settings.txt']]));
expect('no KEX game: nothing about its settings', !logs['game-config.txt']);
// a record that can't be read, or none: the report goes as before
put(`${sdir}/ghostvr.json`, '{broken');
logs = collectLogs(SOULS).logs || {};
expect('a broken record: no mod files, the report still goes', !logs['mod.log'] && !logs['mod-settings.txt'] && logs['session.log']?.includes('2000x2040'));

rmSync(temp, {recursive: true, force: true});
console.log(`test_mod_logs: ${passed} ok, ${failed} failed`);
process.exit(failed ? 1 : 0);
