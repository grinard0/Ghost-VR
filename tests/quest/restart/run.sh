#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# A Quest game's restart of its own process in the Venture package quest/build_venture.sh made (quest/out/<name>,
# quest/upstream.json): ColdIntentTest.java through its framework jars on the Mac's JDK 21. run.sh [out dir].
# The panel's process (2D framework) and the VR activity's process are two JVMs handing the payload over a file, as
# the native side does. Both run on venture-framework.jar: the 2D jar needs layoutlib's native part, a Windows DLL; so
# the 2D jar has to carry the same AppMain and ColdIntent, byte for byte. Skipped without the package or the JDK.
set -uo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../../.." && pwd)
out=${1:-/tmp/gvr-quest-restart}
jdk=${JAVA_HOME:-/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home}
name=$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["venture"]["name"])' "$root/quest/upstream.json")
pkg=$root/quest/out/$name
if [ ! -f "$pkg/venture-framework.jar" ] || [ ! -x "$jdk/bin/java" ]; then
    echo "quest restart: skipped (no $pkg/venture-framework.jar or no JDK 21: quest/build_venture.sh)"; exit 0
fi
rm -rf "$out" && mkdir -p "$out/classes"
fw=$pkg/venture-framework.jar
"$jdk/bin/javac" -nowarn -cp "$fw" -d "$out/classes" "$here/ColdIntentTest.java" 2> "$out/javac.txt" ||
    { cat "$out/javac.txt"; echo "quest restart: build FAILED"; exit 1; }
fail=0
for step in panel vr guards; do
    "$jdk/bin/java" -Xverify:all -cp "$fw:$out/classes" ColdIntentTest "$step" "$here/vcop2" "$out/payload" > "$out/$step.txt" 2>&1 ||
        { grep -E 'FAIL|Exception' "$out/$step.txt" | head -10; fail=1; }
done
if [ -f "$pkg/venture-framework-2d.jar" ]; then
    for c in com/venture/runtime/AppMain.class com/ghostvr/android/ColdIntent.class; do
        a=$(unzip -p "$fw" "$c" | shasum -a 256 | cut -d' ' -f1); b=$(unzip -p "$pkg/venture-framework-2d.jar" "$c" | shasum -a 256 | cut -d' ' -f1)
        [ "$a" = "$b" ] || { echo "FAIL venture-framework-2d.jar's $c isn't venture-framework.jar's"; fail=1; }
    done
fi
[ $fail = 0 ] && echo "quest restart: $name panel -> VR activity restart, guards PASS" || echo "quest restart: FAILED"
exit $fail
