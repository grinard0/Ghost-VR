// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What players say works lately, from theghostonline.dev (tools/compat_server.py): the games with the most It works
// presses this week and the ones a fix came out for. Ranks and dates only. The last answer is kept for when there's no
// network; with none yet, Home leaves those rows out.
import {FileSystem, Http} from '@ps5-react/core';
import {gameByKey} from '../catalog/index.js';
import {DATA_DIR, note} from './state.js';

const URL = 'https://theghostonline.dev/gvr/v1/charts.json';
const FILE = `${DATA_DIR}/charts.json`;

/** {trending: [key], fixed: [[key, version, day]]} from an answer, without what isn't one or isn't in the catalog. */
export function checkCharts(raw, known = gameByKey) {
  const keys = new Set();
  const once = key => typeof key === 'string' && !keys.has(key) && Boolean(known(key)) && Boolean(keys.add(key));
  const trending = (Array.isArray(raw?.trending) ? raw.trending : []).filter(once).slice(0, 30);
  keys.clear();
  const fixed = (Array.isArray(raw?.fixed) ? raw.fixed : [])
    .filter(one => Array.isArray(one) && /^\d+\.\d+\.\d+$/.test(one[1]) && /^\d{4}-\d{2}-\d{2}$/.test(one[2]) && once(one[0])).slice(0, 40);
  return {trending, fixed};
}

let charts = {trending: [], fixed: []};
try { charts = checkCharts(JSON.parse(FileSystem.readFile(FILE))); } catch { /* none yet */ }
const listeners = new Set();
export const subscribeCharts = listener => { listeners.add(listener); return () => listeners.delete(listener); };
export const trendingGames = () => charts.trending.map(gameByKey).filter(Boolean);
export const fixedGames = () => charts.fixed.map(([key]) => gameByKey(key)).filter(Boolean);
/** The release that last fixed a game, {version, day}, or null. */
export function fixOf(key) {
  const one = charts.fixed.find(([game]) => game === key);
  return one ? {version: one[1], day: one[2]} : null;
}

export async function refreshCharts() {
  try {
    const response = await Http.request(URL, {maxBytes: 256 * 1024});
    if (!response.ok) throw new Error(`the server answered ${response.status}`);
    const next = checkCharts(await response.json());
    if (JSON.stringify(next) === JSON.stringify(charts)) return;
    charts = next;
    FileSystem.writeFile(FILE, JSON.stringify(charts));
    for (const listener of listeners) listener();
  } catch (error) {
    note(`charts: ${error.message}`);
  }
}
