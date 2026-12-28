// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A PC game added to Ghost VR on a 14.23 console, on the Mac, with the console's owners (owners.c): the app makes
// the tile (app.mjs, the real tiles.js) with gv-tool as a payload, the game's tile starts (game.mjs), the game is
// removed and added again. The console's files are seeded as a 14.23 console had them on 12-24: /data and
// /data/homebrew 0777, Ghost VR's data folder the app's, STAR WARS Galactic Racer unpacked by a payload (all 0777)
// with the app's UEVR step beside its program. A scenario "this console" adds what the failed tries of 12-24 left
// (0755 folders of the app's in /data/prospero-win and /data/ghostvr).
// Before the fix (GV_BEFORE: the app and gv-tool of the build the console refused, PS5 React 08ec8fc's modes) the
// tile must fail as the console did; after, every scenario must pass, with the game as the app's user or its own.
//   tests/fw1423/run.sh  (builds owners.dylib and both gv-tools, then runs this)
import {chmodSync, cpSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {execFileSync, spawnSync} from 'node:child_process';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const WORK = process.env.GV_FW1423_WORK;
const KIT = process.env.GV_KIT;
const DYLIB = join(WORK, 'owners.dylib');
let failed = 0;
const expect = (name, ok, more = '') => {
  if (!ok) failed += 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !more ? '' : `\n       ${String(more).slice(0, 1500).replace(/\n/g, '\n       ')}`}`);
};

const GAME_DIR = '/data/ghostvr/pc/steam-4078430/STAR WARS Galactic Racer';
const HOME = 'Griffin/Binaries/Win64';
const EXE = `${HOME}/SWGR-Win64-Shipping.exe`;

// --- the console as it was ----------------------------------------------------------------------------------

function seed(root, {before, leftovers}) {
  rmSync(root, {recursive: true, force: true});
  const at = path => `${root}${path}`;
  const own = (path, owner) => { if (owner !== 'tool') execFileSync('/usr/bin/xattr', ['-w', 'gv.owner', owner, at(path)]); };
  const folder = (path, mode, owner = 'tool') => {
    mkdirSync(at(path), {recursive: true});
    chmodSync(at(path), mode);
    own(path, owner);
  };
  const file = (path, body, mode, owner = 'tool') => {
    writeFileSync(at(path), body);
    chmodSync(at(path), mode);
    own(path, owner);
  };
  mkdirSync(root, {recursive: true});
  folder('/data', 0o777);
  folder('/data/homebrew', 0o777);
  folder('/user/app', 0o755);
  folder('/app0/data/kit', 0o755);
  for (const name of readdirSync(KIT)) cpSync(join(KIT, name), at(`/app0/data/kit/${name}`));
  for (const name of readdirSync(at('/app0/data/kit'))) chmodSync(at(`/app0/data/kit/${name}`), 0o644);
  folder('/data/ghostvr', 0o777, 'app');
  folder('/data/ghostvr/pc', 0o777, 'app');
  file('/data/ghostvr/dxvk.conf', 'dxgi.syncInterval = 1\n', 0o644, 'app');
  // the game as the unpacker left it: a payload's, every file and folder 0777
  for (const rel of ['', 'Engine/Binaries/ThirdParty', HOME]) folder(`${GAME_DIR}/${rel}`.replace(/\/$/, ''), 0o777);
  chmodSync(at('/data/ghostvr/pc/steam-4078430'), 0o777);
  for (const [rel, body] of [['Launcher.exe', 'MZ launcher'], ['SWGR.exe', 'MZ bootstrap'], ['installscript.vdf', 'x'],
    [EXE, 'MZ game'], [`${HOME}/tbb12.dll`, 'MZ'], ['Engine/Binaries/ThirdParty/x.dll', 'MZ']]) file(`${GAME_DIR}/${rel}`, body, 0o777);
  // the app's UEVR step beside the program (install.js): UEVR's build unpacked (0777/0666), our loader and OpenXR
  // copied by gv-tool... as 12-24 left them: version.dll and openxr_loader.dll the app's 0777, uevr-profile made by
  // fs.mkdir (0755 before the fix and on this console, 0777 after)
  const profileMode = before || leftovers ? 0o755 : 0o777, fileMode = before || leftovers ? 0o644 : 0o666;
  folder(`${GAME_DIR}/${HOME}/uevr`, 0o777, 'app');
  file(`${GAME_DIR}/${HOME}/uevr/UEVRBackend.dll`, 'MZ uevr', 0o666, 'app');
  file(`${GAME_DIR}/${HOME}/version.dll`, 'MZ loader', 0o777, 'app');
  file(`${GAME_DIR}/${HOME}/openxr_loader.dll`, 'MZ openxr', 0o777, 'app');
  folder(`${GAME_DIR}/${HOME}/uevr-profile`, profileMode, 'app');
  file(`${GAME_DIR}/${HOME}/uevr-profile/user_script.txt`, 'r.ScreenPercentage 100\n', fileMode, 'app');
  file(`${GAME_DIR}/.ghostvr-launch.json`, '{}\n', 0o666, 'app');
  if (leftovers) {
    for (const path of ['/data/prospero-win', '/data/prospero-win/prefixes', '/data/prospero-win/prefixes/fake79000',
      '/data/prospero-win/prefixes/fake79000/drive_c', '/data/prospero-win/prefixes/fake79000/drive_c/windows',
      '/data/prospero-win/prefixes/fake79000/drive_c/windows/system32', '/data/ghostvr/games', '/data/ghostvr/mods']) folder(path, 0o755, 'app');
    folder('/data/ghostvr/title-rule', 0o755);
  }
  // what the downloads give: a cover picture and the PC runtime's two parts
  folder('/src', 0o755);
  cpSync(join(WORK, 'cover.jpg'), at('/src/cover.jpg'));
  cpSync(join(WORK, 'runtime-1.zip'), at('/src/runtime-1.zip'));
  cpSync(join(WORK, 'runtime-2.zip'), at('/src/runtime-2.zip'));
  writeFileSync(join(root, '..', 'record.json'), JSON.stringify({
    key: 'steam:4078430', name: 'STAR WARS Galactic Racer', exe: EXE, method: 'uevr', source: 'folder', dir: GAME_DIR,
    boot: `SWGR.exe -> ${EXE} Griffin`, args: 'Griffin', uevr: {version: 'v2.2.0', files: ['user_script.txt']},
    home: null, version: 'v2.2.0', tile: null,
    files: [{path: `${HOME}/uevr`}, {path: `${HOME}/version.dll`}, {path: `${HOME}/openxr_loader.dll`}, {path: `${HOME}/uevr-profile`}],
  }));
}

// --- the three programs -----------------------------------------------------------------------------------

function as(who, root, args, {before = false, gameUser = 2, gameUmask = ''} = {}) {
  const env = {...process.env, DYLD_INSERT_LIBRARIES: DYLIB, GV_OWNER: who, GV_OWNER_ROOT: root, GV_GAME_USER: String(gameUser),
    GV_OWNER_LOG: join(root, '..', 'refused.log'), GV_TOOL: join(WORK, before ? 'gv-tool-before' : 'gv-tool'),
    GV_DOWNLOADS: JSON.stringify({'steamstatic.com': '/src/cover.jpg', 'runtime-kit048-1.zip': '/src/runtime-1.zip',
      'runtime-kit048-2.zip': '/src/runtime-2.zip'}),
    NODE_NO_WARNINGS: '1'};
  if (who === 'game' && gameUmask) env.GV_UMASK = gameUmask;
  if (before) Object.assign(env, {GV_PS5_REACT: '08ec8fc', GV_APP_SRC: join(WORK, 'before/app/ghost-vr/src')});
  else delete env.GV_APP_SRC;
  // GV_WITHOUT=tool,modes,app: one part of the fix taken out again, to see what it alone does
  const without = before ? [] : (process.env.GV_WITHOUT || '').split(',');
  if (without.includes('tool')) env.GV_TOOL = join(WORK, 'gv-tool-before');
  if (without.includes('modes')) env.GV_PS5_REACT = '08ec8fc';
  if (without.includes('app')) env.GV_APP_SRC = join(WORK, 'before/app/ghost-vr/src');
  const run = spawnSync('/opt/homebrew/bin/node', [join(here, args[0]), ...args.slice(1)], {env, encoding: 'utf8', timeout: 180000});
  const line = (run.stdout || '').trim().split('\n').pop();
  try {
    return JSON.parse(line);
  } catch {
    return {error: `${args[0]} stopped (${run.status}): ${(run.stderr || run.stdout || '').slice(-1200)}`};
  }
}

const refusals = root => { try { return readFileSync(join(root, '..', 'refused.log'), 'utf8').trim(); } catch { return ''; } };
const tail = result => [...(result.notes || []).slice(-6), ...(result.tools || []).slice(-6)].join('\n');

// --- the scenarios ----------------------------------------------------------------------------------------

const CONSOLE_ERROR = 'copy: /data/prospero-win/prefixes/fake79000/drive_c/windows/system32/version.dll: Permission denied';
const BEFORE_ROOT = join(WORK, 'before', 'console-root');
{
  const root = BEFORE_ROOT;
  seed(root, {before: true});
  const made = as('app', root, ['app.mjs', 'install', join(root, '..', 'record.json')], {before: true});
  expect(`before the fix: the tile fails as the console's did ("${CONSOLE_ERROR}")`, made.error === CONSOLE_ERROR,
    `${made.error || made.tile}\n${tail(made)}\n${refusals(root)}`);
  expect('before the fix: and the model says why (gv-tool in the app\'s 0755 system32)',
    /tool create \/data\/prospero-win\/prefixes\/fake79000\/drive_c\/windows\/system32\/version\.dll\.part: folder 0755 of app/.test(refusals(root)), refusals(root));
}

for (const scenario of [
  {name: 'a 14.23 console, the game its own user', gameUser: 2},
  {name: 'a 14.23 console, the game the app\'s user', gameUser: 1},
  {name: 'this console (12-24\'s 0755 leftovers), the game its own user', gameUser: 2, leftovers: true},
  // the fixed app on what the failed try above left (the console's state after 12-24 02:33: its prefix's empty
  // system32, the tile's games folder with entry.ini and no game.json, all 0755 the app's)
  {name: 'after the failed try, the game its own user', gameUser: 2, root: BEFORE_ROOT},
  // GV_GAME_UMASK=022: in case 14.23 doesn't start titles with umask 0 as earlier firmware did (owners.c). Then the
  // first add and start still work, but the app can't write UEVR's config.txt in the folder the game made (a re-add,
  // the d-pad, graphics): the console's own answer is the mode of a prefix's system.reg after a first start.
  ...(process.env.GV_GAME_UMASK ? [{name: `a game with umask ${process.env.GV_GAME_UMASK}, its own user`, gameUser: 2, gameUmask: process.env.GV_GAME_UMASK}] : []),
]) {
  const root = scenario.root || join(WORK, `after-${scenario.gameUser}${scenario.leftovers ? '-leftovers' : ''}${scenario.gameUmask ? `-umask${scenario.gameUmask}` : ''}`, 'console-root');
  if (!scenario.root) seed(root, {leftovers: scenario.leftovers});
  else rmSync(join(root, '..', 'refused.log'), {force: true});
  const made = as('app', root, ['app.mjs', 'install', join(root, '..', 'record.json')], scenario);
  const tile = made.tile;
  expect(`${scenario.name}: the tile is made`, /^FAKE790\d\d$/.test(tile || '') && !made.error, `${made.error}\n${tail(made)}\n${refusals(root)}`);
  if (!tile) continue;
  const at = path => `${root}${path}`;
  const prefix = `/data/prospero-win/prefixes/${tile.toLowerCase()}`;
  expect(`${scenario.name}: the loader in the prefix's system32, its art, param.json and SMP's registration`,
    existsSync(at(`${prefix}/drive_c/windows/system32/version.dll`)) && existsSync(at(`/data/homebrew/${tile}/sce_sys/icon0.png`)) &&
    existsSync(at(`/data/homebrew/${tile}/sce_sys/param.json`)) && existsSync(at(`/data/ghostvr/games/${tile}/game.json`)),
    `${tail(made)}\n${refusals(root)}`);
  const art = made.tools.find(line => line.startsWith('art:')) || '';
  expect(`${scenario.name}: gv-tool read the app's cover download`, art.includes('"cover":true'), art);
  const started = as('game', root, ['game.mjs', tile], scenario);
  expect(`${scenario.name}: the game's first start reads and writes all it needs`, started.refused?.length === 0 && started.done > 20,
    `${(started.refused || [started.error]).join('\n')}\n${refusals(root)}`);
  const gone = as('app', root, ['app.mjs', 'remove', tile], scenario);
  expect(`${scenario.name}: Remove takes the tile away, its prefix kept for the saves`, !gone.error && !existsSync(at(`/data/homebrew/${tile}`)) &&
    existsSync(at(prefix)),
    `${gone.error}\n${tail(gone)}\n${refusals(root)}`);
  const again = as('app', root, ['app.mjs', 'install', join(root, '..', 'record.json')], scenario);
  const saves = again.tile && existsSync(at(`/data/prospero-win/prefixes/${again.tile.toLowerCase()}/drive_c/users/prospero/AppData/Local/SWGR/Saved/SaveGames/profile.sav`));
  expect(`${scenario.name}: added again, it takes its kept prefix with the game's saves`, !again.error && saves,
    `${again.error || again.tile}\n${tail(again)}\n${refusals(root)}`);
  const second = again.tile ? as('game', root, ['game.mjs', again.tile], scenario) : {refused: ['no tile']};
  expect(`${scenario.name}: and starts again`, second.refused?.length === 0, `${(second.refused || [second.error]).join('\n')}\n${refusals(root)}`);
}

// The mods' downloads folder from before a firmware update: another user's, 0755 (this console, 12-28: RESIDENT EVIL 7's
// REFramework couldn't be downloaded, "fs.mkdir ...: Permission denied"). The app can't open it, gv-tool can.
{
  const root = join(WORK, 'mods', 'console-root'), at = path => `${root}${path}`;
  seed(root, {});
  for (const path of ['/data/ghostvr/mods', '/data/ghostvr/mods/REFramework-nightly', '/data/ghostvr/mods/REFramework-nightly/nightly-01470']) {
    mkdirSync(at(path), {recursive: true});
    chmodSync(at(path), 0o755);
    execFileSync('/usr/bin/xattr', ['-w', 'gv.owner', 'old', at(path)]);
  }
  const folder = '/data/ghostvr/mods/REFramework-nightly/nightly-01481';
  const run = as('app', root, ['app.mjs', 'mods', folder], {});
  expect('another user\'s mods folder refuses the app at first', /[Pp]ermission|EACCES/.test(run.first || ''), JSON.stringify(run));
  expect('gv-tool opens it and what is in it, and the download goes in', !run.error && run.opened === 3 && existsSync(at(folder)), `${run.error}\n${tail(run)}\n${refusals(root)}`);
  expect('and it is left alone once it is open', run.again === 0, String(run.again));
}

console.log(failed ? `fw1423 owners: ${failed} FAILED` : 'fw1423 owners: PASS');
process.exit(failed ? 1 : 0);
