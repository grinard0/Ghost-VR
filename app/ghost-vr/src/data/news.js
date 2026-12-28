// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What each version changed: the release notes on GitHub, cut into headings and lines for the What's new page. The last
// answer is kept, so the page opens at once and without a network.
import {FileSystem, Http} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {REPO} from './update.js';

const URL = `https://api.github.com/repos/${REPO}/releases?per_page=20`;
const FILE = `${DATA_DIR}/news.json`;
const MOST = 20;

const plain = text => text.replace(/!\[[^\]]*\]\([^)]*\)/g, '').replace(/\[([^\]]+)\]\([^)]*\)/g, '$1').replace(/<[^>]+>/g, '')
  .replace(/(\*\*|__|`)/g, '').replace(/(^|\s)\*(\S[^*]*)\*/g, '$1$2').replace(/\s+/g, ' ').trim();

/** A release's notes as [{title, lines: [{text, point}]}]: Markdown's headings start a part, a wrapped line joins the one
 * before it, a numbered step keeps its number and stands on its own line. */
export function partsOf(markdown) {
  const parts = [];
  let part = null, open = false;
  const into = () => { if (!part) { part = {title: '', lines: []}; parts.push(part); } return part; };
  for (const raw of String(markdown || '').split(/\r?\n/)) {
    const line = raw.trimEnd(), heading = /^#{1,6}\s+(.*)$/.exec(line), point = /^\s*[-*+]\s+(.*)$/.exec(line), step = /^\s*\d+[.)]\s/.test(line);
    if (!line.trim()) { open = false; continue; }
    if (/^\s*(\||```|---+$)/.test(line)) { open = false; continue; }   // tables and code don't fit a line of text
    if (heading) { part = {title: plain(heading[1]), lines: []}; parts.push(part); open = false; continue; }
    const text = plain((point ? point[1] : line).replace(/^\s*>\s?/, ''));
    if (!text) continue;
    if (point || step || !open) into().lines.push({text, point: Boolean(point)});
    else { const lines = into().lines; lines[lines.length - 1].text += ` ${text}`; }
    open = true;
  }
  return parts.filter(one => one.lines.length);
}

/** [{version, day, parts}] from GitHub's list, drafts left out. */
export function checkNews(raw) {
  return (Array.isArray(raw) ? raw : []).filter(one => one && !one.draft && /^v\d+(\.\d+)+/.test(one.tag_name)).slice(0, MOST)
    .map(one => ({version: one.tag_name.slice(1), day: String(one.published_at || '').slice(0, 10), parts: partsOf(String(one.body || '').slice(0, 20000))}));
}

let list = null;
const saved = () => { try { const all = JSON.parse(FileSystem.readFile(FILE)); return Array.isArray(all) ? all : []; } catch { return []; } };
/** The versions known now, newest first. */
export const news = () => (list ??= saved());

/** Asks GitHub again; what's known stays when it doesn't answer. */
export async function refreshNews() {
  try {
    const response = await Http.request(URL, {headers: {Accept: 'application/vnd.github+json', 'User-Agent': 'ghost-vr'}, maxBytes: 1024 * 1024});
    if (!response.ok) throw new Error(`GitHub answered ${response.status}`);
    const next = checkNews(await response.json());
    if (!next.length) return news();
    list = next;
    FileSystem.writeFile(FILE, JSON.stringify(next));
  } catch (error) {
    note(`news: ${error?.message || error}`);
  }
  return news();
}
