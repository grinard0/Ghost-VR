// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A line of text being typed: the text, where the caret is, whether the next letter is a capital, and what each key does
// to them. Letters count as people see them, so an emoji or an accent goes in one press.
const split = text => [...String(text || '')];

export const editor = (value = '', shift = false) => ({chars: split(value), at: split(value).length, shift});
export const textOf = state => state.chars.join('');
export const before = state => state.chars.slice(0, state.at).join('');
export const after = state => state.chars.slice(state.at).join('');

/** @param {{chars: string[], at: number, shift: boolean}} state */
export function edit(state, {type, text, by}) {
  const {chars, at, shift} = state;
  if (type === 'insert') {
    const add = split(shift && split(text).length === 1 ? text.toUpperCase() : text);
    return {chars: [...chars.slice(0, at), ...add, ...chars.slice(at)], at: at + add.length, shift: false};
  }
  if (type === 'delete') return at ? {...state, chars: [...chars.slice(0, at - 1), ...chars.slice(at)], at: at - 1} : state;
  if (type === 'move') {
    const to = Math.max(0, Math.min(chars.length, at + by));
    return to === at ? state : {...state, at: to};
  }
  if (type === 'clear') return chars.length ? {...state, chars: [], at: 0} : state;
  if (type === 'shift') return {...state, shift: !shift};
  if (type === 'set') return {chars: split(text), at: split(text).length, shift: false};
  return state;
}

export const LAYOUTS = {
  abc: ['abcdefghij', 'klmnopqrst', 'uvwxyz-.\'&', '1234567890'],
  qwerty: ['qwertyuiop', 'asdfghjkl\'', 'zxcvbnm-.&', '1234567890'],
  symbols: ['!@#$%^&*()', '-_=+[]{};:', '/\\?<>|~`"\'', '1234567890'],
};
