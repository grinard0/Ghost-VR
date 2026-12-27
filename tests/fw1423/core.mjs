// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// PS5 React's platform (@ps5-react/core) for tests/fw1423, on a real folder that stands for the console's /
// (GV_OWNER_ROOT): /data/ghostvr/... is $GV_OWNER_ROOT/data/ghostvr/.... Every file call is node's own, so in a
// process started with tests/fw1423/owners.dylib it is made as that process's user (GV_OWNER).
// Files and folders are made as PS5 React makes them: a new file 0666, a new folder 0777, each chmod'ed past the
// umask (native/shared/shared_files.hpp), a download's partial file the same, an extraction 0777/0666
// (archives.cpp). GV_PS5_REACT=08ec8fc makes them as that build did: fs.writeFile 0644, fs.mkdir 0755 and a
// download 0600, each under the umask, and stat has no mode.
import {chmodSync, closeSync, existsSync, lstatSync, mkdirSync, mkdtempSync, openSync, readdirSync, readFileSync, renameSync,
  rmSync, rmdirSync, statSync, unlinkSync, writeSync} from 'node:fs';
import {execFileSync} from 'node:child_process';
import {tmpdir} from 'node:os';
import {join} from 'node:path';

const ROOT = process.env.GV_OWNER_ROOT;
if (!ROOT) throw new Error('core.mjs: GV_OWNER_ROOT names the folder that stands for the console');
const OLD = process.env.GV_PS5_REACT === '08ec8fc';
export const real = path => (String(path).startsWith('/') ? `${ROOT}${path}` : path);

const REASON = {EACCES: 'Permission denied', EPERM: 'Operation not permitted', ENOENT: 'No such file or directory',
  EEXIST: 'File exists', ENOTEMPTY: 'Directory not empty', ENOTDIR: 'Not a directory', EISDIR: 'Is a directory'};
const failed = (call, path, error) => {
  const text = new Error(`fs.${call} ${path}: ${REASON[error.code] || error.message}`);
  text.code = error.code;
  return text;
};
const attempt = (call, path, work) => {
  try {
    return work();
  } catch (error) {
    throw failed(call, path, error);
  }
};
const quietly = work => { try { work(); } catch { /* shared_files.hpp: a refused chmod never fails the create */ } };

const entry = (name, info) => ({name, isDirectory: info.isDirectory(), isFile: info.isFile(), size: info.size,
  modified: info.mtimeMs, device: String(info.dev), inode: String(info.ino), ...(OLD ? {} : {mode: info.mode & 0o7777})});

// shared_files::make_folder, or 08ec8fc's mkdir(path, 0755)
function makeFolder(path) {
  if (OLD) return mkdirSync(path, {mode: 0o755});
  mkdirSync(path, {mode: 0o777});
  quietly(() => chmodSync(path, 0o777));
}

// shared_files::open_file, or 08ec8fc's open(path, flags | O_CREAT, 0644)
function openFile(path, flags) {
  if (OLD) return openSync(path, flags, 0o644);
  try {
    const fd = openSync(path, flags.replace(/^([wa])\+?/, '$1x'), 0o666);
    quietly(() => chmodSync(path, 0o666));
    return fd;
  } catch (error) {
    if (error.code !== 'EEXIST') throw error;
    return openSync(path, flags);
  }
}

function write(path, text, flags) {
  const fd = openFile(path, flags);
  try {
    writeSync(fd, String(text));
  } finally {
    closeSync(fd);
  }
}

function removeTree(path) {
  const info = lstatSync(path);
  if (!info.isDirectory()) return unlinkSync(path);
  for (const name of readdirSync(path)) removeTree(join(path, name));
  return rmdirSync(path);
}

export const FileSystem = {
  appDir: '/app0',
  dataDir: '/download0',
  tempDir: '/temp0',
  readDir: path => attempt('readDir', path, () => readdirSync(real(path)).map(name => entry(name, statSync(join(real(path), name))))),
  stat: path => {
    try {
      const info = statSync(real(path));
      return entry(path.split('/').pop(), info);
    } catch (error) {
      if (error.code === 'ENOENT') return null;
      throw failed('stat', path, error);
    }
  },
  exists: path => existsSync(real(path)),
  readFile: path => attempt('readFile', path, () => readFileSync(real(path), 'utf8')),
  writeFile: (path, text) => attempt('writeFile', path, () => write(real(path), text, 'w')),
  appendFile: (path, text) => attempt('writeFile', path, () => write(real(path), text, 'a')),
  mkdir: (path, {recursive = false} = {}) => attempt('mkdir', path, () => {
    if (!recursive) return makeFolder(real(path));
    let at = '';
    for (const part of path.split('/').filter(Boolean)) {
      at += `/${part}`;
      if (!existsSync(real(at))) makeFolder(real(at));
    }
    return undefined;
  }),
  remove: path => attempt('remove', path, () => (lstatSync(real(path)).isDirectory() ? rmdirSync(real(path)) : unlinkSync(real(path)))),
  removeTree: path => attempt('removeTree', path, () => removeTree(real(path))),
  rename: (from, to) => attempt('rename', `${from} -> ${to}`, () => renameSync(real(from), real(to))),
  chmod: (path, mode) => attempt('chmod', path, () => chmodSync(real(path), mode)),
  diskUsage: () => ({total: 1e12, free: 5e11}),
  mounts: () => [],
};

const task = work => {
  const done = Promise.resolve().then(work);
  done.catch(() => null);
  return {done, cancel() {}, subscribe: () => () => {}};
};

// A download: the bytes globalThis.__gvDownloads(url) gives (null: HTTP 404), written as network.cpp writes them,
// to <destination>.part, then renamed in, with its 0600 receipt beside it.
export const Downloads = {
  enqueue: ({url, destination}) => task(() => {
    const bytes = globalThis.__gvDownloads?.(url);
    if (!bytes) throw new Error(`Downloads.enqueue ${destination}: HTTP 404`);
    const path = real(destination);
    if (existsSync(path)) throw new Error(`Downloads.enqueue ${destination}: destination already exists`);
    const fd = attempt('download', destination, () => {
      if (OLD) return openSync(`${path}.part`, 'wx+', 0o600);
      const made = openSync(`${path}.part`, 'wx+', 0o666);
      quietly(() => chmodSync(`${path}.part`, 0o666));
      return made;
    });
    writeSync(fd, bytes);
    closeSync(fd);
    attempt('download', destination, () => renameSync(`${path}.part`, path));
    const receipt = openSync(`${path}.complete`, 'w', 0o600);
    closeSync(receipt);
    return {path: destination};
  }),
};

// An extraction as archives.cpp makes it: into a folder that isn't there yet, every folder 0777 and file 0666
// chmod'ed, and its 0600 receipt. The zip is read with unzip into a folder outside the console.
export const Archives = {
  extract: ({sources, destination}) => task(() => {
    const stage = mkdtempSync(join(tmpdir(), 'gv-unzip-'));
    try {
      execFileSync('/usr/bin/unzip', ['-qq', real(sources[0]), '-d', stage]);
      const target = real(destination);
      if (existsSync(target)) throw new Error(`Archives.extract ${destination}: destination already exists`);
      const lay = (from, to) => {
        mkdirSync(to, {mode: 0o777});
        chmodSync(to, 0o777);
        for (const name of readdirSync(from)) {
          const source = join(from, name), placed = join(to, name);
          if (statSync(source).isDirectory()) lay(source, placed);
          else {
            const fd = openSync(placed, 'wx', 0o666);
            writeSync(fd, readFileSync(source));
            closeSync(fd);
            chmodSync(placed, 0o666);
          }
        }
      };
      attempt('extract', destination, () => lay(stage, target));
      closeSync(openSync(join(target, '.ps5-react-extraction'), 'wx', 0o600));
      return {destination};
    } finally {
      rmSync(stage, {recursive: true, force: true});
    }
  }),
};

// ShadowMount's API (tiles.js registration) and nothing else on the network.
const smp = {games: []};
export const Http = {
  request: async (url, {body} = {}) => {
    const route = String(url).replace(/^https?:\/\/[^/]+/, '');
    const answer = value => ({ok: true, status: 200, json: async () => value, text: async () => JSON.stringify(value)});
    if (route === '/api/v1/games') return answer({status: 0, games: smp.games});
    if (route === '/api/v1/manual/add') {
      const path = JSON.parse(body || '{}').path;
      smp.games.push({title_id: path.split('/').pop(), path, source_type: 'folder', managed: true, installed: true,
        mounted: true, source_available: true});
      return answer({status: 0});
    }
    if (route.startsWith('/api/v1/')) return answer({status: 0});
    return {ok: false, status: 404, json: async () => ({}), text: async () => ''};   // nothing else is online here
  },
};

export const Platform = {OS: 'ps5', select: spec => (spec.ps5 !== undefined ? spec.ps5 : spec.default)};

// What the screens use: nothing here draws.
const none = new Proxy(() => null, {get: () => none, apply: () => null});
export const Animated = none, BackHandler = none, Circle = none, Controller = none, DeviceInfo = none, Easing = none,
  FocusScope = none, Image = none, Linking = none, Path = none, Power = none, ScrollView = none, Svg = none, Text = none,
  View = none, VirtualList = none, motion = none, transitions = none, useAnimatedValue = none, useFocus = none;
