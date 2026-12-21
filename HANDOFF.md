# HANDOFF - odin3 branch

Fork of mamcjr/TOTKDroid for the user's AYN Odin 3 Portal (Snapdragon 8 Elite, Adreno 830, 1080x1920 panel,
Android 15, adb serial 9216b625).

## What the project is
A native port of Zelda: Tears of the Kingdom 1.4.3 to Android. Not an emulator: the game's ARM64 code runs on the
phone's CPU, a runtime stands in for the Switch OS, and NVN graphics are translated to Vulkan. No game files are in
the repo; you need your own dump (exefs + romfs). Eden is not involved.

Upstream's test phone is a POCO F7 Ultra, the same chip (8 Elite / Adreno 830), so most tuning already fits the Odin.
`android/adreno_binder_compat.c` already handles a Qualcomm driver issue seen on an Odin 3 on Android 15.

## State (2026-12-21)
- Fork: https://github.com/michaeln99943/TOTKDroid (GitHub keeps forks of public repos public).
- Clone: C:\dev\totkdroid, branch `odin3` from upstream main 974d9c9 (0.5.8-beta).
- Remote `upstream` = mamcjr/TOTKDroid, push disabled. Never open PRs or issues there.
- No code changes yet. Not built, not installed. The Odin has no TOTKDroid installed (checked with pm list).

## Performance so far (upstream's numbers, NOT from the Odin)
Checked 2026-12-21. Upstream's test phone (POCO F7 Ultra, same chip, Turnip V37 driver):
- 0.5.8 release notes: 200 s in the open world, ~59 fps, no crash.
- README: prologue holds 60 fps with Frame rate 60; Sky Island woods 54-57; drops to ~45 when the phone gets hot.
- Scene renders at 1600x896, scaled to the screen (FSR 1 / GSR / SMAA / FXAA). Qualcomm's own driver plays but slower.
- Open upstream issues to watch: #170 (flicker at 60 fps, Turnip V39, 8 Elite Gen 5), #162 (stutter vs Peanuts
  Native), #137 (LSFG frame gen jitter). Searched for Odin reports on the repo: none found.
- Only the start of the game (prologue, cave, Sky Island) has been played; most of the map is untested.
No Odin numbers yet: the app is not installed there and we have no dump path from the user.

## Proposed next steps (waiting on the user's OK)
1. Build the upstream APK unchanged and run it on the Odin to get baseline numbers (perf overlay, fps in the
   prologue and the Sky Island). Needs the user's own 1.4.3 dump; we never download or bundle it.
2. Odin profile toggle (OFF by default): hide touch controls when the built-in pad is used, check the button map.
3. Resolution toggle (OFF by default): try a higher internal resolution than 1600x896 using the Odin's fan
   headroom. Keep only if device numbers back it.
4. Sustained-performance toggle (OFF by default) if numbers show throttling over long sessions.
5. Optional: a separate app id so the fork installs beside the upstream release (saves would not carry over).

## Rules
No keys, firmware, games or shader caches added. Check `adb shell pidof com.totkrecompandroid` before installing;
never install over a running app or force-close it. No performance claims without device numbers.
