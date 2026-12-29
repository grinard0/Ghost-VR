#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# Serious Engine's AMD GPU Services under the Mac's Wine: run.sh <out dir>. test_ags.exe asks agsInit as the game does, beside
# AMD's own AGS 5.0.6 (the size of the games' copy, 107520 bytes; downloaded once from AMD's AGS_SDK and held to its sha256),
# first as the console starts it (the game's copy, no AMD Windows driver: atiadlxx.dll missing, error 4), then with the
# override Ghost VR gives Serious Engine tiles (amd_ags_x64=b,n, app/ghost-vr/src/data/entry.js SERIOUS_AGS): the kit's
# built-in AGS (prospero-win patch 1042) answers. GVR_KIT_RUNTIME: an unpacked playden kit runtime with that built-in.
set -uo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
out=$1
wine=${WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine/bin/wine}
kit=${GVR_KIT_RUNTIME:-$HOME/Developer/NuvioPS5/pcvr/dl/playden-kit-0.48-runtime}
ags_url=https://github.com/GPUOpen-LibrariesAndSDKs/AGS_SDK/raw/v5.0.6/ags_lib/lib/amd_ags_x64.dll
ags_sha=2b4059afffa60078014fe490eb0700716689b55ab3a334435c69af4292b985c1
cache=${GVR_AGS_CACHE:-$HOME/.cache/ghostvr/ags-5.0.6}
if [ ! -x "$wine" ] || ! command -v x86_64-w64-mingw32-gcc > /dev/null; then echo "ags: skipped (no Wine or mingw)"; exit 0; fi
if [ ! -f "$kit/lib/wine/x86_64-windows/amd_ags_x64.dll" ]; then echo "ags: skipped (no kit runtime with the built-in at $kit)"; exit 0; fi
mkdir -p "$out/game" "$cache"
if [ ! -f "$cache/amd_ags_x64.dll" ]; then curl -sfL -m 60 "$ags_url" -o "$cache/amd_ags_x64.dll.part" && mv "$cache/amd_ags_x64.dll.part" "$cache/amd_ags_x64.dll"; fi
if [ ! -f "$cache/amd_ags_x64.dll" ]; then echo "ags: skipped (AMD's AGS 5.0.6 not downloaded)"; exit 0; fi
[ "$(shasum -a 256 "$cache/amd_ags_x64.dll" | cut -d' ' -f1)" = "$ags_sha" ] || { echo "ags: FAILED (AMD's AGS 5.0.6 is not the pinned file)"; exit 1; }
x86_64-w64-mingw32-gcc -O1 -o "$out/game/test_ags.exe" "$here/test_ags.c" || { echo "ags: build FAILED"; exit 1; }
cp "$cache/amd_ags_x64.dll" "$out/game/amd_ags_x64.dll"
export WINEPREFIX=${GVR_AGS_PREFIX:-$HOME/.local/opt/wine-11.0_1/prefix-ags}
[ -d "$WINEPREFIX" ] || WINEDEBUG=-all "$wine" wineboot -u > /dev/null 2>&1
status=0
# one <name> <kit's built-ins on the path: 1/0> <overrides> <what the line must hold> <what the load trace must hold>
one() {
    local name=$1 path=$2 over=$3 want=$4 loaded=$5
    ( cd "$out/game" && if [ "$path" = 1 ]; then export WINEDLLPATH="$kit/lib/wine"; fi
      WINEDLLOVERRIDES="winemenubuilder.exe=d${over:+;$over}" WINEDEBUG=+loaddll,warn+module "$wine" test_ags.exe > "../$name.log" 2> "../$name.err" )
    local line; line=$(grep -m1 '^agsInit=' "$out/$name.log")
    if [[ "$line" == *"$want"* ]] && grep -q -- "$loaded" "$out/$name.err"; then echo "ags $name: ok ($line)"
    else echo "ags $name: FAILED (want '$want' and '$loaded' in the trace)"; echo "  ${line:-no agsInit line}"; grep -i 'amd_ags\|atiadl' "$out/$name.err" | head -4; status=1; fi
}
# the console up to now: the game's own copy loaded (+loaddll ': native', 767), found no AMD driver and returned 4. On the Mac the
# built-in is left off Wine's path for this: Wine 11.0 takes a built-in it finds over a game's copy unless told otherwise.
one own 0 '' 'agsInit=4 ' 'atiadlxx.dll'
# Serious Engine tiles from now on: asked for by name, the kit's built-in, a recent driver's answer
one builtin 1 'amd_ags_x64=b,n' 'agsInit=0 version=5.0.' 'amd_ags_x64.dll.*builtin'
grep -q 'radeon=99\.' "$out/builtin.log" || { echo "ags builtin: FAILED (no 99.x Radeon Software version)"; status=1; }
[ $status = 0 ] && echo "ags: all ok"
exit $status
