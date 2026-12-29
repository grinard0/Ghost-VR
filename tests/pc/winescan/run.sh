#!/usr/bin/env bash
# Wine's own stacks stay out of a program's search through its memory (test_thread_stacks.c, Beyond: Two Souls 770):
# run.sh [out dir]. Wine's code without pc/wine-kit/patches/1908 has to fail as the console did, with it to pass.
set -euo pipefail
cd "$(dirname "$0")/../../.."
out=${1:-$(mktemp -d)}/winescan; mkdir -p "$out/before" "$out/after/dlls/ntdll/unix"
cp tests/pc/winescan/virtual_part.c "$out/before/"
cp tests/pc/winescan/virtual_part.c "$out/after/dlls/ntdll/unix/virtual.c"
patch -s -p1 --no-backup-if-mismatch -d "$out/after" < pc/wine-kit/patches/1908-*.patch >"$out/patch.txt" 2>&1 || { cat "$out/patch.txt"; exit 1; }
mv "$out/after/dlls/ntdll/unix/virtual.c" "$out/after/virtual_part.c"
for v in before after; do
    cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=undefined -I"$out/$v" -o "$out/$v/test" tests/pc/winescan/test_thread_stacks.c
done
if "$out/before/test" >"$out/before.txt" 2>&1 || ! grep -q '770: the search ended the game' "$out/before.txt"; then
    echo "FAIL: Wine without the patch no longer shows 770"; cat "$out/before.txt"; exit 1
fi
"$out/after/test"
# the ntdll.prx Ghost VR lays over the kit's (pc/ntdll/build.sh, the Mac's build) has to be made with it
if [ -f pc/ntdll/build.sh ]; then
    ( here=$PWD/pc/ntdll; pc=$PWD/pc; list=$(sed -n 's/^ *for p in \(.*wine-kit\/patches.*\); do git -C.*/\1/p' pc/ntdll/build.sh)
      eval "printf '%s\n' $list" | grep -q '/1908-' ) || { echo "FAIL: pc/ntdll/build.sh leaves patches/1908 out"; exit 1; }
fi
# and the built one has it: virtual_alloc_thread_data asks for the view with 0x1023 (movl $0x1023,%r8d), before it was 0x23
if [ -f pc/ntdll/out/ntdll.prx ] && ! python3 -c 'import sys; sys.exit(b"\x41\xb8\x23\x10\0\0" not in open(sys.argv[1], "rb").read())' pc/ntdll/out/ntdll.prx; then
    echo "FAIL: pc/ntdll/out/ntdll.prx was built without patches/1908 (pc/ntdll/build.sh)"; exit 1
fi
