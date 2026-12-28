// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Games to go on to from a game's page: the same genres and the same kind of game first, better known ones before others.
import {allGames, familyOf} from './index.js';

const cache = new Map();

/** How alike two games are: a shared genre counts most, the first one more than the rest. */
export function likeness(game, other) {
  const a = game.g || '', b = other.g || '';
  let points = 0;
  for (let i = 0; i < a.length; i++) if (b.includes(a[i])) points += i === 0 ? 3 : 2;
  if (!points) return 0;
  if (a[0] === b[0]) points += 1;
  if (game.t === other.t) points += 1;
  if (game.e !== undefined && game.e === other.e) points += 2;
  if ((game.f || []).includes('coop') && (other.f || []).includes('coop')) points += 1;
  return points - Math.max(0, b.length - a.length) * 0.5;
}

/** Up to `most` games like one, without itself and its other versions. `among`: how many of the best known are looked at. */
export function similar(game, most = 16, among = 3000, games = allGames('popular')) {
  if (!game?.g) return [];
  const key = `${game.k}:${most}`;
  if (cache.has(key)) return cache.get(key);
  const own = new Set(familyOf(game)), found = [];
  for (let i = 0; i < games.length && i < among; i++) {
    const other = games[i];
    if (own.has(other) || other.s === 'fails' || other.t === 'other') continue;
    const points = likeness(game, other);
    if (points > 0) found.push([points - i / among * 2, other]);
  }
  const out = found.sort((a, b) => b[0] - a[0]).slice(0, most).map(([, other]) => other);
  if (cache.size > 60) cache.clear();
  cache.set(key, out);
  return out;
}
