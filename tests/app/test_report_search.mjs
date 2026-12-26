// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A PS4 game's report when TGOVR's log has no run of it (app/ghost-vr/src/data/reports.js agentRun / agentSearch).
// DOOM 3 VR Edition (CUSA23402 1.01, Ghost VR 1.4.4, Discord 12-20) ran, and Report answered "Play it once with TGOVR
// running first", with no line anywhere saying which id it looked for or how far back it read. The eboot's tail gives
// 4 MB of a log at most (engine/gv_bridge.cpp js_tail, stood in for here), whatever is asked; the catalog lists the
// game as CUSA23402 and CUSA23403. GV_REPORTS_JS=<path> runs the checks against another reports.js (an older one).
import {mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync, existsSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-report-search-'));
const root = join(temp, 'console');
const at = path => (path.startsWith(root) ? path : join(root, path));
const put = (path, text) => { mkdirSync(dirname(at(path)), {recursive: true}); writeFileSync(at(path), text); };
const drop = path => rmSync(at(path), {force: true});

globalThis.__gvFs = {
  readFile: path => readFileSync(at(path), 'utf8'),
  readDir: path => readdirSync(at(path)).map(name => {
    const info = statSync(join(at(path), name));
    return {name, isDirectory: info.isDirectory(), size: info.size, modified: info.mtimeMs};
  }),
  stat: path => { const info = statSync(at(path)); return {size: info.size, modified: info.mtimeMs}; },
  exists: path => existsSync(at(path)),
};
// The eboot's tail: the last bytes, 4 MB at most, null when the file isn't there
const TAIL_MAX = 4 * 1024 * 1024;
const tails = [];
globalThis.__ghostvr = {tail: (path, bytes) => {
  if (path.endsWith('/agent.log')) tails.push(bytes);
  if (!existsSync(at(path))) return null;
  const text = readFileSync(at(path));
  return text.subarray(Math.max(0, text.length - Math.min(bytes, TAIL_MAX))).toString('utf8');
}};
globalThis.__gvInstalled = {};
globalThis.__gvNotes = [];
const stubs = join(temp, 'stubs');
mkdirSync(stubs);
writeFileSync(join(stubs, 'core.mjs'), 'export const FileSystem = globalThis.__gvFs, Http = {}, DeviceInfo = {get: () => ({firmware: "13.60", model: "CFI-1216A"})};');
writeFileSync(join(stubs, 'console.mjs'), 'export const ON_CONSOLE = false, installInfo = game => globalThis.__gvInstalled[game.k] || null;');
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = async () => ({});');
writeFileSync(join(stubs, 'state.mjs'), "export const note = text => globalThis.__gvNotes.push(text), rotateAppLog = () => {}; export const DATA_DIR = '/data/ghostvr';");
writeFileSync(join(stubs, 'works.mjs'), "export const consoleId = () => '0'.repeat(32);");
writeFileSync(join(stubs, 'unityvr.mjs'), readFileSync(join(source, 'unityvr.js'), 'utf8'));
const url = name => pathToFileURL(join(stubs, name)).href;
const code = readFileSync(process.env.GV_REPORTS_JS || join(source, 'reports.js'), 'utf8')
  .replace("import {fixesVersion} from './fixes.js';", "const fixesVersion = () => 'abc123';")
  .replace("import {VERSION as APP_VERSION} from '../version.js';", "const APP_VERSION = '1.4.4';")
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./console.js'", `'${url('console.mjs')}'`)
  .replace("'./works.js'", `'${url('works.mjs')}'`)
  .replace("'./engine.js'", `'${url('engine.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./unityvr.js'", `'${url('unityvr.mjs')}'`)
  .replace("import {tgovrLine} from './tgovr.js';", "const tgovrLine = () => 'tgovr: build 0aa438c1, this app\\'s 0aa438c1';");
writeFileSync(join(stubs, 'reports.mjs'), code);
const {collectLogs, LOG_ABOUT} = await import(url('reports.mjs'));

let passed = 0, failed = 0;
const expect = (what, ok, detail = '') => {
  if (ok) passed++;
  else { failed++; console.log(`FAIL ${what}${detail ? `: ${String(detail).slice(0, 400)}` : ''}`); }
};

const DOOM = {k: 'ps4:CUSA23402', n: 'Doom 3 VR', t: 'psvr', i: {ps4: ['CUSA23402', 'CUSA23403']}};
globalThis.__gvInstalled[DOOM.k] = {kind: 'ps4', id: 'CUSA23402'};
const clock = s => `${String(Math.floor(s / 3600) % 24).padStart(2, '0')}:${String(Math.floor(s / 60) % 60).padStart(2, '0')}:${String(s % 60).padStart(2, '0')}.000`;
const startLines = (s, title, id, pid) => [
  `${clock(s)} tgovr: firmware 13.60, profile 13.60`,
  `${clock(s)} tgovr: resident, agent 836176 bytes, build 0aa438c1`,
  `${clock(s + 5)} tgovr: PS VR game: ${title} (${id}, version 01.01), pid ${pid}`,
  `${clock(s + 5)} tgovr: game pid ${pid} (${id}), agent 836176 bytes, build 0aa438c1`,
];
// a long run: about `mb` MB of frame lines after its start, one second apart
const frames = (s, mb) => {
  const out = [];
  for (let n = 0, size = 0; size < mb * 1024 * 1024; n++) {
    const line = `${clock(s + 6 + Math.floor(n / 40))} agent: frame ${n} submitted, eyes 2, layer 0, wide near pair ok, reproject 0 ms`;
    out.push(line);
    size += line.length + 1;
  }
  return out;
};
const fresh = () => { globalThis.__gvNotes.length = 0; tails.length = 0; };
const notes = () => globalThis.__gvNotes.join('\n');

// 1. DOOM 3's start 5 MB back (a long session): the last 4 MB are all the read reaches
put('data/tgovr/agent.log', [...startLines(36000, 'DOOM 3 VR Edition', 'CUSA23402', 50), ...frames(36000, 5), ''].join('\n'));
fresh();
let report = collectLogs(DOOM);
expect('w30 shape: the report goes, not "play it once first"', report.logs && !report.missing, report.missing);
const search = report.logs?.['search.txt'] || '';
expect('w30 shape: search.txt says which ids were looked for', search.includes('looked for: CUSA23402, CUSA23403 (installed as CUSA23402)'), search);
expect('w30 shape: and that the log reaches further back than was read', /bytes; read the last 4194304 \(the \d+ before weren't read\)/.test(search), search);
expect('w30 shape: and from when the part read starts (after DOOM 3 started at 10:00:05)', /lines from (1[01]:\d\d:\d\d\.\d{3}) to /.exec(search)?.[1] > '10:00:05', search);
expect('w30 shape: no TGOVR start and no line for it in what was read', search.includes('TGOVR starts in it: 0') && search.includes('no line names CUSA23402 or CUSA23403'), search);
expect('w30 shape: no agent.log of another run passed off as its run', !('agent.log' in (report.logs || {})));
expect('w30 shape: the log\'s end goes as agent-tail.txt', (report.logs?.['agent-tail.txt'] || '').includes('agent: frame') && report.logs['agent-tail.txt'].length <= 256 * 1024);
expect('w30 shape: context.txt says there was no run', (report.logs?.['context.txt'] || '').includes('tgovr: no run of CUSA23402 or CUSA23403 in its log'));
expect('w30 shape: app.log gets the line too', /report: no run of CUSA23402\/CUSA23403 in TGOVR's log: agent\.log: .*weren't read/.test(notes()), notes());
expect('the send screen says what the new files are', LOG_ABOUT['search.txt'] && LOG_ABOUT['agent-tail.txt']);

// 2. The other region's copy was played (the catalog's CUSA23403), the installed one found first
put('data/tgovr/agent.log', [...startLines(36000, 'Moss', 'CUSA09760', 40), ...frames(36000, 0.01),
  ...startLines(37000, 'DOOM 3 VR Edition', 'CUSA23403', 51), ...frames(37000, 0.01), ''].join('\n'));
fresh();
report = collectLogs(DOOM);
expect('another of its ids: that run is sent', (report.logs?.['agent.log'] || '').includes('PS VR game: DOOM 3 VR Edition (CUSA23403') && !report.logs['agent.log'].includes('Moss'), report.missing);
expect('another of its ids: context.txt says which', (report.logs?.['context.txt'] || '').includes('tgovr: the run is of CUSA23403 (installed as CUSA23402)'));
expect('another of its ids: no search.txt, no note', !('search.txt' in (report.logs || {})) && !notes());

// 3. TGOVR named other games only (its detection never took it, or it wasn't running): what it named, and its eboot record
put('data/tgovr/agent.log', [...startLines(36000, 'Moss', 'CUSA09760', 40), ...frames(36000, 0.01),
  `${clock(36500)} tgovr: not a PS VR game: Some Flat Game (CUSA00002, version 01.00), pid 41: no libSceHmd 15 s after it started, so it is left alone until it loads it`,
  ...startLines(37000, 'Moss', 'CUSA09760', 42), ''].join('\n'));
put('data/tgovr/eboot/CUSA23402.txt', 'title CUSA23402\nversion 01.01\nsource /mnt/sandbox/pfsmnt/CUSA23402-app0/eboot.bin 41 1\n');
fresh();
report = collectLogs(DOOM);
const named = report.logs?.['search.txt'] || '';
expect('named others: the whole log was read', named.includes('(all of it)'), named);
expect('named others: each game it named, with its line and when', /CUSA09760 Moss, version 01\.01: 2 PS VR game line\(s\), 2 'game pid', last at 10:16:45\.000/.test(named)
  && /CUSA00002 Some Flat Game, version 01\.00: 1 not a PS VR game line\(s\)/.test(named), named);
expect('named others: TGOVR\'s starts counted, the last one quoted', named.includes('TGOVR starts in it: 2, the last: 10:16:40.000 tgovr: resident'), named);
expect('named others: TGOVR\'s kept eboot record of it', named.includes('kept eboot record CUSA23402.txt: title CUSA23402; version 01.01'), named);
drop('data/tgovr/eboot/CUSA23402.txt');

// 4. No TGOVR log at all: still "play it once first", and app.log says the log isn't there
drop('data/tgovr/agent.log');
fresh();
report = collectLogs(DOOM);
expect('no log: play it once first', !report.logs && /Play it once with TGOVR running first/.test(report.missing || ''), JSON.stringify(report).slice(0, 200));
expect('no log: app.log says it isn\'t there', /no run of CUSA23402\/CUSA23403 in TGOVR's log: agent\.log: \/data\/tgovr\/agent\.log can't be read, not there/.test(notes()), notes());

// 5. Played as before (its start within the last MB): its run, nothing else, the 1 MB read enough
put('data/tgovr/agent.log', [...startLines(36000, 'Moss', 'CUSA09760', 40), ...frames(36000, 0.01),
  ...startLines(37000, 'DOOM 3 VR Edition', 'CUSA23402', 52), ...frames(37000, 0.2), ''].join('\n'));
fresh();
report = collectLogs(DOOM);
expect('played: its run as agent.log, after TGOVR\'s firmware and build', (report.logs?.['agent.log'] || '').startsWith(`${clock(37000)} tgovr: firmware 13.60`)
  && report.logs['agent.log'].includes('PS VR game: DOOM 3 VR Edition (CUSA23402') && !report.logs['agent.log'].includes('Moss'));
expect('played: no search.txt, no tail, no note, one read', !('search.txt' in report.logs) && !('agent-tail.txt' in report.logs) && !notes() && tails.length === 1, tails);
expect('played: context.txt as before', /title CUSA23402\ntgovr: build 0aa438c1/.test(report.logs['context.txt'] || ''));

// 6. A game the catalog lists under one id (most): looked for under that id
const MOSS = {k: 'ps4:CUSA09760', n: 'Moss', t: 'psvr'};
globalThis.__gvInstalled[MOSS.k] = {kind: 'ps4', id: 'CUSA09760'};
report = collectLogs(MOSS);
expect('one id: Moss\'s run', (report.logs?.['agent.log'] || '').includes('PS VR game: Moss (CUSA09760') && !report.logs['agent.log'].includes('DOOM'));

rmSync(temp, {recursive: true, force: true});
console.log(`test_report_search: ${passed} ok, ${failed} failed`);
process.exit(failed ? 1 : 0);
