// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Check this PS5: what VR needs from this console, looked at one thing after the other. Each answer is a state, a few
// words and, where the app can help, what to press. Nothing here changes anything.
//
// The headset isn't on the list: the console tells an app nothing about it outside of a VR game.
import {FileSystem, Http} from '@ps5-react/core';
import {ON_CONSOLE} from './console.js';
import {consoleFirmware} from './reports.js';
import {drives} from './drives.js';
import {tool} from './engine.js';
import {PM_PAYLOADS, firmwareOf} from './payloadmods.js';
import {TGOVR_PAYLOADS, tgovrAutoload, tgovrStale} from './tgovr.js';
import {registration, runtimeHere} from './tiles.js';
import {isNewer, newest} from './update.js';
import {steamState} from './steam.js';
import {metaState} from './meta.js';
import {VERSION} from '../version.js';

// The firmwares TGOVR carries a profile for (MANUAL, Firmware)
export const PROFILED = ['14.42', '14.23', '14.00', '13.60', '13.42', '13.40', '13.20', '13.00', '12.70', '12.60', '12.40', '12.20', '12.02', '12.00', '11.60', '11.40', '11.00',
  '10.60', '10.40', '10.20', '10.01', '9.60', '9.40', '9.20', '9.05', '9.00', '8.60', '8.40', '7.61', '7.40', '7.20', '6.50', '6.02', '5.50'];
const GB = 1024 ** 3;
const ok = (line, more) => ({state: 'ok', line, ...more}), warn = (line, more) => ({state: 'warn', line, ...more}), bad = (line, more) => ({state: 'bad', line, ...more}), idle = (line, more) => ({state: 'idle', line, ...more});

/** What a firmware can do, in a few words. */
export function firmwareAnswer(text) {
  const now = firmwareOf(text), number = parseFloat(now);
  if (!now) return idle('Couldn’t be read');
  if (PROFILED.includes(now)) return number < 9 ? ok(`${now}, PS4 games. PC games are untested below 9.00.`) : ok(`${now}, ready for VR`);
  if (number >= 14 && number < 15) return warn(`${now} is untested. TGOVR looks up what it needs by itself.`);
  return warn(`${now} isn’t set up for PS4 games yet`);
}

/** The space on the drive with the most of it. */
export function spaceAnswer(list) {
  const known = list.filter(drive => drive.total);
  if (!known.length) return idle('Couldn’t be read');
  const best = known.reduce((a, b) => (b.free > a.free ? b : a)), gb = Math.floor(best.free / GB);
  return gb < 5 ? bad(`${gb} GB free. A PC game needs more.`, {fix: 'library'}) : gb < 25 ? warn(`${gb} GB free on ${best.label}`, {fix: 'library'}) : ok(`${gb} GB free on ${best.label}`);
}

async function answers(url, options = {}) {
  try { return (await Http.request(url, {maxBytes: 2 * 1024 * 1024, headers: {'User-Agent': 'ghost-vr'}, ...options})).status < 500; } catch { return false; }
}

/** [{key, icon, label, look}]: look() resolves with {state: 'ok' | 'warn' | 'bad' | 'idle', line, fix}. */
export const CHECKS = [
  {key: 'app', icon: 'vr2', label: 'Ghost VR', async look() {
    const release = await newest();
    return release && isNewer(release.tag_name, VERSION) ? warn(`${VERSION}. ${release.tag_name.slice(1)} is out and installs by itself.`, {fix: 'news'}) : ok(`${VERSION}, the newest`, {fix: 'news'});
  }},
  {key: 'firmware', icon: 'shield', label: 'System software', look: async () => firmwareAnswer(consoleFirmware())},
  {key: 'helper', icon: 'gear', label: 'File access', async look() {
    // gv-tool answers a request it doesn't know with those words: enough to know it runs, and it touches nothing
    try { await tool('hello'); } catch (error) {
      if (!/unknown request/.test(error.message)) return bad('The helper didn’t start. Load an ELF loader (port 9021).');
    }
    return ok('The helper runs');
  }},
  {key: 'shadowmount', icon: 'layers', label: 'ShadowMount+', async look() {
    try { await registration('FAKE79999'); return ok('Running'); } catch { return bad('Not running. PC and Quest games need it: load it from Payload Manager.'); }
  }},
  {key: 'pm', icon: 'server', label: 'Payload Manager', async look() {
    if (ON_CONSOLE && !FileSystem.exists(PM_PAYLOADS)) return idle('Not on this PS5. You can load payloads another way too.');
    return ok('Here');
  }},
  {key: 'tgovr', icon: 'play', label: 'TGOVR, for PS4 games', async look() {
    const {running, stale} = tgovrStale(), here = TGOVR_PAYLOADS.some(path => FileSystem.exists(path));
    if (stale) return warn('An older one ran last. Restart the console to load this version’s.');
    const auto = tgovrAutoload();
    if (auto.possible && !auto.on) return warn('It doesn’t start with the console', {fix: 'psvr'});
    if (running) return ok(auto.on ? 'Starts with the console' : 'Ran with this version');
    return here ? ok('In Payload Manager') : warn('Not found in Payload Manager. Load tgovr.elf before a PS4 game.');
  }},
  {key: 'runtime', icon: 'disc', label: 'PC runtime', async look() {
    return runtimeHere() ? ok('Here') : idle('Downloads with your first PC game, about 300 MB');
  }},
  {key: 'space', icon: 'drive', label: 'Free space', look: async () => spaceAnswer(drives())},
  {key: 'network', icon: 'globe', label: 'Network', async look() {
    const [github, ours, steam] = await Promise.all([answers('https://github.com/robots.txt'), answers('https://theghostonline.dev/gvr/v1/fixes.json', {method: 'HEAD'}), answers('https://store.steampowered.com/robots.txt')]);
    if (!github && !ours && !steam) return bad('No connection');
    const down = [[github, 'GitHub'], [ours, 'Ghost VR’s server'], [steam, 'Steam']].filter(([up]) => !up).map(([, name]) => name);
    return down.length ? warn(`${down.join(' and ')} didn’t answer. A blocked address or DNS does that.`) : ok('GitHub, Steam and Ghost VR’s server answer');
  }},
  {key: 'steam', icon: 'person', label: 'Steam', look: async () => (steamState().signedIn ? ok(`Signed in as ${steamState().account}`) : idle('Not signed in. Only needed for games from Steam.', {fix: 'steam'}))},
  {key: 'meta', icon: 'person', label: 'Meta', look: async () => (metaState() ? ok(`Signed in as ${metaState().alias}`) : idle('Not signed in. Only Quest store games need it.', {fix: 'meta'}))},
];
