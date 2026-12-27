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

# the Steam sign-in of an app that was user 1 (up to 1.4.14), read by the same app as user 0 (since 1.4.15): 0600, so closed to it
{ printf '#include <cerrno>\n#include <cstdio>\n#include <fcntl.h>\n#include <string>\n#include <sys/stat.h>\n#include <unistd.h>\n'
  printf 'static std::string root_dir;\nstatic void log(const std::string &line) { std::puts(line.c_str()); }\n'
  sed -n '/^void own_private_files() {/,/^}/p' "$repo/engine/gv_steam.cpp"
  printf 'int main(int n, char **a) { root_dir = a[1]; if (n > 2) own_private_files();\n'
  printf '  const int f = ::open((root_dir + "/session.v1").c_str(), O_RDONLY); char b[32] = {0}; if (f >= 0) (void)!::read(f, b, 31); std::puts(f >= 0 ? b : "closed"); }\n'
} > "$work/private.cpp"
clang++ -std=c++20 -O1 -Wall -Werror -o "$work/private" "$work/private.cpp"
fresh; steam=$root/data/steam; mkdir -p "$steam"; chmod 777 "$steam"; printf token > "$steam/session.v1"; printf id > "$steam/steam-device-id"
chmod 600 "$steam"/*; /usr/bin/xattr -w gv.owner app "$steam/session.v1"; /usr/bin/xattr -w gv.owner app "$steam/steam-device-id"
expect "before: the sign-in user 1 made is closed to user 0" "$(as tool "$work/private" "$steam")" closed
expect "now it's taken over" "$(as tool "$work/private" "$steam" fix | tail -1)" token
expect "and private again" "$(mode "$steam/session.v1") $(mode "$steam/steam-device-id")" "600 600"
expect "nothing left beside it" "$(ls -A "$steam" | tr '\n' ' ')" "session.v1 steam-device-id "
expect "the next start changes nothing" "$(as tool "$work/private" "$steam" fix)" token
echo "folders and files two users share on 14.23: $((checks-bad)) of $checks passed"
[ $bad = 0 ]
