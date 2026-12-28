// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// One Text of PS5 React holds 255 bytes: a longer text goes in as several.
const MOST = 240;
const bytes = text => { let n = 0; for (const letter of text) { const code = letter.codePointAt(0); n += code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4; } return n; };

/** A text as pieces of at most `most` bytes, each ending with a sentence, else with a word. */
export function piecesOf(text, most = MOST) {
  const out = [];
  let piece = '';
  const add = part => { if (piece && bytes(piece) + 1 + bytes(part) > most) { out.push(piece); piece = part; } else piece = piece ? `${piece} ${part}` : part; };
  for (const sentence of String(text || '').trim().split(/(?<=[.!?…])\s+/)) {
    if (!sentence) continue;
    if (bytes(sentence) <= most) { add(sentence); continue; }
    for (const word of sentence.split(/\s+/)) add(bytes(word) > most ? `${[...word].slice(0, 50).join('')}…` : word);
  }
  if (piece) out.push(piece);
  return out;
}
