// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Ghost VR's own modules, unchanged, in node: PS5 React's platform is a console in memory (its files, the pad and what
// the network answers), JSON and pictures come as the app's bundler gives them. Import it before any app module.
import {registerHooks} from 'node:module';
import {readFileSync} from 'node:fs';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {dirname, join} from 'node:path';

const SRC = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src');
const failed = (call, path) => { throw new Error(`fs.${call} ${path}: No such file or directory`); };

/** The console: files by path, `answer(url, options)` for the network ({status, body} or null for none), the pad's buttons. */
export const ps5 = {files: new Map(), answer: () => null, asked: [], buttons: [], notes: () => ps5.files.get('/data/ghostvr/app.log') || ''};

const inside = path => [...ps5.files.keys()].filter(one => one.startsWith(`${path}/`));
globalThis.__ps5core = {
  FileSystem: {
    dataDir: '/download0', appDir: '/app0', tempDir: '/temp0',
    readFile: path => (ps5.files.has(path) ? ps5.files.get(path) : failed('readFile', path)),
    writeFile: (path, text) => { ps5.files.set(path, String(text)); },
    appendFile: (path, text) => { ps5.files.set(path, (ps5.files.get(path) || '') + text); },
    exists: path => ps5.files.has(path) || inside(path).length > 0,
    stat: path => (ps5.files.has(path) ? {name: path.split('/').pop(), size: ps5.files.get(path).length, isFile: true, isDirectory: false}
      : inside(path).length ? {name: path.split('/').pop(), size: 0, isFile: false, isDirectory: true} : null),
    readDir: path => [...new Set(inside(path).map(one => one.slice(path.length + 1).split('/')[0]))].map(name => globalThis.__ps5core.FileSystem.stat(`${path}/${name}`)),
    mkdir() {}, chmod() {},
    rename: (from, to) => { ps5.files.set(to, ps5.files.get(from) ?? failed('rename', from)); ps5.files.delete(from); },
    remove: path => { if (!ps5.files.delete(path)) failed('remove', path); },
    removeTree: path => inside(path).forEach(one => ps5.files.delete(one)),
    diskUsage: () => ({total: 1e12, free: 5e11}), mounts: () => [],
  },
  Http: {request: async (url, options = {}) => {
    ps5.asked.push(url);
    const found = await ps5.answer(url, options);
    if (!found) throw new Error('Http.request: Could not resolve host');
    const {status = 200, body = ''} = found, text = typeof body === 'string' ? body : JSON.stringify(body);
    return {ok: status >= 200 && status < 300, status, text: async () => text, json: async () => JSON.parse(text)};
  }},
  Platform: {OS: 'ps5', select: spec => ('ps5' in spec ? spec.ps5 : spec.default)},
  Controller: {getState: () => ({buttons: ps5.buttons})},
};
const none = new Proxy(() => null, {get: (_, key) => (key === 'then' ? undefined : none), apply: () => null});
const NAMES = ['Animated', 'Archives', 'AudioPlayer', 'BackHandler', 'Circle', 'DeviceInfo', 'Downloads', 'Easing', 'FocusScope', 'Image', 'Linking', 'Music',
  'Path', 'Power', 'ScrollView', 'Sound', 'Svg', 'Text', 'View', 'VirtualList', 'motion', 'transitions', 'useAnimatedValue', 'useFocus'];
for (const name of NAMES) globalThis.__ps5core[name] ??= none;
const CORE = `data:text/javascript,${encodeURIComponent(Object.keys(globalThis.__ps5core).map(name => `export const ${name} = globalThis.__ps5core.${name};`).join('\n'))}`;

registerHooks({
  resolve: (specifier, context, next) => (specifier === '@ps5-react/core' ? {url: CORE, shortCircuit: true} : next(specifier, context)),
  load(url, context, next) {
    if (!url.startsWith('file:')) return next(url, context);
    const path = fileURLToPath(url);
    if (path.endsWith('.json')) return {format: 'module', shortCircuit: true, source: `export default ${readFileSync(path, 'utf8')};`};
    if (/\.(png|jpe?g|svg|ttf|otf|webp|gif|ico|wav|ogg)$/i.test(path)) return {format: 'module', shortCircuit: true, source: `export default ${JSON.stringify(path)};`};
    return next(url, context);
  },
});

/** One of the app's modules by its path under app/ghost-vr/src. */
export const app = path => import(pathToFileURL(join(SRC, path)).href);
export const appFile = path => readFileSync(join(SRC, path), 'utf8');
