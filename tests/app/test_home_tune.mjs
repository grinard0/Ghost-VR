// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Our ATRAC9 encoder (app/tools/at9.mjs) and the tune it made (sce_sys/snd0.at9): what goes in comes out of FFmpeg's
// decoder again, loud, quiet, silent and hard to code, and the tune decodes to its end and loops without a click.
import {spawnSync} from 'node:child_process';
import {mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {encodeLoop} from '../../app/tools/at9.mjs';

const RATE = 48000, DELAY = 256, here = dirname(fileURLToPath(import.meta.url)), temp = mkdtempSync(join(tmpdir(), 'gv-at9-'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const has = spawnSync('ffmpeg', ['-hide_banner', '-decoders'], {encoding: 'utf8'});
if (has.error || !/ atrac9 /.test(has.stdout)) { console.log('home tune: no FFmpeg with ATRAC9 here, not checked'); process.exit(0); }

function decode(file) {
  const run = spawnSync('ffmpeg', ['-v', 'error', '-i', file, '-f', 'f32le', '-'], {maxBuffer: 1 << 28});
  const sound = new Float32Array(run.stdout.buffer.slice(run.stdout.byteOffset, run.stdout.byteOffset + run.stdout.length));
  return {errors: String(run.stderr), sound, at: (i, c) => -sound[(i + DELAY) * 2 + c]};   // FFmpeg gives it upside down (LibAtrac9 does not)
}
const noise = (one, other) => 10 * Math.log10(one / Math.max(other, 1e-20));
function through(name, seconds, make, least) {
  const n = Math.round(seconds * RATE), sides = [0, 1].map(c => Float32Array.from({length: n}, (_, i) => make(i / RATE, c, i)));
  const file = join(temp, 'one.at9');
  writeFileSync(file, encodeLoop(...sides));
  const out = decode(file);
  let sound = 0, wrong = 0;
  for (let i = 0; i < n; ++i) for (const c of [0, 1]) { sound += sides[c][i] ** 2; wrong += (sides[c][i] - out.at(i, c)) ** 2; }
  const under = noise(sound, wrong);
  expect(`${name}: decoded without an error, ${sound ? `noise ${under.toFixed(1)} dB under it` : `silence at ${(10 * Math.log10(wrong / n / 2 + 1e-20)).toFixed(0)} dB`}`,
    !out.errors && out.sound.length >= (n + DELAY) * 2 && (sound ? under >= least : wrong / n / 2 < 1e-9));
}
let seed = 7;
const random = () => { seed = Math.imul(seed ^ seed >>> 15, 2246822519) + 0x6d2b79f5 | 0; return (seed >>> 0) / 2 ** 31 - 1; };
const sine = f => t => Math.sin(2 * Math.PI * f * t);

try {
  through('a soft chord', 1, (t, c) => 0.1 * (sine(220)(t) + sine(277 + c)(t) + sine(330)(t)), 30);
  through('a full-scale tone', 0.5, t => 0.99 * sine(997)(t), 30);
  through('a tone on one side only', 0.5, (t, c) => (c ? 0 : 0.5 * sine(440)(t)), 30);
  through('silence', 0.3, () => 0, 0);
  through('a tone at the edge of hearing', 0.3, t => 0.0004 * sine(1000)(t), 10);
  through('strikes out of silence', 1, t => (t % 0.25 < 0.02 ? 0.8 * sine(1500)(t) * (1 - t % 0.25 / 0.02) : 0), 12);
  through('strikes on one side, a sweep on the other', 1, (t, c) => (c ? 0.9 * sine(200 + 7000 * t)(t) : t % 0.2 < 0.01 ? 0.9 * random() : 0), 8);
  through('full noise on both sides (more than the format holds: treble goes first)', 0.5, () => 0.7 * random(), 1);

  const tune = join(here, '../../app/ghost-vr/sce_sys/snd0.at9'), bytes = readFileSync(tune), {errors, at, sound} = decode(tune);
  const length = bytes.readUInt32LE(bytes.indexOf('fact') + 8), loop = bytes.indexOf('smpl') + 8 + 44;
  expect('the tune: decodes to its end without an error', !errors && sound.length / 2 >= length + DELAY && length === 48 * RATE);
  expect('the tune: its loop is all of it', bytes.readUInt32LE(loop) === DELAY && bytes.readUInt32LE(loop + 4) === DELAY + length - 1);
  let top = 0, most = 0, seam = 0;
  for (let i = 1; i < length; ++i) for (const c of [0, 1]) { top = Math.max(top, Math.abs(at(i, c))); if (i < 2 * RATE) most = Math.max(most, Math.abs(at(i, c) - at(i - 1, c))); }
  for (const c of [0, 1]) seam = Math.max(seam, Math.abs(at(0, c) - at(length - 1, c)));
  expect(`the tune: no click where it starts again (a step of ${seam.toFixed(4)}, ${most.toFixed(4)} within the sound)`, seam <= most);
  expect(`the tune: soft, and nothing clips (peak ${top.toFixed(2)})`, top > 0.1 && top < 0.3);
} finally {
  rmSync(temp, {recursive: true, force: true});
}
console.log(failed ? `home tune: ${failed} failed` : 'home tune: all passed');
process.exit(failed ? 1 : 0);
