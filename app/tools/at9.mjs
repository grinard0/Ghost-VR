// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Writes an ATRAC9 file, the format of the tune a PS5 or PS4 app plays on the Home screen (sce_sys/snd0.at9).
// Our own encoder: 48 kHz stereo at 192 kbit/s, four frames of 256 samples in 512 bytes. The format is known from
// the open decoders, LibAtrac9 (MIT, Alex Barney) and FFmpeg; at9_codes.json has its code tables, from the first.
//
// A frame is a lapped transform of 512 samples into 256 values, in 30 units from low to high. Each unit has a level
// (a power of two), and its values are stored as steps of that level. How fine the steps are follows from the levels
// and from one curve a frame, the "gradient": the encoder tries a few curves and keeps the one that fits the bytes it
// has with the least audible noise.
import {readFileSync} from 'node:fs';

const N = 256, FRAMES = 4, SUPERFRAME = 512;
const BANDS = 17;                                                     // of 18: up to 20 kHz
const UNITS_OF_BAND = [0, 4, 8, 10, 12, 13, 14, 15, 16, 18, 20, 21, 22, 23, 24, 25, 26, 28, 30];
const UNITS = UNITS_OF_BAND[BANDS];
const COUNT = [2, 2, 2, 2, 2, 2, 2, 2, 4, 4, 4, 4, 8, 8, 8, 8, 8, 8, 8, 8, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16];
const FROM = COUNT.reduce((all, n) => [...all, all.at(-1) + n], [0]);
const SHAPE = COUNT.map(n => ({2: 0, 4: 1, 8: 2, 16: 3})[n]);         // which table a unit of this size takes
const WEIGHTS = [
  [0, 0, 0, 1, 1, 2, 2, 2, 2, 2, 2, 3, 2, 3, 3, 4, 4, 4, 4, 4, 4, 5, 5, 6, 6, 7, 7, 8, 10, 12, 12, 12],
  [3, 2, 2, 1, 1, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 2, 3, 3, 4, 5, 7, 10, 10, 10],
  [0, 2, 4, 5, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 7, 7, 7, 7, 8, 9, 12, 12, 12],
  [0, 1, 1, 2, 2, 2, 3, 3, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6, 6, 7, 8, 8, 10, 11, 11, 12, 13, 13, 13, 13],
  [0, 2, 2, 3, 3, 4, 4, 5, 4, 5, 5, 5, 5, 6, 7, 8, 8, 8, 8, 9, 9, 9, 10, 10, 11, 12, 12, 13, 13, 14, 14, 14],
  [1, 1, 0, 0, 0, 0, 1, 0, 0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 5, 6, 7, 7, 9, 11, 11, 11],
  [0, 5, 8, 10, 11, 11, 12, 12, 12, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 12, 12, 12, 12, 13, 15, 15, 15],
  [0, 2, 3, 4, 5, 6, 6, 7, 7, 8, 8, 8, 9, 9, 10, 10, 10, 11, 11, 11, 11, 11, 11, 12, 12, 12, 12, 13, 13, 15, 15, 15],
];
const CURVE = [1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 5, 5, 6, 7, 8, 9, 10, 11, 12, 13, 15, 16, 18, 19, 20, 21, 22, 23, 24, 25, 26, 26, 27, 27, 28, 28, 28, 29, 29, 29, 29, 30, 30, 30, 30];
// FFmpeg up to 8.1 has a slip in it (6 for 16). A frame where that would show takes another curve, so it plays there as well.
const CURVE_FFMPEG = CURVE.with(24, 6);

const BOOKS = Object.fromEntries(JSON.parse(readFileSync(new URL('./at9_codes.json', import.meta.url), 'utf8')).books
  .map(([name, values, bits, lengths, codes]) => [name, {values, bits, lengths, codes}]));

class Bits {
  constructor(bytes) { this.bytes = new Uint8Array(bytes); this.at = 0; }
  put(value, bits) {
    for (let k = bits - 1; k >= 0; --k, ++this.at) if (value >> k & 1) this.bytes[this.at >> 3] |= 128 >> (this.at & 7);
  }
  align() { this.at = this.at + 7 & ~7; }
}

// ---- the transform --------------------------------------------------------------------------------------------
const RISE = Float64Array.from({length: N}, (_, i) => (Math.sin(((i + 0.5) / N - 0.5) * Math.PI) + 1) / 2);
const COS = Float64Array.from({length: 8 * N}, (_, i) => Math.cos(Math.PI * i / (4 * N)));   // cos(pi/N (n+1/2)(k+1/2))
const folded = new Float64Array(N);
/** The 256 values of the 512 samples from `at`. */
function transform(sound, at) {
  const H = N / 2, x = i => sound[at + i] * (i < N ? RISE[i] : RISE[2 * N - 1 - i]);
  for (let i = 0; i < H; ++i) {
    folded[i] = -x(N + H - 1 - i) - x(N + H + i);
    folded[H + i] = x(i) - x(N - 1 - i);
  }
  const values = new Float64Array(N);
  for (let k = 0; k < N; ++k) {
    let sum = 0;
    for (let n = 0; n < N; ++n) sum += folded[n] * COS[(2 * n + 1) * (2 * k + 1) % (8 * N)];
    values[k] = sum * 2 / N;
  }
  return values;
}

// ---- levels ---------------------------------------------------------------------------------------------------
const scaleOf = level => 2 ** (level - 15);
function levelsOf(values) {
  return Array.from({length: UNITS}, (_, u) => {
    let top = 0;
    for (let i = FROM[u]; i < FROM[u + 1]; ++i) top = Math.max(top, Math.abs(values[i]));
    return top < 2 ** -15 ? 0 : Math.min(31, Math.max(0, Math.ceil(Math.log2(top)) + 15));
  });
}

/** The ways to write one channel's levels: [bits, write(bits)] each; the shortest is taken. */
function levelCodes(levels, channel, first, other, before) {
  const ways = [];
  const add = (mode, fields, book, symbols) => {
    let size = 2;
    for (const [, bits] of fields) size += bits;
    if (book) for (const s of symbols) { if (!book.lengths[s]) return; size += book.lengths[s]; }
    ways.push([size, out => {
      out.put(mode, 2);
      for (const [value, bits] of fields) out.put(value, bits);
      if (book) for (const s of symbols) out.put(book.codes[s], book.lengths[s]);
    }]);
  };
  // differences from one unit to the next, against one of eight ready-made shapes
  WEIGHTS.forEach((shape, w) => {
    const t = levels.map((level, u) => level + shape[u]), base = Math.min(31, ...t), span = Math.max(...t) - base;
    for (let L = 3; L <= 6; ++L) if (span < 1 << L)
      add(0, [[w, 3], [base, 5], [L - 3, 2], [t[0] - base, L]], BOOKS[`u${L}`], t.slice(1).map((v, u) => v - t[u] & (1 << L) - 1));
  });
  if (channel === 0) {   // plain
    const low = Math.min(...levels), span = Math.max(...levels) - low;
    for (let L = 2; L <= 5; ++L) if (L === 5 || span < 1 << L)
      add(1, [[L - 2, 2], ...(L < 5 ? [[low, 5]] : []), ...levels.map(level => [L < 5 ? level - low : level, L])]);
  }
  // against the other channel, or the frame before
  const near = (mode, base) => {
    const d = levels.map((level, u) => level - base[u]);
    for (let L = 2; L <= 5; ++L) if (Math.min(...d) >= -(1 << L - 1) && Math.max(...d) < 1 << L - 1)
      add(mode, [[L - 2, 2]], BOOKS[`s${L}`], d.map(v => v & (1 << L) - 1));
  };
  const nearSteps = (mode, base) => {
    const d = levels.map((level, u) => level - base[u]), low = Math.max(-16, Math.min(15, Math.min(...d))), span = Math.max(...d) - low;
    if (Math.min(...d) < low) return;
    for (let L = 1; L <= 4; ++L) if (span < 1 << L)
      add(mode, [[low + 16, 5], [L - 1, 2], [d[0] - low, L]], BOOKS[`u${L}`], d.slice(1).map((v, u) => v - d[u] & (1 << L) - 1));
  };
  if (channel === 1) { near(1, other); nearSteps(2, other); if (!first) near(3, before); }
  else if (!first) { near(2, before); nearSteps(3, before); }
  return ways.reduce((best, way) => (way[0] < best[0] ? way : best));
}

// ---- how fine each unit's steps are, as the decoder works it out ----------------------------------------------
function gradient({start, value}, steep = CURVE) {
  const g = new Array(UNITS).fill(value), units = 31 - start, rise = 31 - value;
  if (units > 0 && rise > 0) for (let u = start; u < Math.min(31, UNITS); ++u) g[u] = value + 1 + Math.trunc(steep[Math.trunc((u - start) * 48 / units)] * ((rise - 1) / 31));
  return g;
}
function precisions(levels, curve, {mode, boundary}) {
  const extra = new Array(UNITS).fill(0);
  for (let u = 1; u < UNITS; ++u) {
    const step = levels[u] - levels[u - 1];
    if (step > 1) extra[u] += Math.min(step - 1, 5);
    else if (step < -1) extra[u - 1] += Math.min(-step - 1, 5);
  }
  const share = [0, 1 / 2, 3 / 8, 1 / 4][mode];
  return levels.map((level, u) => Math.max(1, Math.trunc((level + extra[u] - curve[u]) * share)) + (u < boundary ? 1 : 0));
}
/** Which of the two table sets a unit takes: the second one where it stands out from its neighbours. */
function tableSet(levels) {
  const set = new Array(UNITS).fill(0), at = u => levels[Math.min(u, UNITS - 1)];
  const mean = Math.trunc((levels.slice(0, 12).reduce((a, b) => a + b, 0) + 6) / 12);
  for (let u = 8; u < UNITS; ++u) {
    const low = Math.min(at(u - 1), at(u + 1));
    if (at(u) - low >= 3 || 2 * at(u) - at(u - 1) - at(u + 1) >= 3) set[u] = 1;
    else if (u >= 12 && at(u) - low >= 2 && at(u) >= mean - (COUNT[u] === 16 ? 1 : 0)) set[u] = 1;
  }
  return set;
}

const stepOf = p => 1 / (2 ** p - 0.5);
const fineStep = p => stepOf(p) / 65535;
/** One unit's values as whole steps. Above 15 bits the rest goes in a second, finer round. */
function steps(values, u, level, p) {
  const scale = scaleOf(level), coarse = Math.min(p, 15), step = stepOf(coarse), top = 2 ** coarse - 1, whole = [], rest = [];
  for (let i = FROM[u]; i < FROM[u + 1]; ++i) {
    const v = values[i] / scale, q = Math.max(-top, Math.min(top, Math.round(v / step)));
    whole.push(q);
    if (p > 15) { const f = 2 ** (p - 15) - 1; rest.push(Math.max(-f, Math.min(f, Math.round((v - q * step) / fineStep(p - 15))))); }
  }
  return {whole, rest};
}
/** The table's symbols for a unit: several small values in one. */
function symbolsOf(whole, book) {
  const mask = (1 << book.bits) - 1, all = [];
  for (let i = 0; i < whole.length; i += book.values) {
    let s = 0;
    for (let k = book.values - 1; k >= 0; --k) s = s << book.bits | whole[i + k] & mask;
    all.push(s);
  }
  return all;
}
const bookOf = (set, u, p) => (p + 1 <= 7 ? BOOKS[`${set}${p + 1}${SHAPE[u]}`] : null);

/** A channel in one frame, its units from `end` on left out. Sizes and noise are kept: the search asks for the same
 * precision of a unit many times. */
function channelOf(values, end = UNITS) {
  const energy = COUNT.slice(0, UNITS).map((n, u) => { let e = 0; for (let i = FROM[u]; i < FROM[u + 1]; ++i) e += values[i] ** 2; return e / n; });
  // What hides a unit's noise: 20 dB under what is around it, falling off quickly to the low side and slowly to the high
  // one, and never less than what nobody hears in a quiet room (more of it from 9 kHz up).
  const under = (u, own) => energy.reduce((t, e, v) => (v === u && !own ? t : Math.max(t, e * 10 ** -(2 + (v > u ? 1.4 * (v - u) : 0.7 * (u - v))))), 0.02 * 2 ** Math.max(0, u - 20));
  const hidden = energy.map((_, u) => under(u, true));
  // A unit that is hidden altogether is left out: zeros cost next to nothing, at a level close to the one before.
  const silent = energy.map((e, u) => COUNT[u] >= 8 && (u >= end || e < under(u, false)));
  values = values.map((v, i) => (silent[FROM.findIndex(from => from > i) - 1] ? 0 : v));
  const levels = levelsOf(values);
  silent.forEach((is, u) => { if (is) levels[u] = Math.max(0, levels[u - 1] - 1); });
  const set = tableSet(levels), known = levels.map(() => []);
  const at = (u, p) => known[u][p] ??= (() => {
    const {whole, rest} = steps(values, u, levels[u], p), book = bookOf(set[u], u, p), scale = scaleOf(levels[u]);
    let size = p > 15 ? COUNT[u] * (p - 14) : 0, symbols = null, noise = 0;
    if (book) {
      symbols = symbolsOf(whole, book);
      // A unit's level is always the right one for its loudest value, so the tables have no code for a unit of zeros only.
      // Silence gets one value of level 0 instead, far under what 16 bits can hold.
      if (levels[u] === 0 && symbols.some(s => !book.lengths[s])) { for (let k = 0; k < whole.length; k += book.values) whole[k] = 1 << p - 1; symbols = symbolsOf(whole, book); }
      for (const s of symbols) { if (!book.lengths[s]) throw new Error(`at9: no code for ${s} in ${set[u]}${p + 1}${SHAPE[u]}`); size += book.lengths[s]; }
    } else size += COUNT[u] * (Math.min(p, 15) + 1);
    for (let k = 0; k < whole.length; ++k) noise += (values[FROM[u] + k] - scale * (whole[k] * stepOf(Math.min(p, 15)) + (rest[k] ?? 0) * (p > 15 ? fineStep(p - 15) : 0))) ** 2;
    return {size, symbols, whole, rest, book, noise: Math.log2(1 + noise / COUNT[u] / hidden[u]) * COUNT[u]};
  })();
  return {levels, at};
}

// ---- a frame --------------------------------------------------------------------------------------------------
function frame(out, channels, index, before, room) {
  const first = index === 0, codes = [];
  codes[0] = levelCodes(channels[0].levels, 0, first, null, before[0]);
  codes[1] = levelCodes(channels[1].levels, 1, first, channels[0].levels, before[1]);
  const side = 2 + (first ? 9 : 0) + 2 + 10 + 4 + 2 + 1 + codes[0][0] + codes[1][0];
  const tryOut = choice => {
    const curve = gradient(choice), other = gradient(choice, CURVE_FFMPEG), p = channels.map(c => precisions(c.levels, curve, choice));
    let size = side, noise = 0;
    if (channels.some((c, k) => precisions(c.levels, other, choice).some((v, u) => v !== p[k][u]))) noise = Infinity;
    channels.forEach((c, k) => { for (let u = 0; u < UNITS; ++u) { const one = c.at(u, p[k][u]); size += one.size; noise += one.noise; } });
    return {...choice, p, size, noise};
  };
  let best = null;
  for (const mode of [1, 2, 3]) for (const start of [0, 6, 12, 18, 24, 30]) {
    let low = 1, high = 30;   // the lowest curve that fits
    while (low < high) {
      const middle = low + high >> 1;
      if (tryOut({mode, start, value: middle, boundary: 0}).size <= room) high = middle; else low = middle + 1;
    }
    let one = tryOut({mode, start, value: low, boundary: 0});
    if (one.size > room) continue;
    let few = 0, many = 15;   // what is left goes to the lowest units, a bit each
    while (few < many) {
      const middle = few + many + 1 >> 1;
      if (tryOut({mode, start, value: low, boundary: middle}).size <= room) few = middle; else many = middle - 1;
    }
    if (few) one = tryOut({mode, start, value: low, boundary: few});
    if (one.noise < (best?.noise ?? Infinity)) best = one;
  }
  if (!best) return false;
  const from = out.at;
  out.put(first ? 0 : 1, 1); out.put(first ? 0 : 1, 1);                // the band numbers are in the first frame only
  if (first) { out.put(BANDS - 3, 4); out.put(BANDS - 3, 4); out.put(0, 1); }
  out.put(best.mode, 2); out.put(best.start, 5); out.put(best.value, 5); out.put(best.boundary, 4);
  out.put(0, 2); out.put(0, 1);                                        // no shared channels, nothing extra
  channels.forEach((c, k) => {
    codes[k][1](out);
    const units = best.p[k].map((p, u) => [p, c.at(u, p)]);
    for (const [p, one] of units) {
      if (one.book) for (const s of one.symbols) out.put(one.book.codes[s], one.book.lengths[s]);
      else for (const q of one.whole) out.put(q & (1 << Math.min(p, 15) + 1) - 1, Math.min(p, 15) + 1);
    }
    for (const [p, one] of units) for (const f of one.rest) out.put(f & (1 << p - 14) - 1, p - 14);
  });
  if (out.at - from !== best.size) throw new Error(`at9: ${out.at - from} bits written, ${best.size} counted`);
  out.align();
  return true;
}

/** An .at9 of two channels of samples in -1..1 at 48 kHz, looping from its end to its start. */
export function encodeLoop(left, right) {
  const length = left.length, count = Math.ceil((length + N) / (N * FRAMES));
  // The decoder starts one frame late. That frame gets the loop's end, and what fills the last one is its start again.
  const sounds = [left, right].map(channel => Float64Array.from({length: (count * FRAMES + 1) * N}, (_, i) => channel[((i - N) % length + length) % length] * 32767));
  const data = Buffer.alloc(count * SUPERFRAME);
  let before = [null, null];
  for (let s = 0; s < count; ++s) {
    const out = new Bits(SUPERFRAME + 4);
    for (let f = 0; f < FRAMES; ++f) {
      const values = sounds.map(sound => transform(sound, (s * FRAMES + f) * N));
      // Its share of what is left, and a little of the later frames' when it is the first (it has more to say).
      const left_ = (SUPERFRAME << 3) - out.at, share = Math.min(left_ - (FRAMES - 1 - f) * 640, Math.floor(left_ / (FRAMES - f) * (f === 0 ? 1.03 : 1)));
      const room = f === FRAMES - 1 ? left_ : share & ~7;
      let channels, end = UNITS;
      do channels = values.map(v => channelOf(v, end)); while (!frame(out, channels, f, before, room) && --end >= 12);   // too much for one frame: less treble
      if (end < 12) throw new Error('at9: a frame does not fit');
      before = channels.map(c => c.levels);
    }
    Buffer.from(out.bytes.subarray(0, SUPERFRAME)).copy(data, s * SUPERFRAME);
  }
  const chunk = (id, ...parts) => { const body = Buffer.concat(parts), head = Buffer.alloc(8); head.write(id); head.writeUInt32LE(body.length, 4); return Buffer.concat([head, body]); };
  const words = (...all) => { const b = Buffer.alloc(all.length * 4); all.forEach((v, i) => b.writeUInt32LE(v >>> 0, i * 4)); return b; };
  const format = Buffer.alloc(24);
  format.writeUInt16LE(0xfffe, 0); format.writeUInt16LE(2, 2); format.writeUInt32LE(48000, 4); format.writeUInt32LE(24000, 8);
  format.writeUInt16LE(SUPERFRAME, 12); format.writeUInt16LE(0, 14); format.writeUInt16LE(34, 16); format.writeUInt16LE(N * FRAMES, 18); format.writeUInt32LE(3, 20);
  const setup = Buffer.from([0xfe, 0x74 /* 48 kHz, one stereo pair */, (SUPERFRAME / FRAMES - 1) >> 3, ((SUPERFRAME / FRAMES - 1) & 7) << 5 | 2 << 3]);
  const riff = Buffer.concat([Buffer.from('WAVE'),
    chunk('fmt ', format, Buffer.from('d242e147ba368d4d88fc61654f8c836c', 'hex'), words(1), setup, words(0)),
    chunk('fact', words(length, N, N)),
    chunk('smpl', words(0, 0, 20833, 60, 0, 0, 0, 1, 24, 0, 0, N, N + length - 1, 0, 0)),
    chunk('data', data)]);
  const head = Buffer.alloc(8);
  head.write('RIFF'); head.writeUInt32LE(riff.length, 4);
  return Buffer.concat([head, riff]);
}
