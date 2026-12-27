// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A game's tile starting for the first time, run as the game's user (GV_OWNER=game under owners.dylib): the files
// the shell (pc/vrtitle), Wine, our UEVR loader and an Unreal game read and write, in the places they do:
//   reads   its entry.ini, its tile's files, the PC runtime's Wine, dxvk.conf, the game's program, our loader and
//           UEVR beside it, the profile there, the loader in the prefix's system32
//   writes  a session log (/data/prospero-win/logs), RADV's shader cache (/data/prospero-win/cache/radv), the
//           shader-cache mark beside its entry.ini, Wine's registry and system32 in its prefix, UnrealVRMod/<program>
//           filled from the profile (tile_uevr_profile, only what's missing), UEVR's config.txt and log.txt there,
//           and the game's own saves and logs under AppData/Local.
// Prints one JSON line: {refused: ["<what>: <path>: <code>", ...], done: n}.
//   node game.mjs <TITLE>
import {closeSync, existsSync, mkdirSync, openSync, readdirSync, readFileSync, unlinkSync, writeSync} from 'node:fs';

const ROOT = process.env.GV_OWNER_ROOT;
const title = process.argv[2];
const at = path => `${ROOT}${path}`;
const refused = [];
let done = 0;
const step = (what, path, work) => {
  try {
    const value = work(at(path));
    done += 1;
    return value;
  } catch (error) {
    refused.push(`${what}: ${path}: ${error.code || error.message}`);
    return null;
  }
};
// as Wine, the shell and Unreal make them: open(..., 0666) and mkdir(..., 0777) under the process's umask
const write = (path, text) => step('write', path, real => { const fd = openSync(real, 'w', 0o666); writeSync(fd, text); closeSync(fd); });
const read = path => step('read', path, real => readFileSync(real));
const folder = path => step('mkdir', path, real => mkdirSync(real, {recursive: true, mode: 0o777}));
const list = path => step('list', path, real => readdirSync(real)) || [];

const ini = String(read(`/data/ghostvr/games/${title}/entry.ini`) || '');
const value = key => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(ini)?.[1]?.trim() || '';
const profile = value('profile') || title.toLowerCase();
const exe = value('exe');
const dir = value('dir');
const runtime = value('runtime');
const program = exe.split(/[\\/]/).pop().replace(/\.[^.]*$/, '');
const home = exe.includes('/') ? exe.slice(0, exe.lastIndexOf('/')) : '';
const prefix = `/data/prospero-win/prefixes/${profile}`;

// its tile (its /app0) and the runtime
read(`/data/homebrew/${title}/eboot.bin`);
read(`/data/homebrew/${title}/entry.ini`);
read(`/data/homebrew/${title}/sce_sys/param.json`);
for (const name of list(`/data/ghostvr/runtime/${runtime}/win`)) if (name.endsWith('.prx') || name === 'wine64') read(`/data/ghostvr/runtime/${runtime}/win/${name}`);
read(`/data/ghostvr/runtime/${runtime}/win/wine/lib/wine/x86_64-unix/ntdll.prx`);
if (existsSync(at('/data/ghostvr/dxvk.conf'))) read('/data/ghostvr/dxvk.conf');

// the shell's own: its session log, the shader cache and its mark
folder('/data/prospero-win/logs');
write(`/data/prospero-win/logs/${title}-1.log`, 'PW_WINE64 start\n');
folder('/data/prospero-win/cache/radv');
write('/data/prospero-win/cache/radv/cache.bin', 'radv');
write(`/data/ghostvr/games/${title}/shader-cache.bad`, '1\n');
step('remove', `/data/ghostvr/games/${title}/shader-cache.bad`, real => unlinkSync(real));

// Wine's first start in its prefix
folder(prefix);
write(`${prefix}/system.reg`, 'WINE REGISTRY Version 2\n');
write(`${prefix}/user.reg`, 'WINE REGISTRY Version 2\n');
write(`${prefix}/userdef.reg`, 'WINE REGISTRY Version 2\n');
write(`${prefix}/.update-timestamp`, '1\n');
folder(`${prefix}/drive_c/windows/system32`);
write(`${prefix}/drive_c/windows/system32/kernel32.dll`, 'MZ');
if (existsSync(at(`${prefix}/drive_c/windows/system32/version.dll`))) read(`${prefix}/drive_c/windows/system32/version.dll`);

// the game's program, our loader and UEVR beside it, the profile there
read(`${dir}/${exe}`);
read(`${dir}/${home}/version.dll`);
read(`${dir}/${home}/uevr/UEVRBackend.dll`);
const laid = `${dir}/${home}/uevr-profile`;
const persistent = `${prefix}/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/${program}`;
folder(persistent);
for (const name of list(laid)) {
  const text = read(`${laid}/${name}`);
  if (text !== null && !existsSync(at(`${persistent}/${name}`))) write(`${persistent}/${name}`, text);
}
write(`${persistent}/config.txt`, 'Frontend_RequestedRuntime=openxr_loader.dll\n');
write(`${persistent}/log.txt`, 'UEVR start\n');

// Unreal's own: its log and a save under AppData/Local
const local = `${prefix}/drive_c/users/prospero/AppData/Local/${program.split('-')[0]}/Saved`;
folder(`${local}/Logs`);
write(`${local}/Logs/${program.split('-')[0]}.log`, 'LogInit: started\n');
folder(`${local}/SaveGames`);
write(`${local}/SaveGames/profile.sav`, 'save');

console.log(JSON.stringify({refused, done}));
