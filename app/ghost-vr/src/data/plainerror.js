// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What went wrong with a download, in words for the player. The engine's own line goes to the log (data/jobs.js).

const SAID = [
  [/no space|ENOSPC|disk full/i, 'The drive is full'],
  [/storage disconnected/i, 'The drive was unplugged'],
  [/not enough memory/i, 'Ghost VR is short of memory. Close it and open it again, then try once more'],
  [/needs more memory to extract/i, 'Ghost VR can’t unpack this archive. Unpack it on a computer, then add the folder'],
  [/permission denied|EPERM|EACCES|read-only/i, 'The console didn’t let Ghost VR write there. Check this PS5 on Home says why'],
  [/returned a web page/i, 'The link opens a web page, not a file'],
  [/HTTP (401|403)\b/, 'The server refused the link. It may have run out'],
  [/HTTP (404|410)\b/, 'The file isn’t there any more'],
  [/HTTP 429\b/, 'The server is busy. Wait a few minutes'],
  [/HTTP 5\d\d\b/, 'The server has a problem right now'],
  [/timed? ?out/i, 'The server took too long to answer'],
  [/could ?n.t resolve|resolve host/i, 'The server wasn’t found. Check the console’s internet'],
  [/HTTP 0\b|could ?n.t connect|connection (refused|reset)|recv failure|transfer closed|partial file\b.*server|could not re-read/i, 'The server didn’t answer'],
  [/SSL|certificate/i, 'The server’s certificate wasn’t accepted'],
  [/file changed since|expectedBytes|range (?:response|mismatch)/i, 'The file on the server changed. Clear this and add it again'],
  [/SHA-(1|256) (mismatch|verification)|read\/hash/i, 'The file came in damaged'],
  [/checkpoint|completion receipt|partial file|completed (file|destination|directory|filename)|destination already exists/i, 'What was saved so far can’t be used. Clear this and add it again'],
];

/** A sentence without its full stop. One the app wrote itself comes back as it is. */
export function plainError(message) {
  const raw = String(message || '');
  const engine = /^(Downloads|Http|Archives|FileSystem|fs)\.\w+[ :]|\(HTTP \d|curl|errno|E[A-Z]{4,}\b/.test(raw);
  if (engine) for (const [pattern, words] of SAID) if (pattern.test(raw)) return words;
  return engine ? 'It stopped before it was done' : raw.replace(/\.$/, '');
}
