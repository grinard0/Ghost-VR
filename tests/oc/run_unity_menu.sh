#!/usr/bin/env bash
# What OpenComposite's log tells of a Unity game's menu that doesn't answer (Synth Riders 737): unity_menu_client.cpp under
# Wine, with the trigger pulled by the stand-in runtime. The log has to show each press the game's plugin was given, although
# it reads 64 device slots a frame, how many reads the press was there for, the hands' roles, the events it took and whose
# window has the focus. Same parts as run.sh, which calls this.
#
#   tests/oc/run_unity_menu.sh [openvr_api.dll]
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pc=$(cd -- "$here/../../pc" && pwd)
dll=${1:-$pc/opencomposite/out/openvr_api.dll}
src=${OC_SRC:-$pc/refs/OpenComposite}
[ -f "$src/OpenVRHeaders/openvr-1.0.12.h" ] || src=$HOME/Developer/NuvioPS5/ghostvr/pc/refs/OpenComposite
wine=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}/bin
dxvk=${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix} WINEDEBUG=${WINEDEBUG:--all}
out=${OC_UNITY_MENU_OUT:-${TMPDIR:-/tmp}/gvr-oc-unity-menu}
rm -rf "$out"; mkdir -p "$out/inc"
win() { echo "Z:$(echo "$1" | tr / '\\')"; }
cp "$src/OpenVRHeaders/openvr-1.0.12.h" "$out/inc/openvr.h"
cp "$dll" "$out/openvr_api.dll"; cp "$dxvk/d3d11.dll" "$dxvk/d3d10core.dll" "$out/"
{ echo "LIBRARY openvr_api.dll"; echo EXPORTS
  x86_64-w64-mingw32-objdump -p "$out/openvr_api.dll" \
      | awk '/\[Ordinal\/Name Pointer\] Table/{t=1;next} t==1&&/\[/{print $NF} t==1&&/^$/{t=2}'; } > "$out/openvr_api.def"
x86_64-w64-mingw32-dlltool -d "$out/openvr_api.def" -l "$out/libopenvr_api.dll.a"
x86_64-w64-mingw32-g++ -O2 -std=c++17 -shared -static -Wall -Wno-unused-function -o "$out/gvr_stub_openxr.dll" "$here/stub_openxr.cpp" \
    -I"$src/libs/openxr-sdk/include" -I"$src/libs/openxr-sdk/src/common" -ld3d11 -ldxgi
x86_64-w64-mingw32-g++ -O1 -std=c++17 -static -Wall -o "$out/menu.exe" "$here/unity_menu_client.cpp" -I"$out/inc" "$out/libopenvr_api.dll.a" -ld3d11 -lgdi32
printf '{ "file_format_version": "1.0.0", "runtime": { "name": "Ghost VR stub", "library_path": "gvr_stub_openxr.dll" } }\n' > "$out/runtime.json"
"$wine/wine" reg add 'HKLM\Software\Khronos\OpenXR\1' /v ActiveRuntime /d "$(win "$out/runtime.json")" /f > /dev/null 2>&1
t=input/trigger/value
export GVR_STUB_PROFILE=1 GVR_STUB_REATTACH=1 GVR_STUB_LOG=$(win "$out/stub.log")
export GVR_STUB_PRESS="/user/hand/right/$t@1000-1600,/user/hand/left/$t@2400-3000,/user/hand/right/$t@3800-4400"
rc=0
(cd "$out" && WINEDLLOVERRIDES="d3d11,d3d10core=n,b" timeout 240 "$wine/wine" cmd /c "set LOCALAPPDATA=$(win "$out")&& menu.exe" \
    > client.txt 2> wine.txt) || rc=$?
"$wine/wineserver" -k 2> /dev/null || true
echo "== a Unity menu on SteamVR's plugin 1.x (exit $rc)"
grep -E "^CHECK|^CLIENT" "$out/client.txt" || { echo "no client output"; tail -5 "$out/wine.txt"; }
log=$out/OpenComposite/logs/opencomposite.log
tr -d '\r' < "$log" > "$out/oc.txt" 2> /dev/null || : > "$out/oc.txt"
says() { # what, how many lines, pattern
    local n; n=$(grep -cE "$3" "$out/oc.txt" || true)
    if [ "$n" = "$2" ]; then echo "CHECK ok   $1"; else echo "CHECK FAIL $1: $n lines, not $2"; rc=1; fi
}
reads='The game reads device'
pose='\(GetControllerStateWithPose; 0x0 in the [0-9]+ reads before\)'
held='\(GetControllerStateWithPose; 0x200000000 in the [1-9][0-9]* reads before\)'
says "both pulls of the right trigger are told as the plugin read them" 2 "$reads 2 \(read [0-9]+, valid\): buttons 0x200000000, trigger 1.00, .*$pose"
says "the left one too" 1 "$reads 1 \(read [0-9]+, valid\): buttons 0x200000000, trigger 1.00, .*$pose"
says "each release tells how many reads the press was there for" 3 "$reads [12] \(read [0-9]+, valid\): buttons 0x0, .*$held"
says "Unity's own reads of them are told apart" 3 "$reads [12] \(read [0-9]+, valid\): buttons 0x200000000, .*\(GetControllerState;"
says "the 62 slots without a hand take one line" 1 "$reads [0-9]+ with GetControllerStateWithPose, which is no hand"
says "the game is told which device is the right hand" 1 "The game asks which device is the right hand: 2"
says "and the left" 1 "The game asks which device is the left hand: 1"
says "the trigger's events the game took" 6 "The game takes the event: device [12]'s button 33 (pressed|released)"
# once, and again each time another window has it: as the client saw it at each pull
want=$(tr -d '\r' < "$out/client.txt" | sed -n 's/^WINDOW //p' | uniq | sed "s/^own$/the game's own/; s/^other$/another program's/" | tr '\n' ',')
told=$(sed -n 's/.*The window with the focus, as the trigger is pulled: \([^,]*\).*/\1/p' "$out/oc.txt" | tr '\n' ',')
if [ -n "$want" ] && [ "$told" = "$want" ]; then echo "CHECK ok   whose window has the focus: ${told%,}"
else echo "CHECK FAIL whose window has the focus: told '$told', the client saw '$want'"; rc=1; fi
says "a pull tells its hand and the way it was read" 3 "Trigger pulled: the hand the game gets for device [12] .*\(read with GetControllerState(WithPose)?\)"
if grep -q "^CLIENT PASS" "$out/client.txt" && [ $rc = 0 ]; then echo "UNITY MENU PASS"; else echo "UNITY MENU FAIL (files in $out)"; exit 1; fi
