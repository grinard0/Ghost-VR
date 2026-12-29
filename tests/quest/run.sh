#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# ghostvr_jitmap.dll's parts for Quest games (quest/jitmap: workingset.c, obbview.c, stall.c, look.c) under the Mac's Wine 11:
# run.sh <out dir>. With the Windows JDK of a Venture package (GVR_VENTURE_JDK, default ~/Developer/NuvioPS5/venture-mac/v/
# java/jdk) the real java.dll, nio.dll and a JVM are in it too. Skipped without Wine or mingw.
set -uo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
out=${1:-/tmp/gvr-quest-test}
wine=${WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine/bin/wine}
jdk=${GVR_VENTURE_JDK:-$HOME/Developer/NuvioPS5/venture-mac/v/java/jdk}
javac=${JAVAC:-/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home/bin/javac}
jinc=$(dirname "$(dirname "$javac")")/include
if [ ! -x "$wine" ] || ! command -v x86_64-w64-mingw32-gcc > /dev/null || [ ! -d "$jinc" ]; then
    echo "quest: skipped (no Wine, mingw or JDK headers)"; exit 0
fi
win() { printf 'Z:%s' "${1//\//\\}"; }
rm -rf "$out" && mkdir -p "$out/fake" "$out/classes" "$out/game/com.test.game/.obb/local" \
    "$out/data/users/local/com.test.game/external/Android/obb"
cflags=(-O2 -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type)
x86_64-w64-mingw32-gcc "${cflags[@]}" -shared -o "$out/fake/java.dll" "$here/fake_java.c" || { echo "quest: build FAILED"; exit 1; }
x86_64-w64-mingw32-gcc "${cflags[@]}" -I"$root/quest/jitmap/include" -I"$jinc" -o "$out/test_quest.exe" "$here/test_quest.c" \
    "$root/quest/jitmap/workingset.c" "$root/quest/jitmap/obbview.c" "$root/quest/jitmap/stall.c" -lpsapi ||
    { echo "quest: build FAILED"; exit 1; }
# the DLL as quest/build_venture.sh builds it (but for look.c's limit for one look, which a busy Mac can pass), and an exe that imports it as venture-runtime.exe does
x86_64-w64-mingw32-gcc "${cflags[@]}" -DLOOK_TOO_LONG=50000 -I"$root/quest/jitmap/include" -I"$jinc" -s -shared -o "$out/ghostvr_jitmap.dll" \
    "$root"/quest/jitmap/{jitmap,convert,workingset,obbview,stall,look}.c &&
    x86_64-w64-mingw32-gcc "${cflags[@]}" -o "$out/standin.exe" "$here/standin.c" "$out/ghostvr_jitmap.dll" ||
    { echo "quest: build FAILED"; exit 1; }
# the install's expansion file as Venture publishes it: <install>/.obb/<account>/<name>
{ printf 'OBB7'; head -c 4215 /dev/zero; } > "$out/game/com.test.game/.obb/local/main.7.com.test.game.obb"
jvm=()
if [ -f "$jdk/bin/server/jvm.dll" ] && [ -x "$javac" ]; then
    "$javac" --release 21 -nowarn -d "$out/classes" "$here"/java/*.java || { echo "quest: javac FAILED"; exit 1; }
    jvm=(--jdk "$(win "$jdk")" --classes "$(win "$out/classes")")
else
    echo "quest: no Venture JDK at $jdk, the real java.dll part is skipped"
fi
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix} WINEDEBUG=${WINEDEBUG:--all}
"$wine" "$out/test_quest.exe" --game "$(win "$out/game/com.test.game")" --log "$(win "$out/venture.log")" \
    --data "$(win "$out/data/users/local/com.test.game")" --fake "$(win "$out/fake")" "${jvm[@]}" > "$out/result.txt" 2>&1
status=$?
# the stand-in Venture: its log gets the DLL's lines after Venture's own. Its Ghost VR sign-in is half there: the key,
# no session (c1: 735 736 753 ran as "local" and no line said why)
mkdir -p "$out/meta" && printf 'a1b2c3d4e5f6\n' > "$out/meta/account"
# the same stand-in beside it where a look takes too long: a DLL that calls 1 microsecond too long (743)
mkdir -p "$out/strict/data"
x86_64-w64-mingw32-gcc "${cflags[@]}" -DLOOK_TOO_LONG=1 -I"$root/quest/jitmap/include" -I"$jinc" -s -shared -o "$out/strict/ghostvr_jitmap.dll" \
    "$root"/quest/jitmap/{jitmap,convert,workingset,obbview,stall,look}.c && cp "$out/standin.exe" "$out/strict/" ||
    { echo "quest: build FAILED"; exit 1; }
(cd "$out/strict" && "$wine" "$out/strict/standin.exe" --game "$(win "$out/strict")" --log "$(win "$out/strict/standin.log")" \
    --data "$(win "$out/strict/data")" > "$out/strict/standin.txt" 2>&1) &
strict=$!
# and Picture size as the profile's [debug] env gives it, under the name prospero-win's parser takes (740 741)
(cd "$out" && PW_VENTURE_RESOLUTION=2584x2760 GVR_TEST_META_DIR="$(win "$out/meta")" "$wine" "$out/standin.exe" --game "$(win "$out/game/com.test.game")" --log "$(win "$out/standin.log")" \
    --data "$(win "$out/data/users/local/com.test.game")" > "$out/standin.txt" 2>&1)
wait "$strict"
check() { if eval "$2"; then echo "PASS $1" >> "$out/result.txt"; else echo "FAIL $1" >> "$out/result.txt"; status=1; fi; }
check "in the DLL: Venture's --log is found and its obb line answered there" \
    "grep -q '^ghostvr_jitmap: Java.s Android/obb/<package> follows .*\\\\.obb\\\\local' '$out/standin.log'"
check "in the DLL: the stall dump starts from the No first frame line" \
    "grep -q '^ghostvr_jitmap: Java at the stall: no Java VM yet' '$out/standin.log'"
gxt='users\<account>\com.test.game\external\Android\data\com.test.game\files\gamedata\TEXT\american.gxt'
check "in the DLL: at the stall, the game's open file with its size and pointer (718)" \
    "grep -F 'ghostvr_jitmap: open at the stall (no first frame): ' '$out/standin.log' | grep -qF '$gxt, 5000 bytes, pointer at 1000'"
check "in the DLL: the account's folder left out, the log and modules too" \
    "! grep 'open at the stall' '$out/standin.log' | grep -qiE 'users.local|\\.log,|\\.dll,|\\.exe,'"
check "in the DLL: 10 s on, the pointer that moved" \
    "grep -F 'open at the stall (no first frame), 10 s later: ' '$out/standin.log' | grep -qF '$gxt, 5000 bytes, pointer at 2000 (was 1000)'"
check "in the DLL: 10 s on, how many moved" \
    "grep -qE 'open at the stall \\(no first frame\\), 10 s later: 1 of the [0-9]+ files. pointers moved' '$out/standin.log'"
check "in the DLL: K32QueryWorkingSet imported by the exe answers" "grep -q 'through the exe.s import: answered' '$out/standin.txt'"
check "in the DLL: the hook is among the imports patched" "grep -q 'Wine has no working-set query' '$out/jitmap.log'"
check "in the DLL: no Meta sign-in, and which of its files is missing (c1)" \
    "grep -qF 'jitmap: no Meta sign-in from Ghost VR (account 13 bytes, session.json none, index.json none): Venture runs as local' '$out/jitmap.log'"
check "in the DLL: the tile's PW_VENTURE_RESOLUTION is Venture's size (740 741)" \
    "grep -q 'jitmap: VENTURE_RESOLUTION=2584x2760 (the tile.s, PW_VENTURE_RESOLUTION)' '$out/jitmap.log' && ! grep -q 'Quest 3 eye size' '$out/jitmap.log'"
check "in the DLL: Venture 0.3.4's game cache stays in the tile's prefix, as Venture reads the switch" \
    "grep -q '^the cache switch: 1' '$out/standin.txt' && grep -q 'jitmap: VENTURE_ISOLATED_GAME_CACHE=1' '$out/jitmap.log'"
# 743: Venture's sampler asks Wine for thread times it hasn't got. standin.c does what it does, with three known threads
share() { sed -n "s/^thread [0-9]* $1: chosen \([0-9]*\) times, ran in \([0-9]*\)% of \([0-9]*\) looks.*/\\$2/p" "$out/standin.txt" | tr -d '\r'; }
between() { [ -n "$1" ] && [ "$1" -ge "$2" ] && [ "$1" -le "$3" ]; }
# Three of them count looks 10 ms apart. A job launchd starts in macOS's background class (the auto-run after a restart) gets its
# timers stretched, 193 ms for 10 on 12-29: 47 looks where a terminal's run makes 455. There they aren't measured, and it says so
nap=$(python3 -I -c '
import statistics, time
def nap():
    t = time.perf_counter(); time.sleep(0.01); return (time.perf_counter() - t) * 1000
print(round(statistics.median(nap() for _ in range(15))))')
counted() { if [ "${nap:-0}" -gt 30 ]; then echo "SKIP $1: not measured, a 10 ms sleep takes $nap ms here" >> "$out/result.txt"; else check "$@"; fi; }
check "in the DLL: a game that holds its rate is never looked at (743)" "grep -q '^looks while the game holds its rate: 0' '$out/standin.txt'"
counted "in the DLL: a slow game's working thread is looked at and found running (743)" \
    "between '$(share translated 3)' 150 900 && between '$(share translated 2)' 95 100"
check "in the DLL: a thread that waits isn't taken for a busy one (743)" "between '$(share waiting 1)' 0 0"
counted "in the DLL: one that waits half of the time runs in about half of the looks (743)" "between '$(share half 2)' 25 75"
check "in the DLL: and after its seconds the looks end (743)" "between '$(sed -n 's/^looks after the window: //p' "$out/standin.txt" | tr -d '\r')' 0 30"
check "in the DLL: the log says how slow, once (743)" \
    "[ \$(grep -cE '^ghostvr_jitmap: slow, 50.6 of 90 frames a second: .* a look every 10 ms that stops a thread for [0-9]+ us' '$out/standin.log') = 1 ]"
check "in the DLL: and what the thread that hands the frames over was doing (743)" \
    "grep -E '^ghostvr_jitmap: thread [0-9]+ .hands the frames over. at work in (9[5-9]|100)% of [0-9]+ looks: the game.s own code .translated. (9[5-9]|100)%' '$out/standin.log' | grep -q 'waiting: none'"
counted "in the DLL: another thread's wait by its name (743)" \
    "grep -E '^ghostvr_jitmap: thread [0-9]+ at work in [2-7][0-9]% ' '$out/standin.log' | grep -qE 'waiting: NtDelayExecution [2-7][0-9]%'"
check "in the DLL: where a look takes too long, the looks stop at once and the log says so (743)" \
    "grep -q '^ghostvr_jitmap: slow, but a look at a thread stops it for [0-9]* us here: too long' '$out/strict/standin.log' &&
     ! grep -q 'at work in' '$out/strict/standin.log' && between '$(sed -n 's/^thread .* translated: .* of \([0-9]*\) looks.*/\1/p' "$out/strict/standin.txt" | tr -d '\r')' 0 320"
check "in the DLL: Wine's own code isn't taken for Java's (743)" "! grep '^ghostvr_jitmap: thread ' '$out/standin.log' | grep -q Java"
grep -E '^(FAIL|SKIP)' "$out/result.txt"
last=$(grep -E '^[0-9]+ failed$' "$out/result.txt" | tail -1)
if [ "$status" != 0 ] || [ "$last" != "0 failed" ] || grep -q '^FAIL' "$out/result.txt"; then
    echo "quest: FAILED (${last:-no result}, exit $status; $out/result.txt)"; exit 1
fi
skipped=$(grep -c '^SKIP.*not measured' "$out/result.txt")
echo "quest: $(grep -c '^PASS' "$out/result.txt") checks passed$([ "$skipped" = 0 ] || echo ", $skipped not measured: this job's timers are stretched (a 10 ms sleep takes $nap ms), run it from a terminal")"
