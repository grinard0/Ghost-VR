// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Library's orders without sorting: tools/catalog/orders.py packs each one into a string, and a list is the games
// of an order that pass a test, taken in one walk. Only which games work changes while the app runs, so "popular" is
// walked once into works, not tried, doesn't work, on hold. Games added later (a community mod's) are put in place.
const FIRST = 35, BASE = 90, BACKSLASH = 92;
const digit = code => code - FIRST - (code > BACKSLASH ? 1 : 0);

/** A packed order as indices. */
export function unpack(text) {
  const out = new Array(text.length / 3);
  for (let i = 0, at = 0; at < text.length; i++, at += 3) {
    out[i] = (digit(text.charCodeAt(at)) * BASE + digit(text.charCodeAt(at + 1))) * BASE + digit(text.charCodeAt(at + 2));
  }
  return out;
}

const KIND = {works: 0, untested: 1, fails: 2, parked: 3};

/**
 * @param {object[]} versions every version of every game, `packed` made from the same list; games may be pushed on later
 * @param {{popular: string, name: string, newest: string}} packed
 * @param {{status: (game: object) => string, before: Record<string, (a: object, b: object) => number>}} how
 *   a game's status now, and per order the comparison that places a game added later
 */
export function createOrders(versions, packed, {status, before}) {
  const count = versions.length, made = new Map();
  let ranked = null;
  function base(name) {
    let order = made.get(name);
    if (!order) { order = unpack(packed[name]).map(index => versions[index]); order.known = count; made.set(name, order); }
    for (; order.known < versions.length; order.known++) {
      const game = versions[order.known];
      let low = 0, high = order.length;
      while (low < high) { const middle = (low + high) >> 1; if (before[name](order[middle], game) <= 0) low = middle + 1; else high = middle; }
      order.splice(low, 0, game);
    }
    return order;
  }
  return {
    /** Every version in an order; 'standing' is 'popular' with what works first. Not to be changed by the caller. */
    all(name) {
      if (name !== 'standing') return base(name);
      if (!ranked || ranked.length !== versions.length) {
        const parts = [[], [], [], []];
        for (const game of base('popular')) parts[KIND[status(game)] ?? 1].push(game);
        ranked = parts[0].concat(parts[1], parts[2], parts[3]);
      }
      return ranked;
    },
    /** The games in `set` (or passing `test`) in an order. */
    of(name, test) { return this.all(name).filter(test); },
    /** What works changed. */
    refresh() { ranked = null; },
  };
}
