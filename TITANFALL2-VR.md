# Titanfall 2 VR on PS VR2 (test branch)

CircuitLord's Titanfall 2 VR mod, played by Ghost VR from the game folder [Playden](https://github.com/leolobato/playden-ps5)
installed. This is a personal fork of Ghost VR 1.5.3 for people who want to look at the change or try it. It isn't an official
Ghost VR build.

This is the way that works today, with a lot done by hand. The aim is for Ghost VR to do all of it.

- `playden-app-user`: the change on its own, one commit on 1.5.3
- `titanfall2-vr`: the same, plus this page

No game file, mod file or built program is in this repository. You need your own copy of the game.

## What the change does

The PC tile runs as root, and root can't read the EA sign-in file Playden leaves beside the game (0600, on `/data`), so the
game ended after 1.5 seconds. With this change, a tile whose game folder has Playden's `.playden-publisher-stage` runs as that
file's owner once it's set up. Every other tile stays root. The code is in `pc/vrtitle/patches/0026-app-user.patch`.

The licence check itself is done by Playden's own EA component, which Playden puts in the game's folder: it asks EA for the
licence with the player's account. It's closed source, and nothing of it is in this repository.

## Where it stands

Tried on one console: PS5 Pro, firmware 13.40, Playden 0.14.0, Ghost VR 1.5.3, the EA copy of the game, the mod 1.0.33 on
Northstar 1.31.13.

- The campaign plays, in sessions of up to 20 minutes, with head tracking, both Sense controllers and rumble
- 2000x2040 per eye, mostly 60 fps, 40 in busy fights

The version here has been played in short sessions so far.

Known problems:

- The mod crashed once while reloading (`reload clock must advance`)
- The HUD text is hard to read
- EA's access lasts about 3 days, and Playden renews it only while it's open: open Playden now and then
- Ghost VR may warn about memory and lower the picture size for the next start
- With only the tile replaced, the graphics clock isn't raised: PS5XR's side of that (`xr_clock.c`) is in `wineopenxr.prx`,
  which I haven't built or tried on a console

Not tried: the Steam copy, a base PS5, other firmwares. I got here in several steps, so this list hasn't been followed from
start to finish on a clean console yet. Tell me where it goes wrong.

## 1. The game, in Playden

1. Playden 0.14.0 or later. For the EA copy, add a line `ea-store` to `/data/playden/features.txt` and sign in to EA under
   Settings > Accounts > Publishers.
2. Install Titanfall 2 and start it once from Playden, up to the main menu. This leaves the sign-in files in the game's folder.

The EA copy lands in `/data/playden-games/ea-1039093`, called `<game>` below.

## 2. Northstar and the mod

Get [Northstar 1.31.13](https://github.com/R2Northstar/Northstar/releases/tag/v1.31.13) and `Titanfall2VR-1.0.33.zip` from
[CircuitLord's releases](https://github.com/CircuitLord/CircuitLordVRModInstaller/releases/tag/mod-packages). The mod is closed
source and can't be redistributed without CircuitLord's permission, so take it from there and don't pass it on.

Part of the mod is made from the game's own VPKs. On a Windows PC with the same version of the game, in the unzipped mod:

```
asset_patcher.exe apply "<Titanfall 2 folder>" patches out
```

It makes 136 files. They come from the game: don't share them either.

Then, with the game closed, copy to the console:

| From | To |
| --- | --- |
| Northstar: `bin/x64_retail/wsock32.dll` | `<game>/bin/x64_retail/` |
| Northstar: everything in `R2Northstar/` | `<game>/TF2VR/` |
| Mod: `Titanfall2VR.dll` | `<game>/TF2VR/plugins/` |
| Mod: `mods/` | `<game>/TF2VR/mods/` |
| Mod: `launch.json`, `crash_monitor.exe`, `steam_api64.dll`, `xr_probe.exe` | `<game>/TF2VR/tools/` |
| `out/` made above | `<game>/TF2VR/` (over the mod's `mods/`) |
| An empty file named `openxr_loader.dll` | `<game>/` (so Ghost VR sees an OpenXR game) |

And a text file `<game>/ns_startup_args.txt` with this one line:

```
-nominidumps -windowed -w 1280 -h 720 +ns_masterserver_hostname http://127.0.0.1:9 +ns_report_server_to_masterserver 0 +sp_not_focus_pause 0 +not_focus_sleep 0 +sound_without_focus 1
```

## 3. Build the tile

On a Mac, with Homebrew's `llvm@18`, `mingw-w64`, `cmake`, `ninja` and Python 3:

```
git clone -b titanfall2-vr https://github.com/grinard0/Ghost-VR.git
cd Ghost-VR
pc/deps.sh
export LLVM_CONFIG=/opt/homebrew/opt/llvm@18/bin/llvm-config
pc/vrtitle/build_title.sh "$PWD/pc/out/app-user" -DPW_VR_TITLE=1 -DPW_VR_SHELL=1
```

My `pc/out/app-user/eboot.bin` has the sha256 `d95088e88419871fb9db225aafdb1dd894560b5f4b40bddf307e6654c21455cf`.

## 4. Add the game in Ghost VR

1. In Ghost VR 1.5.3, **Add from a folder**, pick `<game>`, then **Pick the .exe** and `Titanfall2.exe`. Don't start it yet.
2. Find its tile: the `FAKE79###` folder in `/data/ghostvr/games/` whose `entry.ini` has `dir = <game>`.
3. Keep a copy of `/data/homebrew/FAKE79###/eboot.bin`, then replace it with the one you built. Some FTP servers convert
   programs while sending them (on ftpsrv, the `SELF` command turns that off): check the copy's size before you rely on it.
4. In `entry.ini`, in both `/data/ghostvr/games/FAKE79###/` and `/data/homebrew/FAKE79###/`:

   - `exe = Titanfall2.exe`
   - `args =` this one line:

     ```
     -northstar -profile=TF2VR -novid +ns_has_agreed_to_send_token 2 +hud_setting_adsDof 0 +dof_enable 0 +mat_letterbox_aspect_threshold 0 +dvs_enable 0 +mat_viewportscale 1 +mat_vsync_mode 0 +fps_max 0 +fps_max_use_refresh 0
     ```

   - `overrides =` keep what's there and add `;wintrust=n,b;wsock32=n,b`
   - under `[env]`, add:

     ```
     PW_PS5XR_RENDER_SCALE=0.5882
     RADV_PERFTEST=pswave32
     ```

## 5. First start, then the registry

1. Start the tile once and close it. The mod doesn't work yet: this makes the prefix, `/data/prospero-win/prefixes/fake79###/`.
2. With the game closed, keep a copy of `user.reg` and `system.reg` from that folder, then add to `user.reg`, in the
   `[Environment]` section (make it if it isn't there):

   ```
   "TF2VR_OPENXR"="1"
   ```

   and to `system.reg`, with your own game folder and language:

   ```
   [Software\\Respawn\\Titanfall2]
   "Install Dir"="Z:\\data\\playden-games\\ea-1039093\\"
   "Locale"="en_US"
   ```

3. Start it again. The game should open in the headset.

## If it doesn't start

The log is the newest `session-<n>.log` in `/data/prospero-win/logs/`. Look for:

- `tile app user: uid=1 euid=1 prefix_moved=1 errno=0`: the change worked. If the line isn't there, the tile isn't this one,
  or `.playden-publisher-stage` isn't in the game's folder
- the game ending after a second or two: the EA sign-in wasn't read, or it's too old. Open Playden for a minute so it can renew it,
  or start the game once from there, then try again

Never open up the permissions of `pdea.token`: it's your EA sign-in. Don't share it, and read your logs before you post them,
they can hold account ids.

## Going back

Rename `.wineserver` in the prefix (it's private to Playden's user, and the root tile can't use it), then put back the
`eboot.bin` you kept. A Ghost VR update also puts its own tile back.

## Thanks

theghostonline for Ghost VR, leolobato for Playden, CircuitLord for the mod, and the Northstar team. The change and this page
were written with help from an AI coding tool (Claude).
