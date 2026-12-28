#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Composes and synthesises Ghost VR's menu music: two minutes that loop without a seam. Everything is made
// here, from sine tables and noise, so the track carries no third-party licence.
//
// It shares the interface sounds' tuning (gen_sounds.py: B, F#, C#, G#), so every sound of the app is a note
// of the music. Ten slow chords in B major, a warm pad and a low root under them; the app's own struck tine
// plays a sparse tune over it, a soft pulse comes and goes in the middle, and a hall holds it all together.
//
//   node app/tools/gen_music.mjs [out.ogg]     needs oggenc and oggdec (brew install vorbis-tools)
//   node app/tools/gen_music.mjs --home [out.at9]     its first four chords, the tune of the app's tile on the Home screen
import {execFileSync} from 'node:child_process';
import {mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {dirname, join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';

const RATE = 48000;
const BEAT = 0.75;                 // 80 beats a minute
const BAR = 16 * BEAT;             // one chord
const here = dirname(fileURLToPath(import.meta.url));
const HOME = process.argv[2] === '--home';
const out = resolve(process.argv[HOME ? 3 : 2] ?? join(here, HOME ? '../ghost-vr/sce_sys/snd0.at9' : '../ghost-vr/data/music/menu.ogg'));

// MIDI notes: the root an octave or two down, then the pad's voices, led so that most of them stay put.
const CHORDS = [
  {root: 35, pad: [54, 58, 61, 63, 66]},   // B major 9
  {root: 32, pad: [54, 58, 59, 63, 66]},   // G# minor 9
  {root: 28, pad: [54, 56, 59, 63, 66]},   // E major 9
  {root: 30, pad: [54, 56, 59, 61, 66]},   // F# suspended
  {root: 37, pad: [56, 59, 61, 63, 64]},   // C# minor 9
  {root: 28, pad: [56, 59, 63, 66, 70]},   // E major 9, sharp eleventh
  {root: 32, pad: [54, 59, 63, 66, 70]},   // G# minor 9
  {root: 27, pad: [54, 58, 61, 66, 68]},   // D# minor 11
  {root: 28, pad: [54, 56, 59, 63, 68]},   // E major 9
  {root: 30, pad: [54, 56, 59, 61, 66]},   // F# suspended, home again
];
// The tune, a tine an octave or two above: [beat, note, loudness] for each chord.
const TUNE = [
  [[2, 78, 0.8], [3.5, 85, 0.6], [5, 83, 0.9], [9, 80, 0.6], [11, 78, 0.5]],
  [[1, 75, 0.7], [2.5, 82, 0.7], [4, 83, 0.8], [10, 78, 0.5]],
  [[2, 80, 0.8], [3.5, 87, 0.6], [5, 85, 0.8], [7, 83, 0.5], [12, 78, 0.5], [13.5, 80, 0.4]],
  [[2, 78, 0.7], [6, 73, 0.6], [10, 80, 0.4]],
  [[1, 76, 0.7], [2.5, 80, 0.6], [4, 87, 0.8], [8, 85, 0.6], [9.5, 83, 0.5]],
  [[2, 82, 0.8], [3.5, 87, 0.6], [6, 80, 0.6], [11, 78, 0.4]],
  [[0.5, 83, 0.6], [2, 82, 0.7], [3.5, 78, 0.6], [5, 75, 0.7], [12, 87, 0.35]],
  [[2, 78, 0.7], [4, 80, 0.6], [5.5, 85, 0.7], [10, 82, 0.4]],
  [[2, 83, 0.8], [3.5, 80, 0.6], [5, 78, 0.7], [8, 87, 0.5], [9.5, 90, 0.35]],
  [[2, 85, 0.6], [6, 80, 0.5], [10, 73, 0.5]],
];
const FULL = [0.8, 0.85, 1, 0.75, 0.9, 1, 1.05, 0.9, 1, 0.7];             // how full the pad is
const PULSE = [0, 0, 0, 0.35, 0.8, 1, 1, 0.7, 0.25, 0];   // how much of the pulse each chord has
if (HOME) for (const list of [CHORDS, TUNE, FULL, PULSE]) list.length = 4;   // 48 seconds, back to the first chord as the whole does

const LOOP = CHORDS.length * BAR * RATE;
const left = new Float32Array(LOOP), right = new Float32Array(LOOP);       // straight to the ear
const sendL = new Float32Array(LOOP), sendR = new Float32Array(LOOP);      // to the hall

// Sounds that outlast the loop run on into its start: that is all it takes for a seamless loop.
const wrap = i => i >= LOOP ? i % LOOP : i;
const hertz = note => 440 * 2 ** ((note - 69) / 12);
let seed = 20261227;
const random = () => { seed = seed + 0x6d2b79f5 | 0; let t = Math.imul(seed ^ seed >>> 15, 1 | seed); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296; };

const SIZE = 4096;
const table = partials => {
  const wave = new Float32Array(SIZE + 1);
  for (let i = 0; i <= SIZE; ++i) for (const [n, level] of partials) wave[i] += level * Math.sin(2 * Math.PI * n * i / SIZE);
  return wave;
};
const read = (wave, phase) => {
  const at = (phase - Math.floor(phase)) * SIZE, i = at | 0;
  return wave[i] + (wave[i + 1] - wave[i]) * (at - i);
};
const SINE = table([[1, 1]]);
const DARK = table([[1, 1], [2, 0.32], [3, 0.1]]);
const BRIGHT = table([1, 2, 3, 4, 5, 6, 7, 8, 9].map(n => [n, 1 / n ** 1.35]));

const ease = x => x <= 0 ? 0 : x >= 1 ? 1 : x * x * (3 - 2 * x);

function pad(start, seconds, note, level, place) {
  // Four strings slightly out of tune with each other, spread around the voice's place; each opens up slowly.
  const from = Math.round(start * RATE), length = Math.round(seconds * RATE), rise = 4.2, fall = 5.5;
  for (const [cents, pan] of [[-5, -0.5], [-1.5, 0.3], [2, -0.2], [5.5, 0.55]]) {
    const step = hertz(note + cents / 100) / RATE;
    const where = Math.max(-0.9, Math.min(0.9, place * 0.5 + pan));
    const l = Math.cos((where + 1) * Math.PI / 4), r = Math.sin((where + 1) * Math.PI / 4);
    let phase = random();
    const drift = random() * 6.28, speed = 0.07 + random() * 0.06;
    for (let i = 0; i < length; ++i) {
      const t = i / RATE;
      const swell = ease(t / rise) * ease((seconds - t) / fall);
      const open = 0.16 + 0.14 * swell + 0.08 * Math.sin(drift + 6.283 * speed * t);
      phase += step;
      const v = level * swell * (read(DARK, phase) * (1 - open) + read(BRIGHT, phase) * open);
      const at = wrap(from + i);
      left[at] += v * l * 0.5; right[at] += v * r * 0.5;
      sendL[at] += v * l * 0.5; sendR[at] += v * r * 0.5;
    }
  }
}

function root(start, seconds, note, level) {
  const from = Math.round(start * RATE), length = Math.round(seconds * RATE), step = hertz(note) / RATE;
  let phase = 0;
  for (let i = 0; i < length; ++i) {
    const t = i / RATE;
    phase += step;
    // The octave carries it on a TV's small speakers.
    const v = level * ease(t / 2.5) * ease((seconds - t) / 4) * (read(SINE, phase) + 0.45 * read(SINE, phase * 2) + 0.1 * read(SINE, phase * 3));
    const at = wrap(from + i);
    left[at] += v; right[at] += v;
  }
}

// gen_sounds.py's bar: these partials are what makes the tune and the interface one instrument.
const TINE = [[1, 1, 1], [2.76, 0.12, 0.35], [5.4, 0.03, 0.15]];
function tine(start, note, level, decay, pan, hall, attack = 0.004) {
  const from = Math.round(start * RATE), length = Math.round(decay * 6 * RATE), step = hertz(note) / RATE;
  const l = Math.cos((pan + 1) * Math.PI / 4), r = Math.sin((pan + 1) * Math.PI / 4);
  for (let i = 0; i < length; ++i) {
    const t = i / RATE;
    let v = 0;
    for (const [ratio, a, d] of TINE) v += a * Math.exp(-t / (decay * d)) * read(SINE, step * ratio * i);
    v *= level * Math.min(1, t / attack) * ease((decay * 6 - t) / 0.2);
    const at = wrap(from + i);
    left[at] += v * l * (1 - hall); right[at] += v * r * (1 - hall);
    sendL[at] += v * l; sendR[at] += v * r;
  }
}

CHORDS.forEach((chord, bar) => {
  const start = bar * BAR;
  chord.pad.forEach((note, voice) => pad(start - 0.6 + voice * 0.35 + (bar ? 0 : LOOP / RATE), BAR + 5, note, (0.044 - voice * 0.004) * FULL[bar], voice % 2 ? 0.7 : -0.7));
  root(start + (bar ? -0.3 : LOOP / RATE - 0.3), BAR + 2.6, chord.root, 0.075);
  for (const [beat, note, loud] of TUNE[bar]) {
    const at = start + beat * BEAT + (random() - 0.5) * 0.03, pan = (random() - 0.5) * 0.7;
    tine(at, note, 0.13 * loud, 1.25, pan, 0.45);
    // Two echoes, each on the other side, softer and shorter.
    tine(at + 1.5 * BEAT, note, 0.046 * loud, 0.8, -pan * 1.4, 0.7);
    tine(at + 3 * BEAT, note, 0.02 * loud, 0.6, pan * 1.4, 0.8);
  }
  if (PULSE[bar]) {
    const next = PULSE[(bar + 1) % PULSE.length], notes = [0, 2, 4, 3, 1, 3, 4, 2];
    for (let k = 0; k < 32; ++k) {
      const much = PULSE[bar] + (next - PULSE[bar]) * k / 32;
      const note = chord.pad[notes[k % 8]] + 12;
      tine(start + k * BEAT / 2, note, 0.05 * much * (k % 4 ? 0.75 : 1), 0.28, k % 2 ? 0.45 : -0.45, 0.5, 0.012);
    }
  }
});

// Air: noise through a slow, wide band, breathing with the chords. Its last second gives way to its first.
{
  const extra = RATE * 2, breath = [new Float32Array(LOOP + extra), new Float32Array(LOOP + extra)];
  for (const channel of breath) {
    let low = 0, band = 0;
    for (let i = 0; i < channel.length; ++i) {
      const t = i / RATE;
      const g = 2 * Math.sin(Math.PI * (900 + 500 * Math.sin(2 * Math.PI * t / 24)) / RATE);
      const high = (random() * 2 - 1) - low - band * 0.9;
      band += g * high; low += g * band;
      channel[i] = band * 0.034 * (0.55 + 0.45 * Math.sin(2 * Math.PI * t / BAR - 1.2));
    }
  }
  for (let i = 0; i < LOOP; ++i) {
    const k = Math.min(1, i / extra), a = Math.sin(k * Math.PI / 2), b = Math.cos(k * Math.PI / 2);
    sendL[i] += breath[0][i] * a + (i < extra ? breath[0][LOOP + i] * b : 0);
    sendR[i] += breath[1][i] * a + (i < extra ? breath[1][LOOP + i] * b : 0);
  }
}

// The hall: eight delay lines feeding each other (a feedback delay network), damped as air damps. It goes
// round the loop twice and keeps the second time, when the tail of the end already lies under the start.
{
  const delays = [1789, 2137, 2539, 2903, 3347, 3767, 4211, 4663].map(n => Math.round(n * 1.35));
  const lines = delays.map(n => new Float32Array(n)), damp = new Float32Array(8), at = new Int32Array(8), v = new Float32Array(8);
  const keep = delays.map(n => 10 ** (-3 * n / RATE / 4.6));           // 4.6 s to fall by 60 dB
  let lowL = 0, lowR = 0;
  for (let round = 0; round < 2; ++round)
    for (let i = 0; i < LOOP; ++i) {
      let sum = 0;
      for (let k = 0; k < 8; ++k) {
        const x = lines[k][at[k]];
        damp[k] += 0.34 * (x - damp[k]);
        v[k] = damp[k] * keep[k];
        sum += v[k];
      }
      const wetL = v[0] - v[2] + v[4] - v[6], wetR = v[1] - v[3] + v[5] - v[7];
      for (let k = 0; k < 8; ++k) {
        lines[k][at[k]] = v[k] - sum * 0.25 + (k % 2 ? sendR[i] : sendL[i]) * 0.5;
        if (++at[k] >= lines[k].length) at[k] = 0;
      }
      if (round) {
        // Nothing below 120 Hz in the hall: the root stays firm.
        lowL += 0.0157 * (wetL - lowL); lowR += 0.0157 * (wetR - lowR);
        left[i] += (wetL - lowL) * 0.55; right[i] += (wetR - lowR) * 0.55;
      }
    }
}

let top = 0;
for (let i = 0; i < LOOP; ++i) top = Math.max(top, Math.abs(left[i]), Math.abs(right[i]));
const gain = 10 ** ((HOME ? -14 : -3) / 20) / top;                       // peaks at -3 dBFS; on the Home screen about as loud as other apps

if (HOME) {
  const {encodeLoop} = await import('./at9.mjs');
  const tune = encodeLoop(left.map(v => v * gain), right.map(v => v * gain));
  mkdirSync(dirname(out), {recursive: true});
  writeFileSync(out, tune);
  console.log(`Home tune -> ${out}, ${LOOP / RATE} s, ${tune.length} bytes`);
  process.exit(0);
}

// The file has a second of the end before the loop and a second of the start after it, so the encoder sees
// the same sound on both sides of the seam. The player reads the loop from the comments.
const LEAD = RATE, frames = LOOP + 2 * LEAD, wav = Buffer.alloc(44 + frames * 4);
wav.write('RIFF', 0); wav.writeUInt32LE(36 + frames * 4, 4); wav.write('WAVEfmt ', 8); wav.writeUInt32LE(16, 16);
wav.writeUInt16LE(1, 20); wav.writeUInt16LE(2, 22); wav.writeUInt32LE(RATE, 24); wav.writeUInt32LE(RATE * 4, 28);
wav.writeUInt16LE(4, 32); wav.writeUInt16LE(16, 34); wav.write('data', 36); wav.writeUInt32LE(frames * 4, 40);
const dither = () => random() - random();
for (let i = 0; i < frames; ++i) {
  const from = (i - LEAD + LOOP) % LOOP;
  wav.writeInt16LE(Math.round(left[from] * gain * 32767 + dither()), 44 + i * 4);
  wav.writeInt16LE(Math.round(right[from] * gain * 32767 + dither()), 46 + i * 4);
}
mkdirSync(dirname(out), {recursive: true});
const plain = out.replace(/\.ogg$/, '') + '.wav';
writeFileSync(plain, wav);
// A fixed serial number: the same music makes the same file.
const encode = start => execFileSync('oggenc', ['-Q', '-q', '3', '-s', '1', '-t', 'Ghost VR', '-a', 'theghostonline',
  '-c', `LOOPSTART=${start}`, '-c', `LOOPLENGTH=${LOOP}`, '-o', out, plain], {stdio: 'inherit'});
encode(LEAD);
// Encoded, the two sides of the seam differ by the encoder's noise. Any point of the two spare seconds can be
// the seam, so the loop starts where they differ least.
const again = out.replace(/\.ogg$/, '') + '.decoded.wav';
execFileSync('oggdec', ['-Q', '-o', again, out], {stdio: 'inherit'});
const decoded = readFileSync(again).subarray(44);
rmSync(again);
let seam = LEAD, least = Infinity;
const apart = i => Math.abs(decoded.readInt16LE(i * 4) - decoded.readInt16LE((i + LOOP) * 4))
  + Math.abs(decoded.readInt16LE(i * 4 + 2) - decoded.readInt16LE((i + LOOP) * 4 + 2));
for (let at = LEAD / 4; at < LEAD * 7 / 4; ++at) {
  if (apart(at) > 4) continue;
  let sum = 0;
  for (let i = at - 48; i < at + 48; ++i) sum += apart(i);
  if (sum < least) { least = sum; seam = at; }
}
encode(seam);
if (process.env.KEEP_WAV !== '1') rmSync(plain);
console.log(`music -> ${out}, ${LOOP / RATE} s, seam at ${seam} (${(least / 192).toFixed(1)} of 32768 apart)`);
