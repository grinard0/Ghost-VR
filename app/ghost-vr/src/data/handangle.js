// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Hand angle per PC and Quest game, set by the player on the game's page. PS5XR turns the Sense controller's pose into the
// grip pose a PC game asks for by 32 degrees about the controller's own x (xr_session.c grip_pitch, measured in
// Half-Life: Alyx; aim_pitch does it for the pose a game points with, which lies 60 degrees below that one since
// 1.4.5, as on a Touch controller: before, both were one pose and the laser 60 degrees too high), and a game whose hands or laser sit at another angle had no way to change
// it: Ancient Dungeon's laser points too high (/gvr 453, 503), and neither log has an angle to measure from. Like the
// PS4 games' Move hand angle (titlesettings.js HAND_ANGLE, Creed 477), the player sets it: the tile's [env] gets
// PW_PS5XR_GRIP_PITCH and PW_PS5XR_AIM_PITCH (PS5XR reads PW_PS5XR_<KEY> before ps5xr.ini), read at every start.
// Quest games too: Venture is an OpenXR app of PS5XR's like a PC game, and a Quest tile's [env] reaches PS5XR the same way
// (719: its PW_PS5XR_REFRESH in the start's debug_env); a Quest player asked for it (w28: "quest games sometimes need
// the adjustment too"). Hand turn is the side angle (PW_PS5XR_HAND_YAW, xr_session.c hand_yaw): both hands turned
// left or right about their own up, where Hand angle went only up or down (VR Worlds w29: "a bit to the left";
// titlesettings.js HAND_TURN is the PS4 games').
import {FileSystem} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {envWith} from './remote.js';

const GAMES = `${DATA_DIR}/games`;
const GRIP = 'PW_PS5XR_GRIP_PITCH=';
const AIM = 'PW_PS5XR_AIM_PITCH=';
const YAW = 'PW_PS5XR_HAND_YAW=';
/** PS5XR's own angle (xr_session.c cfg_float("grip_pitch"/"aim_pitch", 32)). */
export const BASE_PITCH = 32;
/** Degrees on top of PS5XR's own: positive turns the hands and the laser up. null = PS5XR's as it is. */
export const HAND_OFFSETS = [null, -4, -8, -12, -16, 4, 8, 12];
/** Degrees both hands turn about their own up: positive left (PS5XR's hand_yaw, 0 unless set). null = as it is. */
export const HAND_TURNS = [null, 4, 8, 12, 16, -4, -8, -12, -16];

const entryOf = title => `${GAMES}/${title}/entry.ini`;
const textOf = path => { try { return FileSystem.exists(path) ? FileSystem.readFile(path) : ''; } catch { return ''; } };

/** The offset an entry.ini sets (from its aim line), or null. */
export function handOffsetIn(text) {
  const line = String(text || '').split('\n').map(l => l.trim()).find(l => l.startsWith(AIM));
  const pitch = line ? Number(line.slice(AIM.length)) : NaN;
  return Number.isFinite(pitch) && pitch !== BASE_PITCH ? pitch - BASE_PITCH : null;
}

export const handOffset = title => (title ? handOffsetIn(textOf(entryOf(title))) : null);

/** entry.ini text with this offset on both poses (null: no lines). */
export function withHandOffset(text, offset) {
  const rest = String(text || '').split('\n').filter(l => !l.trim().startsWith(GRIP) && !l.trim().startsWith(AIM)).join('\n');
  if (offset === null || offset === undefined) return rest;
  return envWith(envWith(rest, `${AIM}${BASE_PITCH + offset}`, true), `${GRIP}${BASE_PITCH + offset}`, true);
}

/** The angle `by` steps along from the tile's current one (-1: back), written for its next start. Returns the new offset. */
export function nextHandOffset(title, by = 1) {
  const path = entryOf(title);
  const text = textOf(path);
  if (!text) throw new Error('This game’s tile has no start file yet. Press Reinstall VR first.');
  const now = handOffsetIn(text);
  const next = HAND_OFFSETS[(HAND_OFFSETS.indexOf(now) + by + HAND_OFFSETS.length) % HAND_OFFSETS.length];
  FileSystem.writeFile(path, withHandOffset(text, next), {sync: true});
  note(`hand angle: ${title} ${next === null ? 'as Ghost VR has it' : `${next} degrees`}`);
  return next;
}

/** The game page's words for an offset. */
export const handOffsetWords = offset => (offset === null ? 'as it is' : `${Math.abs(offset)}° ${offset > 0 ? 'up' : 'down'}`);

/** The turn an entry.ini sets, or null. */
export function handTurnIn(text) {
  const line = String(text || '').split('\n').map(l => l.trim()).find(l => l.startsWith(YAW));
  const yaw = line ? Number(line.slice(YAW.length)) : NaN;
  return Number.isFinite(yaw) && yaw !== 0 ? yaw : null;
}

export const handTurn = title => (title ? handTurnIn(textOf(entryOf(title))) : null);

/** entry.ini text with this turn (null: no line). */
export function withHandTurn(text, turn) {
  const rest = String(text || '').split('\n').filter(l => !l.trim().startsWith(YAW)).join('\n');
  return turn === null || turn === undefined ? rest : envWith(rest, `${YAW}${turn}`, true);
}

/** The turn `by` steps along from the tile's current one (-1: back), written for its next start. Returns the new turn. */
export function nextHandTurn(title, by = 1) {
  const path = entryOf(title);
  const text = textOf(path);
  if (!text) throw new Error('This game’s tile has no start file yet. Press Reinstall VR first.');
  const now = handTurnIn(text);
  const next = HAND_TURNS[(HAND_TURNS.indexOf(now) + by + HAND_TURNS.length) % HAND_TURNS.length];
  FileSystem.writeFile(path, withHandTurn(text, next), {sync: true});
  note(`hand turn: ${title} ${next === null ? 'as Ghost VR has it' : `${next} degrees left`}`);
  return next;
}

/** The game page's words for a turn. */
export const handTurnWords = turn => (turn === null ? 'as it is' : `${Math.abs(turn)}° ${turn > 0 ? 'left' : 'right'}`);
