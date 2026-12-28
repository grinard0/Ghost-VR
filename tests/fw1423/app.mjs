// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Ghost VR's side of tests/fw1423, run as the app's user (GV_OWNER=app under owners.dylib): the real tiles.js
// makes a game's tile as runInstall's last step does (publishTile, then install.js's UEVR steps), every gv-tool
// request runs the Mac gv-tool as a payload (GV_OWNER=tool), and the app's start (bringUpToFix's file steps) runs
// first. Prints one JSON line: {tile, error, notes, tools}.
//   node app.mjs install <record.json>   |   node app.mjs remove <title>   |   node app.mjs start
import {spawnSync} from 'node:child_process';
import {readFileSync} from 'node:fs';
import {register} from 'node:module';

register(new URL('./hooks.mjs', import.meta.url));
const ROOT = process.env.GV_OWNER_ROOT;
const TOOL = process.env.GV_TOOL;
const DOWNLOADS = JSON.parse(process.env.GV_DOWNLOADS || '{}');   // url pattern -> console path of the bytes
const [what, arg] = process.argv.slice(2);
// GV_APP_SRC: another checkout's app/ghost-vr/src (the build before a fix)
const SRC = process.env.GV_APP_SRC ? `file://${process.env.GV_APP_SRC}/` : new URL('../../app/ghost-vr/src/', import.meta.url).href;

// engine.js's bridge (gv_bridge.cpp on the console): the request's paths are the console's, gv-tool's are the Mac's.
const tools = [];
const jobs = new Map();
globalThis.__ghostvr = {
  start(text) {
    const mapped = text.replace(/^([a-z_]+)=\//gm, `$1=${ROOT}/`);
    const run = spawnSync(TOOL, [], {input: mapped, env: {...process.env, GV_OWNER: 'tool'}, encoding: 'utf8'});
    const lines = (run.stdout || '').split('\n').filter(Boolean).map(line => line.split(ROOT).join(''));
    if (run.status && !lines.some(line => line.startsWith('fail'))) lines.push(`fail gv-tool stopped (${run.status})`);
    tools.push(`${text.split('\n')[1]}: ${lines.filter(line => !line.startsWith('p ')).join(' | ')}`);
    const id = String(jobs.size + 1);
    jobs.set(id, lines);
    return id;
  },
  poll: id => JSON.stringify({done: true, lines: jobs.get(id) || []}),
};
globalThis.__gvDownloads = url => {
  for (const [pattern, file] of Object.entries(DOWNLOADS)) if (url.includes(pattern)) return readFileSync(`${ROOT}${file}`);
  return null;
};

const logged = `${ROOT}/data/ghostvr/app.log`;
const notes = () => { try { return readFileSync(logged, 'utf8').split('\n').filter(Boolean); } catch { return []; } };
const report = extra => console.log(JSON.stringify({notes: notes(), tools, ...extra}));
const tiles = await import(`${SRC}data/tiles.js`);
const {gameByKey} = await import(`${SRC}catalog/index.js`);

try {
  if (what === 'start') {
    report({opened: tiles.openSharedFolders?.() ?? null, runtimes: tiles.openRuntimes()});
  } else if (what === 'install') {
    const record = JSON.parse(readFileSync(arg, 'utf8'));
    const game = gameByKey(record.key) || {k: record.key, n: record.name, t: 'uevr', i: {}};
    tiles.openSharedFolders?.();   // the app's start (bringUpToFix)
    const title = await tiles.publishTile(game, record, () => {});
    record.tile = title;
    await tiles.syncUevrProfile(title, record, null);
    tiles.uevrDpadOnce(title, record);
    report({tile: title});
  } else if (what === 'mods') { // the app's start, then a mod's download folder as install.js makes it
    const {FileSystem: fs} = await import('@ps5-react/core');
    tiles.openSharedFolders?.();
    let first = null;
    try { fs.mkdir(arg, {recursive: true}); } catch (error) { first = String(error?.message || error); }
    const opened = await tiles.openMods?.();
    fs.mkdir(arg, {recursive: true});
    report({first, opened, again: await tiles.openMods?.()});
  } else if (what === 'remove') {
    await tiles.removeTile(arg);
    report({removed: arg});
  }
} catch (error) {
  report({error: String(error?.message || error)});
}
