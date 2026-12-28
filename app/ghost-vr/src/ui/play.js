// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Starting a game from anywhere in the app: the swell, the music making way, and a line on what happens.
import {showToast} from '../app/events.js';
import {launch} from '../data/launch.js';
import {playLaunch} from '../../sounds.js';

export async function playGame(game) {
  try {
    const online = await launch(game, line => showToast(line, {ms: 15000}));
    playLaunch();
    showToast(online || `Starting ${game.n}`, online ? {error: true} : undefined);
  } catch (error) { showToast(error.message, {error: true}); }
}
