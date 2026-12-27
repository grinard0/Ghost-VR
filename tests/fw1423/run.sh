#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# A 14.23 console's owners on the Mac (owners.c, test_owners.mjs): builds the owner model, the Mac gv-tool of this
# tree and of the build the console refused on 12-24 (GV_BEFORE, default 7ddfa6b), stand-in downloads, and runs it.
# GV_KIT: a built kit (app/ghost-vr/data/kit: shell.zip, runtime-fix.zip, uevr-loader.zip...).
#   tests/fw1423/run.sh
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
kit=${GV_KIT:-$repo/app/ghost-vr/data/kit}
[[ -f $kit/shell.zip ]] || { echo "fw1423: no built kit at $kit (engine/build_kit.sh, or GV_KIT)"; exit 2; }
work=$(cd "$(mktemp -d "${TMPDIR:-/tmp}/gv-fw1423.XXXXXX")" && pwd -P)   # no /var -> /private/var link: owners.c compares paths
before=${GV_BEFORE:-7ddfa6b}
trap 'git -C "$repo" worktree remove --force "$work/before" 2>/dev/null || true; rm -rf "$work"' EXIT

clang -O1 -Wall -Werror -dynamiclib -o "$work/owners.dylib" "$here/owners.c"
(cd "$repo/engine" && GV_TOOL_OUT="$work/gv-tool" ./build_tool.sh mac >/dev/null)
git -C "$repo" worktree add --quiet --detach "$work/before" "$before"
(cd "$work/before/engine" && GV_TOOL_OUT="$work/gv-tool-before" ./build_tool.sh mac >/dev/null)

# the downloads: a cover picture, and the PC runtime's two parts (a few of Wine's files, as its zips lay them out)
sips -s format jpeg "$kit/logo-psvr2.png" --out "$work/cover.jpg" >/dev/null
parts=$work/parts
mkdir -p "$parts/1/win/wine/lib/wine/x86_64-unix" "$parts/1/win/wine/lib/wine/x86_64-windows" "$parts/2/win/share/wine"
printf 'ELF wine64' > "$parts/1/win/wine64"
printf 'ELF ntdll' > "$parts/1/win/wine/lib/wine/x86_64-unix/ntdll.prx"
printf 'MZ kernel32' > "$parts/1/win/wine/lib/wine/x86_64-windows/kernel32.dll"
printf '[Version]' > "$parts/2/win/share/wine/wine.inf"
(cd "$parts/1" && zip -qr "$work/runtime-1.zip" win)
(cd "$parts/2" && zip -qr "$work/runtime-2.zip" win)

GV_FW1423_WORK=$work GV_KIT=$kit /opt/homebrew/bin/node "$here/test_owners.mjs"
