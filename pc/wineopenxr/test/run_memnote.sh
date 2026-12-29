#!/usr/bin/env bash
# What holds a game process's own memory (test/memnote_test.c over pe/memnote.h, HL:A 744), under Wine, 64- and 32-bit.
#   GVR_WINE, WINEPREFIX  as tests/oc/run.sh
#   WOX_OLD=<commit>      builds the test over that commit's pe/ instead (to see it fail before the change)
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
root=$(cd -- "$here/../.." && pwd)
wine_root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}
out=${MEMNOTE_TEST_OUT:-${TMPDIR:-/tmp}/gvr-memnote-test}
mkdir -p "$out"
pe=$here/pe
if [ -n "${WOX_OLD:-}" ]; then
    rm -rf "$out/old" && mkdir -p "$out/old"
    for f in $(git -C "$root" ls-tree --name-only "$WOX_OLD" pc/wineopenxr/pe/); do
        git -C "$root" show "$WOX_OLD:$f" >"$out/old/$(basename "$f")"
    done
    pe=$out/old
fi
for arch in x86_64:x64 i686:x32; do
    dir=$out/${arch#*:}
    mkdir -p "$dir"
    "${arch%:*}-w64-mingw32-gcc" -O1 -Wall -Wno-unused-function -std=gnu11 -I"$pe" -o "$dir/memnote_test.exe" \
        "$here/test/memnote_test.c" -static-libgcc
    (cd "$dir" && WINEDEBUG=-all timeout 120 "$wine_root/bin/wine" memnote_test.exe 2>/dev/null | tr -d '\r')
done
