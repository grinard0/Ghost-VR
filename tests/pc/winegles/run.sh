#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# OpenGL ES 3.2 from the kits' Mesa (engine/gv_gles32.h, gv-tool gles32; Silent Hill 3 Quest VR /gvr 738): each kit's
# libgallium_wgl.dll, 64- and 32-bit, as it is and patched by gv-tool, asked for ES contexts under the Mac's Wine 11 by
# gles.c. As it is, ES 3.2 is refused by Mesa's version table (0x2095, ERROR_INVALID_VERSION_ARB: SDL2's "Could not
# create GL context: " with nothing after it) while ES 3.1 goes by. Patched, ES 3.2 goes by as 3.1 does, and one byte
# of the file changed. Zink itself doesn't start on the Mac (MoltenVK has no robustness2 nullDescriptor), so whether a
# driver offers ES 3.2 is the console's to show; here it is the gate.
#   run.sh [work folder]
set -u
cd "$(dirname "$0")/../../.."
wine=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}/bin/wine
export WINEPREFIX=${GVR_WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix} WINEDEBUG=-all WINEDLLOVERRIDES=opengl32=n
out=${1:-$(mktemp -d)}; mkdir -p "$out"; out=$(cd "$out" && pwd); fail=0
kits=$(ls -d pc/dl/playden-kit-*-runtime/title/win/mesa-zink 2>/dev/null)
if [ ! -x "$wine" ] || [ -z "$kits" ] || ! command -v x86_64-w64-mingw32-gcc >/dev/null || ! command -v i686-w64-mingw32-gcc >/dev/null; then
    echo "winegles: skipped (needs Wine, both MinGW-w64 and a kit's runtime with Mesa in pc/dl)"; exit 0
fi
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; fail=1; fi; }
x86_64-w64-mingw32-gcc -O1 -Wall -Werror -static -o "$out/gles64.exe" tests/pc/winegles/gles.c &&
    i686-w64-mingw32-gcc -O1 -Wall -Werror -static -o "$out/gles32.exe" tests/pc/winegles/gles.c || { echo "FAIL gles.c builds"; exit 2; }
if [ -n "${GV_TOOL:-}" ]; then cp "$GV_TOOL" "$out/gv-tool"; else GV_TOOL_OUT="$out/gv-tool" engine/build_tool.sh mac >/dev/null 2>&1 || { echo "FAIL gv-tool builds"; exit 1; }; fi
tool() { printf 'GVT1\ngles32\npath=%s\n\n' "$1" | "$out/gv-tool"; }
sdl() { "$wine" "$out/gles64.exe" sdl "Z:${1//\//\\}" 2>/dev/null | tr -d '\r' | grep '^RESULT' | grep -v '^RESULT first'; }
# the bytes that differ between two files: "<count> <offset>:<from>-><to>"
differ() { python3 -I -c 'import sys; a, b = (open(p, "rb").read() for p in sys.argv[1:]); d = [i for i in range(min(len(a), len(b))) if a[i] != b[i]]; print(len(d) + abs(len(a) - len(b)), *(f"{i:x}:{a[i]:02x}->{b[i]:02x}" for i in d[:4]))' "$1" "$2"; }

# every copy of one width is probed in one Wine process (a Wine start is ~25 s): probe<bits>/<n>.dll, names<bits> says whose
for bits in 32 64; do mkdir -p "$out/probe$bits"; : > "$out/names$bits"; done
for mesa in $kits; do
    kit=${mesa#pc/dl/playden-kit-}; kit=${kit%%-runtime*}
    for arch in x86_64-windows i386-windows; do
        bits=64; [ $arch = i386-windows ] && bits=32
        name="kit $kit $bits-bit"
        dir=$out/$kit-$bits; rm -rf "$dir"; mkdir -p "$dir/kit" "$dir/ours"
        cp "$mesa/$arch/"*.dll "$dir/kit/" && cp "$mesa/$arch/"*.dll "$dir/ours/" || { echo "FAIL $name: copy"; fail=1; continue; }
        tool "$dir/ours/libgallium_wgl.dll" > "$dir/patch.txt"
        grep -q '"patched":true' "$dir/patch.txt"; ok $? "$name: gv-tool gles32 patches libgallium_wgl.dll"
        read -r count change _ <<< "$(differ "$dir/kit/libgallium_wgl.dll" "$dir/ours/libgallium_wgl.dll")"
        [ "$count" = 1 ] && [ "${change#*:}" = "02->03" ]; ok $? "$name: one byte, the ES 3 table's minor version 2 -> 3 ($change)"
        sum=$(cksum < "$dir/ours/libgallium_wgl.dll"); tool "$dir/ours/libgallium_wgl.dll" | grep -q '"code":1,' &&
            [ "$(cksum < "$dir/ours/libgallium_wgl.dll")" = "$sum" ] && [ ! -e "$dir/ours/libgallium_wgl.dll.ghostvr-new" ]
        ok $? "$name: a second time it is left, nothing beside it"
        sum=$(cksum < "$dir/ours/opengl32.dll"); tool "$dir/ours/opengl32.dll" | grep -q '"patched":false,"code":4,' &&
            [ "$(cksum < "$dir/ours/opengl32.dll")" = "$sum" ]; ok $? "$name: opengl32.dll, without the check, is left as it is"
        for which in kit ours; do
            n=$(wc -l < "$out/names$bits" | tr -d ' ')
            cp "$dir/$which/libgallium_wgl.dll" "$out/probe$bits/$n.dll"; echo "$name $which" >> "$out/names$bits"
        done
    done
done
for bits in 32 64; do
    paths=(); n=0
    while read -r _; do paths+=("Z:${out//\//\\}\\probe$bits\\$n.dll"); n=$((n + 1)); done < "$out/names$bits"
    [ $n -gt 0 ] || continue
    "$wine" "$out/gles$bits.exe" probe "${paths[@]}" 2>/dev/null | tr -d '\r' | grep '^RESULT probe' > "$out/probe$bits.txt"
    n=0
    while read -r kit_name; do
        got=$(sed -n "s/^RESULT probe $n //p" "$out/probe$bits.txt" | tr '\n' ' ')
        if [ "${kit_name##* }" = kit ]; then
            [ "$got" = "es3.2 made=0 error=2095 es3.1 made=0 error=57 " ]
            ok $? "${kit_name% *} as it is: ES 3.2 refused by the version table (2095), ES 3.1 by it ($got)"
        else
            [ "$got" = "es3.2 made=0 error=57 es3.1 made=0 error=57 " ]
            ok $? "${kit_name% *} patched: ES 3.2 by the version table as ES 3.1 is ($got)"
        fi
        n=$((n + 1))
    done < "$out/names$bits"
done
# SDL2's own steps, 64-bit, the newest kit: as it is ES 3.2 ends at the table, patched it goes as far as ES 3.1
newest=$(ls -d "$out"/*-64 | sort -V | tail -1)
sdl_kit=$(sdl "$newest/kit"); sdl_ours=$(sdl "$newest/ours")
echo "$sdl_kit" | grep -q '^RESULT es3.2 made=0 error=2095 '; ok $? "SDL2's steps, as it is: ES 3.2 ends with 2095 (Silent Hill 3 Quest VR 738)"
[ "$(echo "$sdl_ours" | sed -n 1p | sed 's/es3.2/es3.x/')" = "$(echo "$sdl_ours" | sed -n 2p | sed 's/es3.1/es3.x/')" ] &&
    ! echo "$sdl_ours" | grep -q 'error=2095'; ok $? "SDL2's steps, patched: ES 3.2 gets what ES 3.1 gets ($(echo "$sdl_ours" | sed -n 1p))"
"$(dirname "$wine")/wineserver" -k 2>/dev/null
[ -n "${1:-}" ] || rm -rf "$out"
[ $fail = 0 ] && echo "winegles: all passed" || echo "winegles: FAILED"
exit $fail
