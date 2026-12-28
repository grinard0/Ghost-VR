// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Mods to go on to from a mod's page: the other ones of its game, then the same kind of mod for games like it.
import {familyOf} from '../catalog/index.js';
import {likeness} from '../catalog/similar.js';
import {allMods, byPopular} from './community.js';

/** Up to `most` mods like one, without its own and without shared fixes for other games. */
export function similarMods(mod, most = 14, mods = allMods()) {
  const versions = new Set(familyOf(mod.game).map(game => game.k)), found = [];
  for (const other of mods) {
    if (other.id === mod.id || other.pulled) continue;
    const same = other.games.some(key => versions.has(key));
    if (!same && other.kind === 'settings') continue;
    const alike = same ? 20 : likeness(mod.game, other.game);
    if (alike > 0) found.push([alike + (other.kind === mod.kind ? 1.5 : 0) + (other.maker === mod.maker ? -3 : 0), other]);
  }
  return found.sort((a, b) => b[0] - a[0] || byPopular(a[1], b[1])).slice(0, most).map(([, other]) => other);
}
