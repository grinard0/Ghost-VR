// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What a game's page says about the game itself: a few sentences, screenshots, who made it, how much room it takes. From
// Steam's store for a game that is there in any of its versions, else from OculusDB for a Quest or Meta one. Asked for
// when its page opens and kept on the console, so it is there at once the next time, without a network too.
import {FileSystem, Http} from '@ps5-react/core';
import {familyOf, steamId} from '../catalog/index.js';
import {DATA_DIR, note} from './state.js';

const DIR = `${DATA_DIR}/about`;
const KEEP_DAYS = 30, SHOTS = 12, TEXT = 420;
const known = new Map();

const ENTITIES = {amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", nbsp: ' ', reg: '®', trade: '™', copy: '©', hellip: '…', ndash: '–', mdash: ', ', rsquo: '’', lsquo: '‘', rdquo: '”', ldquo: '“'};
/** A store's text without its markup. */
export const plainText = text => String(text || '').replace(/<[^>]+>/g, ' ')
  .replace(/&(#x?[0-9a-f]+|[a-z]+);/gi, (whole, name) => (name[0] === '#' ? String.fromCodePoint(Math.min(0x10ffff, parseInt(name.replace(/^#x?/i, ''), /^#x/i.test(name) ? 16 : 10) || 32)) : ENTITIES[name.toLowerCase()] ?? whole))
  .replace(/\s+/g, ' ').trim();

/** The first sentences of a text, up to `most` characters. */
export function opening(text, most = TEXT) {
  const whole = plainText(text);
  if (whole.length <= most) return whole;
  const cut = whole.slice(0, most), end = Math.max(cut.lastIndexOf('. '), cut.lastIndexOf('! '), cut.lastIndexOf('? '));
  return end > most / 3 ? cut.slice(0, end + 1) : `${cut.slice(0, cut.lastIndexOf(' '))}…`;
}

const httpsOnly = url => (typeof url === 'string' && /^https:\/\//.test(url) && url.length < 400 ? url : null);

/** Steam's "3000MB" as "3 GB", "900 mb" as "900 MB". */
export function sizeText(size) {
  const [, count, unit] = /([\d.,]+)\s*([GMT]B)/i.exec(size), mb = unit.toUpperCase() === 'MB' && /^\d+$/.test(count) ? Number(count) : 0;
  return mb >= 1000 ? `${Math.round(mb / 100) / 10} GB` : `${count} ${unit.toUpperCase()}`;
}

/** {text, shots: [{thumb, full}], maker, released, size} of Steam's answer for an app, or null. */
export function fromSteam(answer, appid) {
  const data = answer?.[appid]?.success ? answer[appid].data : null;
  if (!data) return null;
  const needs = plainText(data.pc_requirements?.minimum || ''), size = /(?:Storage|Hard Drive|Hard Disk Space)\s*:\s*([\d.,]+\s*[GMT]B)/i.exec(needs)?.[1];
  return {
    text: opening(data.short_description || data.about_the_game),
    shots: (Array.isArray(data.screenshots) ? data.screenshots : []).map(shot => ({thumb: httpsOnly(shot?.path_thumbnail), full: httpsOnly(shot?.path_full)})).filter(shot => shot.thumb && shot.full).slice(0, SHOTS),
    maker: plainText((data.developers || data.publishers || [])[0] || '').slice(0, 80), released: data.release_date?.coming_soon ? '' : plainText(data.release_date?.date).slice(0, 30), size: size ? sizeText(size) : '',
  };
}

/** The same of OculusDB's, which has no screenshots. Its text is Markdown, headings and shouting first. */
export function fromMeta(data) {
  if (!data || typeof data !== 'object') return null;
  const lines = String(data.display_long_description || '').split('\n').map(line => line.replace(/\[[^\]]*\](\([^)]*\))?/g, '').trim())
    .filter(line => line && !/^(#|>|[-*+] |\||!)/.test(line) && !/^\*\*[^*]+\*\*$/.test(line)).map(line => line.replace(/[*_`]/g, ''));
  return {text: opening(lines.join(' ')), shots: [], maker: plainText(data.publisher_name).slice(0, 80),
    released: data.release_date > 0 ? String(new Date(data.release_date * 1000).getUTCFullYear()) : '', size: /^[\d.,]+ ?[KMGT]i?B$/.test(data.requiredSpaceAdjustedFormatted || '') ? data.requiredSpaceAdjustedFormatted : ''};
}

/** Where a game is asked about: {id, url, read}, or null. */
export function sourceOf(game) {
  const versions = [game, ...familyOf(game).filter(one => one !== game)];
  const appid = versions.map(steamId).find(Boolean);
  if (appid) return {id: `steam-${appid}`, url: `https://store.steampowered.com/api/appdetails?appids=${appid}&l=english`, read: answer => fromSteam(answer, appid)};
  const meta = versions.map(one => one.i?.quest || one.i?.meta).find(Boolean);
  return meta && /^\d+$/.test(meta) ? {id: `meta-${meta}`, url: `https://oculusdb.rui2015.me/api/v1/id/${meta}`, read: fromMeta} : null;
}

function saved(id) {
  try { return JSON.parse(FileSystem.readFile(`${DIR}/${id}.json`)); } catch { return null; }
}

/** What is known of a game now, or null. */
export function aboutNow(game) {
  const source = game && sourceOf(game);
  if (!source) return null;
  if (!known.has(source.id)) { const kept = saved(source.id); if (kept) known.set(source.id, kept); }
  return known.get(source.id)?.about || null;
}

const asking = new Map();
/** Resolves with what a game's page can say, asked for again when what's kept is a month old; null without any. */
export function loadAbout(game) {
  const source = game && sourceOf(game);
  if (!source) return Promise.resolve(null);
  const now = aboutNow(game);
  if (now && Date.now() - (known.get(source.id).at || 0) < KEEP_DAYS * 86400000) return Promise.resolve(now);
  if (!asking.has(source.id)) asking.set(source.id, ask(source).finally(() => asking.delete(source.id)));
  return asking.get(source.id).then(next => next || now);
}

async function ask({id, url, read}) {
  try {
    const response = await Http.request(url, {headers: {'User-Agent': 'ghost-vr'}, maxBytes: 1024 * 1024});
    if (!response.ok) throw new Error(`the store answered ${response.status}`);
    const about = read(await response.json());
    if (!about) return null;
    const kept = {at: Date.now(), about};
    known.set(id, kept);
    FileSystem.mkdir(DIR, {recursive: true});
    FileSystem.writeFile(`${DIR}/${id}.json`, JSON.stringify(kept));
    return about;
  } catch (error) {
    note(`about ${id}: ${error?.message || error}`);
    return null;
  }
}
