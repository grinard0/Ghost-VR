// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Node's module hooks for tests/fw1423: Ghost VR's modules as they are, PS5 React's platform (@ps5-react/core) the
// test's own (core.mjs), and JSON and pictures as the app's bundler gives them.
import {readFileSync} from 'node:fs';
import {fileURLToPath} from 'node:url';

const CORE = new URL('./core.mjs', import.meta.url).href;

export async function resolve(specifier, context, next) {
  if (specifier === '@ps5-react/core') return {url: CORE, shortCircuit: true};
  return next(specifier, context);
}

export async function load(url, context, next) {
  if (url.startsWith('file:') && url.endsWith('.json')) {
    return {format: 'module', shortCircuit: true, source: `export default ${readFileSync(fileURLToPath(url), 'utf8')};`};
  }
  if (url.startsWith('file:') && /\.(png|jpe?g|svg|ttf|otf|webp|gif|ico)$/i.test(url)) {
    return {format: 'module', shortCircuit: true, source: `export default ${JSON.stringify(fileURLToPath(url))};`};
  }
  return next(url, context);
}
