#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# /data/tgovr on a 14.23 console (owners.c), where the Ghost VR app (user 1) and TGOVR (a payload, user 0) can't
# override one another: whoever makes it first, both must be able to write in it afterwards. Up to 1.4.14 TGOVR
# couldn't make its log in a folder the app had made (Ghost-VR issue 20).
#   tests/fw1423/tgovr.sh
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
work=$(cd "$(mktemp -d "${TMPDIR:-/tmp}/gv-tgovr1423.XXXXXX")" && pwd -P)
trap 'rm -rf "$work"' EXIT
clang -O1 -Wall -Werror -dynamiclib -o "$work/owners.dylib" "$here/owners.c"
clang -O1 -Wall -Wextra -Werror -o "$work/tgovr" "$here/out_dir.c" "$repo/ps4/payload/out_dir.c"
bad=0 checks=0
root=$work/root dir=$work/root/data/tgovr
expect() { checks=$((checks+1)); if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: $2, not $3"; bad=$((bad+1)); fi; }
as() { local who=$1; shift; env GV_OWNER="$who" GV_OWNER_ROOT="$root" DYLD_INSERT_LIBRARIES="$work/owners.dylib" "$@"; }
mode() { stat -f %Lp "$1"; }
fresh() { chmod -R u+rwx "$root" 2>/dev/null || true; rm -rf "$root"; mkdir -p "$root/data"; chmod 777 "$root/data"; }
app_made() {   # as an app before 1.4.15 left it: its folders 0755, a game's setting and a mod in them
  mkdir -p "$dir/titles/CUSA00001" "$dir/mods/CUSA00001/data"
  echo 'ipd = 63' > "$dir/titles/CUSA00001/vr.ini"; echo mod > "$dir/mods/CUSA00001/data/a.bin"
  find "$dir" -type d -exec chmod 755 {} +; find "$dir" -type f -exec chmod 644 {} +
  find "$dir" -exec /usr/bin/xattr -w gv.owner app {} +
}
# node writes as the app: a setting of a game, new and changed
app_sets() {
  as app /opt/homebrew/bin/node -e 'const fs=require("fs"),d=process.argv[1];try{fs.mkdirSync(d+"/titles/CUSA00002",{recursive:true});
    fs.writeFileSync(d+"/titles/CUSA00002/vr.ini","a\n");fs.writeFileSync(d+"/titles/CUSA00001/vr.ini","b\n");fs.writeFileSync(d+"/hands","on\n");console.log("written")}catch(e){console.log(e.code)}' "$dir"
}

fresh; app_made
expect "before: TGOVR can't write in the folder the app made" "$(as tool "$work/tgovr" old "$dir")" "shut=0 log=0 folder=0"
expect "now it can" "$(as tool "$work/tgovr" new "$dir")" "shut=0 log=1 folder=1"
expect "the app can still change its settings" "$(app_sets)" written
expect "a game's settings folder is open" "$(mode "$dir/titles/CUSA00001")" 777
expect "a mod's own files stay as they were" "$(mode "$dir/mods/CUSA00001")" 755
expect "no test file is left behind" "$(ls -A "$dir" | tr '\n' ' ')" "agent.log eboot hands mods profiles titles "

fresh
expect "before: TGOVR first" "$(as tool "$work/tgovr" old "$dir")" "shut=0 log=1 folder=1"
mkdir -p "$dir/titles/CUSA00001"; echo x > "$dir/titles/CUSA00001/vr.ini"; chmod 755 "$dir/titles" "$dir/titles/CUSA00001"
expect "before: then the app can't write its settings" "$(app_sets)" EACCES
expect "TGOVR's next start" "$(as tool "$work/tgovr" new "$dir")" "shut=0 log=1 folder=1"
expect "opens it to the app" "$(app_sets)" written

fresh
expect "neither was there" "$(as tool "$work/tgovr" new "$dir")" "shut=0 log=1 folder=1"
expect "TGOVR's log is open too" "$(mode "$dir/agent.log")" 666
expect "and its folders" "$(mode "$dir/eboot")" 777

# a folder that can't be opened is reported, not passed over
fresh; app_made
expect "a user who may not open it gets EACCES" "$(as game "$work/tgovr" new "$dir")" "shut=13 log=0 folder=0"

# the app's own start opens it for a TGOVR from before (Payload Manager keeps an older one until the console restarts)
fresh; app_made
mkdir -p "$root/data/ghostvr" "$root/app0" "$root/user/app"; chmod 777 "$root/data/ghostvr"
out=$(as app env GV_TOOL=/usr/bin/false NODE_NO_WARNINGS=1 /opt/homebrew/bin/node "$here/app.mjs" start 2>&1 | tail -1)
expect "the app's start opens its folder" "$(mode "$dir")" 777
expect "and a game's settings folder" "$(mode "$dir/titles/CUSA00001")" 777
expect "so the TGOVR before this one can write there" "$(as tool "$work/tgovr" old "$dir")" "shut=0 log=1 folder=1"
[ $bad = 0 ] || printf '%s\n' "$out" | cut -c1-600
echo "tgovr folder on 14.23: $((checks-bad)) of $checks passed"
[ $bad = 0 ]
