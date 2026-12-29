#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's unpack7z (engine/gv_unpack7z.c): a 7z the app's own unpacker refuses for memory, unpacked in gv-tool's
# process as it is read. Report 769: OptiScaler's release is LZMA2 with a 64 MiB dictionary and BCJ2, and PS5 React
# refused it five times ("This archive needs more memory to extract than the console app can use.").
# Every layout 7zDec.c accepts that this Mac's 7z can make comes out byte for byte as 7z's own, with buffers of a few
# bytes too (GV_UNPACK7Z_SMALL) so every edge between pulls is crossed; damaged, cut, locked, unknown and escaping
# archives fail with a reason and leave no file. With PS5 React's checkout here, its own preflight shows the app
# refusing the ultra archive first. GV_OPTISCALER_7Z=<the release's .7z> also unpacks the real one and measures it.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-unpack7z.XXXXXX")
trap 'rm -rf "$work"' EXIT
GV_TOOL_OUT="$work/gv-tool" "$repo/engine/build_tool.sh" mac >/dev/null
command -v 7z >/dev/null || { echo "FAIL 7z is needed (brew install p7zip)"; exit 1; }

check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; exit 1; fi; }
unpack() { printf 'GVT1\nunpack7z\nfrom=%s\nto=%s\n%s\n' "$1" "$2" "${3:-}" | "$work/gv-tool"; }
# Names compared as NFC: p7zip on the Mac writes them decomposed, gv-tool as the archive has them (the console's way)
sums() { python3 -c 'import hashlib, os, sys, unicodedata as u
for top, dirs, files in sorted(os.walk(sys.argv[1])):
    rel = os.path.relpath(top, sys.argv[1])
    print("dir", u.normalize("NFC", rel))
    for f in sorted(files): print(hashlib.sha256(open(os.path.join(top, f), "rb").read()).hexdigest(), u.normalize("NFC", os.path.join(rel, f)))' "$1" | sort; }
same() { [ "$(sums "$1")" = "$(sums "$2")" ]; }

# What goes in: x86-64 code (calls and jumps for BCJ/BCJ2), text, noise, empty files and folders, a non-ASCII name
src=$work/src
mkdir -p "$src/bin" "$src/deep/er/est" "$src/empty folder" "$src/Grüße"
for f in LzmaDec Lzma2Dec 7zArcIn Bcj2 Bra; do cc -arch x86_64 -O2 -w -c "$repo/engine/third_party/lzma/$f.c" -o "$src/bin/$f.o"; done
cc -arch x86_64 -O2 -w -c "$repo/engine/gv_unpack7z.c" -I "$repo/engine/third_party" -o "$src/bin/gv_unpack7z.o"
cat "$repo"/engine/third_party/lzma/*.c > "$src/deep/er/est/sources.txt"
head -c 300000 /dev/urandom > "$src/deep/noise.bin"
python3 -c 'import sys; sys.stdout.buffer.write(bytes((i * 7 + (i >> 9)) & 255 for i in range(200000)))' > "$src/deep/ramp.raw"
: > "$src/empty.txt"
printf 'hallo' > "$src/Grüße/datei.txt"

make() { local name=$1; shift; (cd "${from:-$src}" && 7z a -t7z "$work/$name.7z" . "$@" >/dev/null); }
bcj2=(-m0=BCJ2 -m1=LZMA2:d=26:fb=16:mf=hc4:mc=4 -m2=LZMA:d=20 -m3=LZMA:d=20 -mb0:1 -mb0s1:2 -mb0s2:3)
make bcj2 "${bcj2[@]}"
# 7-Zip shrinks a dictionary to what it packs, so the 64 MiB one OptiScaler has needs more than 64 MiB going in
mkdir "$work/big" && cp -R "$src/." "$work/big/"
python3 -c 'import sys; t = open(sys.argv[1], "rb").read(); n = 65 << 20
out = bytearray()
while len(out) < n: out += t + str(len(out)).encode() * 40
sys.stdout.buffer.write(out[:n])' "$src/deep/er/est/sources.txt" > "$work/big/big.txt"
from=$work/big make ultra "${bcj2[@]}"
make lzma2 -m0=LZMA2:d=24
make lzma -m0=LZMA:d=22
make copy -mx0
make files -ms=off -m0=LZMA2:d=20
make bcj -mf=BCJ -m0=LZMA:d=20
make delta -mf=Delta:4 -m0=LZMA2:d=20
for f in PPC IA64 ARM ARMT SPARC; do make "$f" -mf=$f -m0=LZMA2:d=20; done
make header -mhc=on -mhe=off -m0=LZMA2:d=20

if [ -d "${PS5_REACT:-$HOME/Developer/gc/ps5-react}/native/shared" ] && [ -f /opt/homebrew/opt/xz/include/lzma.h ]; then
    pr=${PS5_REACT:-$HOME/Developer/gc/ps5-react}/native/shared
    printf '#include "archive_preflight.hpp"\n#include <cstdio>\nint main(int c, char **v) { std::printf("%%s", archives::preflight({v[1]}).c_str()); }\n' > "$work/pre.cpp"
    c++ -std=c++17 -O1 -w -I "$pr" -I /opt/homebrew/opt/xz/include "$work/pre.cpp" "$pr/archive_preflight.cpp" \
        -L /opt/homebrew/opt/xz/lib -llzma -o "$work/preflight"
    check 'the app refuses the ultra archive (PS5 React preflight, as report 769 shows)' \
          '[ "$("$work/preflight" "$work/ultra.7z")" = "This archive needs more memory to extract than the console app can use." ]'
    check 'and takes an ordinary one' '[ -z "$("$work/preflight" "$work/lzma2.7z")" ]'
else
    echo "skip PS5 React's preflight (no checkout or no liblzma)"
fi

for name in ultra bcj2 lzma2 lzma copy files bcj delta PPC IA64 ARM ARMT SPARC header; do
    rm -rf "$work/ref" "$work/out"
    7z x -o"$work/ref" "$work/$name.7z" >/dev/null
    out=$(unpack "$work/$name.7z" "$work/out")
    check "$name: answers ok" '[[ $(tail -1 <<<"$out") == "ok {\"files\":"* ]]'
    check "$name: the same files and folders as 7z's own" 'same "$work/ref" "$work/out"'
    check "$name: no part files left" '[ -z "$(find "$work/out" -name "*.part")" ]'
    [ $name = ultra ] && continue   # 65 MiB a few bytes at a time takes minutes; bcj2 is the same layout
    rm -rf "$work/out"
    GV_UNPACK7Z_SMALL=1 unpack "$work/$name.7z" "$work/out" >/dev/null
    check "$name: the same with buffers of a few bytes" 'same "$work/ref" "$work/out"'
done
check 'files are 666 and folders 777' '[ -z "$(find "$work/out" -type f ! -perm 666)" ] && [ -z "$(find "$work/out" -type d ! -perm 777)" ]'

out=$(unpack "$work/ultra.7z" "$work/u2")
memory=$(sed -n 's/.*"memory":\([0-9]*\).*/\1/p' <<<"$out")
check "the ultra archive's answer says what it took ($((memory >> 20)) MiB): its 64 MiB ring, not the whole block" \
      '[ "$memory" -gt $((64 << 20)) ] && [ "$memory" -lt $((72 << 20)) ]'
check 'progress lines come with the total' '[[ $(head -1 <<<"$out") == "p "* ]]'

# What fails: a reason, and no file under its own name
rm -rf "$work/bad"
out=$(unpack "$work/lzma2.7z" "$work/bad" 'limit=1000' || true)
check 'over the size limit, nothing is written' '[ "$out" = "fail Archive exceeds the extraction size limit." ] && [ ! -e "$work/bad" ]'
head -c $(( $(stat -f %z "$work/files.7z") / 2 )) "$work/files.7z" > "$work/cut.7z"
check 'a cut archive fails' '[[ $(unpack "$work/cut.7z" "$work/bad" || true) == "fail This archive is "* ]]'
cp "$work/lzma.7z" "$work/flip.7z"
printf '\x55' | dd of="$work/flip.7z" bs=1 seek=4000 conv=notrunc 2>/dev/null
out=$(unpack "$work/flip.7z" "$work/flipped" || true)
check 'a damaged byte fails as damaged' '[[ $out == "fail This archive is damaged"* ]]'
check 'and leaves no part file' '[ -z "$(find "$work/flipped" -name "*.part" 2>/dev/null)" ]'
(cd "$src" && 7z a -t7z -pseven "$work/locked.7z" deep/ramp.raw >/dev/null)
check 'a password is said' '[[ $(unpack "$work/locked.7z" "$work/bad" || true) == "fail This archive has a password"* ]]'
(cd "$src" && 7z a -t7z -m0=PPMd "$work/ppmd.7z" deep/ramp.raw >/dev/null)
check 'a method it lacks is named' '[[ $(unpack "$work/ppmd.7z" "$work/bad" || true) == "fail This 7z is packed with PPMd"* ]]'
cp "$work/copy.7z" "$work/escape.7z"
7z rn "$work/escape.7z" empty.txt ../../escaped.txt >/dev/null
rm -rf "$work/bad"
check 'a name outside the folder fails before anything is written' \
      '[[ $(unpack "$work/escape.7z" "$work/bad" || true) == "fail This archive has a file that would land outside"* ]] && [ ! -e "$work/bad" ] && [ ! -e "$work/escaped.txt" ]'
check 'not a 7z' '[[ $(unpack "$src/deep/noise.bin" "$work/bad" || true) == "fail This file isn’t a 7z archive" ]]'

if [ -n "${GV_OPTISCALER_7Z:-}" ] && [ -f "$GV_OPTISCALER_7Z" ]; then
    rm -rf "$work/ref" "$work/out"
    7z x -o"$work/ref" "$GV_OPTISCALER_7Z" >/dev/null
    out=$( { /usr/bin/time -l "$work/gv-tool" 2>"$work/time" <<<"$(printf 'GVT1\nunpack7z\nfrom=%s\nto=%s\n' "$GV_OPTISCALER_7Z" "$work/out")"; } )
    rss=$(awk '/maximum resident/ {print $1}' "$work/time")
    check "OptiScaler 0.9.5: the same 23 files as 7z's own, $(( $(du -sk "$work/out" | cut -f1) >> 10 )) MB out of a process at $((rss >> 20)) MiB" \
          'same "$work/ref" "$work/out" && [ "$rss" -lt $((100 << 20)) ]'
fi
echo "unpack7z: all passed"
