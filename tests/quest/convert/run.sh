#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# A game with several DEX files through the converter of the Venture package quest/build_venture.sh made: Venture's own way
# (a child JVM for each step) and ours (GvConvert, every step in one JVM, as on the PS5) have to give the same classes.
# Venture's verify step (stage "hotspot" in its report) isn't run in ours: HotSpot checks each class as the game loads it.
# 0.3.3 writes all DEX files in one pass (ConvertOutput.java); Open Brush, the Mac's test game, has only one.
# run.sh [out dir]. APKS="a.apk b.apk": their classes.dex become one APK. Runs on the Mac's JDK 21; skipped without the
# package, the JDK or the APKs.
set -uo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd); root=$(cd -- "$here/../../.." && pwd)
out=${1:-/tmp/gvr-quest-convert}; jdk=${JAVA_HOME:-/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home}
mac=${GVR_VENTURE_MAC:-$HOME/Developer/NuvioPS5/venture-mac}
read -r -a apks <<< "${APKS:-$mac/dl-openbrush/OpenBrush_Quest_2.33.0.apk $mac/apk/probe.apk}"
pkg=$root/quest/out/$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["venture"]["name"])' "$root/quest/upstream.json")
for need in "$pkg/java/ghostvr-quest.jar" "$jdk/bin/javac" "${apks[@]}"; do
    [ -e "$need" ] || { echo "quest convert: skipped (no $need)"; exit 0; }
done
rm -rf "$out" && mkdir -p "$out"/{deps/dex,apk,classes}
# the package's converter with the Mac's JDK in the Windows one's place. Copies: Java follows a link back to the package
for d in asm dex2jar dex/classes; do cp -Rc "$pkg/java/$d" "$out/deps/$d" 2>/dev/null || cp -R "$pkg/java/$d" "$out/deps/$d"; done
ln -s "$jdk" "$out/deps/jdk"
n=0; for apk in "${apks[@]}"; do n=$((n + 1)); name=classes$([ $n -gt 1 ] && echo $n).dex; unzip -qp "$apk" classes.dex > "$out/apk/$name"; done
unzip -qo "${apks[0]}" AndroidManifest.xml -d "$out/apk"; (cd "$out/apk" && zip -q -r "$out/game.apk" .)
tools=$out/deps/dex/classes
args=("$out/game.apk" --package com.test.game --framework "$pkg/venture-framework.jar" --hierarchy "$pkg/java/android-32.hierarchy.tsv")
"$jdk/bin/javac" -nowarn -cp "$pkg/java/ghostvr-quest.jar:$pkg/java/asm/asm.jar" -d "$out/classes" "$here/Compare.java" || { echo "quest convert: build FAILED"; exit 1; }
"$jdk/bin/java" -cp "$tools:$pkg/java/asm/asm.jar" com.venture.dex.ApkCache "${args[@]}" --cache "$out/theirs" > "$out/theirs.txt" 2>&1
"$jdk/bin/java" -Xmx2g -cp "$out/classes:$pkg/java/ghostvr-quest.jar:$tools:$pkg/java/asm/asm.jar" Compare ours "$tools" "${args[@]}" --cache "$out/ours" > "$out/ours.txt" 2>&1
theirs=$(sed -n 's/^{"jar": "\([^"]*\)".*/\1/p' "$out/theirs.txt" | tail -1); ours=$(sed -n 's/^JAR //p' "$out/ours.txt")
[ -f "$theirs" ] && [ -f "$ours" ] || { tail -3 "$out/theirs.txt" "$out/ours.txt"; echo "quest convert: FAILED (no app.jar: theirs '$theirs', ours '$ours')"; exit 1; }
result=$("$jdk/bin/java" -cp "$out/classes:$pkg/java/asm/asm.jar" Compare same "$theirs" "$ours" ${EXPECT:-com/unity3d/player/UnityPlayer.class com/ghostvr/probe/Probe.class}); code=$?
# and both say the same about what the framework lacks and about the conversion itself
said() { python3 -I -c 'import json, sys; r = json.load(open(sys.argv[1])); f = [x for x in r.get("failures") or [] if x["stage"] != "hotspot"]; print(r.get("translation_complete"), len(f), sum("converter" in x["stage"] for x in f), sorted(json.dumps(x, sort_keys=True) for x in f))' "$1"; }
a=$(said "$(dirname "$theirs")/report.json"); b=$(said "$(dirname "$ours")/report.json")
if [ "$a" != "$b" ] || [[ $b != "True "* ]]; then result="$result; FAIL the reports differ: ${a:0:60} / ${b:0:60}"; code=1; fi
echo "quest convert: $n DEX files, in one JVM as in Venture's own: $result"
exit $code
