// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Interface sounds for every focus move, press and back, the controller's vibration with them, and the menu music.
// Effects and music have a switch and a volume each in Settings. The WAVs are made by app/tools/gen_sounds.py and
// the music by app/tools/gen_music.mjs.
import {Controller, Sound, useNavigationEvents} from '@ps5-react/core';
import focus from './assets/sounds/focus.wav';
import row from './assets/sounds/row.wav';
import jump from './assets/sounds/jump.wav';
import confirm from './assets/sounds/confirm.wav';
import back from './assets/sounds/back.wav';
import error from './assets/sounds/error.wav';
import page from './assets/sounds/page.wav';
import open from './assets/sounds/open.wav';
import close from './assets/sounds/close.wav';
import search from './assets/sounds/search.wav';
import on from './assets/sounds/on.wav';
import off from './assets/sounds/off.wav';
import slide from './assets/sounds/slide.wav';
import filter from './assets/sounds/filter.wav';
import key from './assets/sounds/key.wav';
import space from './assets/sounds/space.wav';
import erase from './assets/sounds/delete.wav';
import shift from './assets/sounds/shift.wav';
import favourite from './assets/sounds/favourite.wav';
import grab from './assets/sounds/grab.wav';
import drop from './assets/sounds/drop.wav';
import surprise from './assets/sounds/surprise.wav';
import queue from './assets/sounds/queue.wav';
import notice from './assets/sounds/notice.wav';
import warn from './assets/sounds/warn.wav';
import failed from './assets/sounds/failed.wav';
import done from './assets/sounds/done.wav';
import launch from './assets/sounds/launch.wav';
import welcome from './assets/sounds/welcome.wav';
import {prefs} from './src/data/state.js';

export const SOUNDS = {focus, row, jump, confirm, back, error, page, open, close, search, on, off, slide, filter, key, space, delete: erase,
  shift, favourite, grab, drop, surprise, queue, notice, warn, failed, done, launch, welcome};

/** Plays a sound now, by name: for what happens on its own (a job that ends, a message). */
export function sound(name, options) {
  if (prefs.sounds && SOUNDS[name]) Sound.play(SOUNDS[name], options);
}

// What the button being handled should sound like, when that isn't its usual press (a switch, a key, a sheet).
let meant = null;
/** Names the sound of the press being handled; call it from the handler. null is silence. */
export function cue(name) { meant = name === undefined ? null : {name}; }

// The page tap leans toward the shoulder that was pressed.
const PAN = {l1: -0.4, l2: -0.4, r1: 0.4, r2: 0.4};

// Typing on a keyboard: each key press is a light tick, not the full press.
let softPress = false;
export function setSoftPress(value) { softPress = value; }

function buzz(strength, ms) {
  if (!prefs.vibration) return;
  try { Controller.vibrate(strength, ms); } catch { /* vibration is a nicety */ }
}

/** A short tick on a move, two at a wall, a firmer press on Cross. */
export function useFeedback() {
  useNavigationEvents(event => {
    const own = meant;
    meant = null;
    wakeMusic();
    if (event.type === 'move') {
      sound(own ? own.name : event.direction === 'up' || event.direction === 'down' ? 'row' : 'focus');
      buzz(0.15, 14);
    } else if (event.type === 'blocked') {
      sound('error', {volume: 0.6});
      buzz(0.3, 18);
      setTimeout(() => buzz(0.3, 18), 70);
    } else if (event.type === 'press') {
      sound(own ? own.name : event.handled ? 'confirm' : 'error');
      if (softPress) buzz(0.12, 10);
      else buzz(event.handled ? 0.45 : 0.3, event.handled ? 34 : 22);
    } else if (event.type === 'back') {
      if (!event.handled) return;
      sound(own ? own.name : 'back');
      buzz(0.25, 20);
    } else if (!event.handled) {   // a button that does nothing here says so
      sound('error', {volume: 0.6});
    } else if (event.action in PAN) {
      sound(own ? own.name : 'page', {pan: PAN[event.action]});
      buzz(0.2, 16);
    } else {
      sound(own ? own.name : 'confirm');
      buzz(softPress ? 0.12 : 0.3, softPress ? 10 : 24);
    }
  });
}

/** The launch swell: rising sound and a vibration that grows with it. The music makes way for the game. */
export function playLaunch() {
  sound('launch');
  hushMusic();
  [0.15, 0.3, 0.5, 0.75].forEach((strength, i) => setTimeout(() => buzz(strength, 90), i * 120));
}

// --- menu music ---------------------------------------------------------------------------------

const TRACK = '/app0/data/music/menu.ogg';
let hushed = 0;   // when it made way for a game
let begun = false;   // the app's first screen is up

/** 0..1 as the slider's 0..100: quiet at first, since loudness isn't heard evenly. */
const level = percent => (Math.max(0, Math.min(100, Number(percent) || 0)) / 100) ** 1.6;
const wanted = () => prefs.menuMusic && prefs.musicVolume > 0;

/** Puts the effects' and the music's volume as Settings has them, and starts or stops the music with its switch. */
export function applyVolumes(fade = 0.3) {
  Sound.setEffectsVolume(level(prefs.effectsVolume));
  const {playing} = Sound.musicState();
  if (!wanted()) { if (playing) Sound.stopMusic({fade}); return; }
  if (playing) Sound.setMusicVolume(level(prefs.musicVolume), {fade});
  else if (!hushed && begun) startMusic(1.5);
}

export function startMusic(fade = 5) {
  begun = true;
  hushed = 0;
  if (wanted() && !Sound.musicState().playing) Sound.playMusic(TRACK, {volume: level(prefs.musicVolume), fade});
}

function hushMusic() {
  hushed = Date.now();
  Sound.stopMusic({fade: 0.9});
}

/** Back from the game: the first button a while after it began brings the music back. */
function wakeMusic() {
  if (hushed && Date.now() - hushed > 6000) startMusic(3);
}
