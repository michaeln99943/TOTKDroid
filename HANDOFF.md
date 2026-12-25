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

## NPU 2x upscaler (in progress, 2026-12-21: code committed, NOT built or tested)
The user approved adding an NPU AI upscaler to the recomp. It's a new Video > Upscaler choice, "NPU 2x (Odin)", OFF by default (GSR 1 stays the default).

Reused from our Eden fork (`C:\dev\eden-8gen2\src\video_core\renderer_vulkan\present\npu\`, read-only there):
- QuickSRNet Small 2x running through QNN HTP.
- An Android helper that switches the NPU (CDSP) on through AYN's PServer and a kernel module.
- QNN libs are never bundled. They're imported from `/sdcard/WinlatorOdin/qnn`.
- This makes the APK GPL-3.0, as with LSFG. CMake option `TOTK_NPU`, Gradle `-PtotkNpu=false` leaves it out.

My part (written, not built yet):
- `runtime/nvn/vulkan/npu_upscale.h/.c`:
  - Async engine. Each frame the GPU copies the scene (RGBA8) into a host buffer. A worker waits on `vk_completed_seq()`, runs the NPU, and writes the 2x result to a host buffer, which a later frame uploads.
  - The 3D scene runs 1-2 frames behind the HUD.
  - It falls back to GSR 1 when there's no result within 4 submissions.
- `exec.c`:
  - `scene_upscale_npu()` before `scene_upscale()`.
  - Post images 7 (input copy) and 8 (upload, with TRANSFER_DST).
  - POST_IMAGES = 9.
- `shaders.c`: `npu_scale.frag`, a bilinear resample at gl_FragCoord * pc.a.xy.

Builder agent's part (was running at handoff; check `git status` for its files):
- `runtime/nvn/vulkan/npu/` (copied fsr4_qnn.c/h, npu_sr.c/h, NOTICE.md).
- CMake/Gradle `TOTK_NPU`.
- Assets `neuralscale_npu/` (enable_cdsp_6.6.87.ko, npu-enable.sh, npu-disable.sh) and `npu_sr/quicksrnet_small_2x.wpack`.
- `NeuralScaleNpu.java` and `PServer.java`, plus Activity wiring (`nativeNpuPaths`, static `npuRequest()`).
- JNI and `android_npu_request()` in `runtime/platform/android.c`.
- `UPSCALE_NPU2X = 4` in settings.h, ini `upscaler = npu`, menu entry on Android.

Next:
1. Check the builder's work.
2. Build: `cd android/totkrecompandroid && ./gradlew assembleDebug`.
3. Review the whole diff.
4. Commit on `odin3`.
5. Install on the Odin (check `pidof com.totkrecompandroid` first; the game files are on the Odin).
6. Measure fps and heat against GSR 1. Best setting to try: Internal resolution 50% (960x540 -> 1920x1080, exact 2x). At 1x (1600x900) the NPU makes 3200x1800, which is then scaled down, so it costs more.

Known limits:
- The worker uses memcpy copies. Zero-copy (importing the QNN AHB into Vulkan) is a possible next step.
- The model was trained on sRGB photos. The scene may be in linear light; check how it looks.

Model training is separate: repo `C:\dev\odin-npu-sr`, session npu-upscaler-model.

### Status at end of 2026-12-21
- Builder part done (list above). Only its 2 Java files were test-compiled (javac); no C compiled - no clang on PC outside the NDK build.
- Built 2026-12-21 (debug APK, NPU code compiled and linked into libmain.so; QNN libs not in the APK). How the deps were built on this PC:
  `android/deps/build_deps.sh` in Git Bash with ANDROID_HOME=C:/dev/android-sdk and PYTHON=the real python.exe (needs SDK cmake 3.30.4, installed with
  `cmdline-tools/latest/bin/android.exe --sdk=C:\dev\android-sdk sdk install cmake/3.30.4`); FFmpeg: `MSYS_NO_PATHCONV=1 wsl -d Ubuntu-24.04 --cd /mnt/c/dev/totkdroid -- bash android/deps/build_ffmpeg.sh`;
  `git submodule update --init --recursive` (libadrenotools). Then `./gradlew assembleDebug` with JAVA_HOME=C:/dev/jdk-21.0.12.1+1.
- Installed on the Odin 2026-12-21 (fresh install, nothing was there). NEXT: the user picks the game folder in the app, then Video > Upscaler NPU 2x,
  Internal resolution 50%; read `adb logcat | grep -E "\[npu\]|NeuralScale"` for the NPU ms; compare fps / heat with GSR 1.
- 2026-12-21 game files on the Odin (SD card /storage/126F-8ABD/roms/switch): the base XCI (v0) and an update NSP v393216 - not 1.4.3.
  The app needs an extracted exefs/ + romfs (or romfs.bin) of TOTK with the 1.4.3 update (v720896). BLOCKED on the user: they need the 1.4.3
  update from their own Switch and an extracted dump (their own keys; we never supply keys or game files). Then pick that folder in the app.
- 2026-12-21 later: the user put the 1.4.3 update on the Odin (SD `roms/switch/Updates/...[v720896][US][Update v1.4.3].nsp`) and approved
  unpacking. Work folder (PC, scratchpad, not in the repo): `C:\Users\micha\AppData\Local\Temp\claude\C--dev\5d297c00-edb5-48df-bb05-4d0e748f524b\scratchpad\totk\`
  - `in/base.xci`, `in/update.nsp`, `in/secure/` (XCI secure NCAs), `in/upd/` (update NCAs), `keys/` = the user's own keys from the Odin's Eden folder.
  - hactool 1.4.0 (SciresM, `tool/`) fails on the 1.4.3 patch NCA: "Invalid BKTR layout" (too old). hactoolnet's GitHub (LibHac) is 404.
  - User chose Eden for Windows v0.2.1 (official stable.eden-emu.dev, msvc zip) in `eden/app/`, portable (`eden/app/user/`, keys copied in).
    No computer-use tools here, so the user clicks: Migration -> No; add game dir `totk\in`; Install Files to NAND -> update.nsp; right-click ->
    Dump RomFS -> Full (Eden shows "RomFS Extraction Succeeded!"); Configure > Filesystem > Dump ExeFS, start game, close at title screen.
  - Done: the user ran the Eden steps. The first RomFS dump failed because the path was too long (>260 chars, see Eden log), so Eden's Dump Root was set to
    `C:\tdump`. RomFS is at `C:\tdump\0100F2C0115B6000\romfs`. Eden still wrote the ExeFS to `eden/app/user/dump/.../exefs`, so I copied it into `C:\tdump\...\exefs`.
    The Eden log says "1.4.3", and main's build_id is 277178b7dba1b6d4 (= 1.4.3 in totk_dump.py). totk_dump.py itself needs `pip install lz4`, which is not installed.
  - Copying to the Odin (started 2026-12-21 ~16:40) by streaming tar: `tar -cf - exefs romfs | adb exec-in "tar -xf - -C /sdcard/totk"`. The app was open
    (pid 11225), which is fine because this only copies files and installs nothing. NEXT: check the copy finished and the romfs file counts match (PC vs
    `/sdcard/totk`). Then the user picks `/sdcard/totk` in "Game files folder" -> Use in place -> Set up. Then the NPU test.
  - 2026-12-21 17:10: the loose-file copy was far too slow (Android's /sdcard FUSE costs per file: ~29k of 304,243 files in 30 min, ~5-6 h left).
    The user had it stopped and `/sdcard/totk` deleted (done). New plan, user approved ("go" at 17:30): pack into one `romfs.bin` (the app takes
    `exefs/` + `romfs.bin` in place and pulls the movies out at setup). `android/tools/romfs_tool.c` built with WSL gcc into scratchpad `romfstool/romfs_tool`
    (`gcc -O2 -D_FILE_OFFSET_BITS=64 -Iruntime android/tools/romfs_tool.c runtime/romfs_build.c -lpthread`). Packing started 17:30, writing
    `C:\tdump\0100F2C0115B6000\romfs.bin` (romfs is 16,897 MB, 304,243 files; 158 MB written at 17:49, slow through WSL /mnt/c).
    NEXT: when it finishes (EXIT 0), `adb push` exefs/ and romfs.bin to `/sdcard/totk2`, compare sizes, then the user picks totk2 in the app ->
    Use them in place -> Set up. Then the NPU test. If packing stays this slow, copy romfs/ into the WSL disk first (fast ext4) and pack there.
  - 2026-12-21 18:15: DONE. Packing via /mnt/c was too slow, so: Windows `tar.exe` streamed romfs/ into WSL `/root/totk` (15 min, 304,243 files),
    romfs_tool packed it there in 43 s (EXIT 0), romfs.bin copied back to `C:\tdump\...\romfs.bin`. `adb push` to `/sdcard/totk2`: exefs (5 files) +
    romfs.bin 17,052,625,228 bytes in 403 s (~40 MB/s); sizes match PC on all files. NEXT: the user picks `/sdcard/totk2` in "Game files folder" ->
    Use them in place -> Set up, then the NPU test.
  - 2026-12-21 18:25: Set up done (app shows `files_in_place = 1`, extracted/romfs.link). The user installed `Turnip_Gen8_V39_Patched.zip` (app drivers folder;
    watch upstream #170 flicker on V39, fall back to V37 if seen). The user did a 2-min GSR1 run, but NO numbers were captured: on this Odin ROM the game's
    log lines (tag TOTKRecompAndroid, INFO) never reach logcat (even `logcat -b all` has none; only E-level system lines show). Use the file log instead:
    in-game menu Log file ON (ini `log_file = 1`) writes `<data root>/totkrecomp.log` (or the picked folder), with `[vk] t=... fps max ...ms` every 2 s and
    `[npu]` lines. Do not edit the ini while the app is open (the app rewrites it). Ini still has `frame_rate = 30`: ask for 60 so the upscalers differ.
    NEXT: the user turns on Log file + Frame rate 60, redoes the GSR1 run (2 min, one spot), then NPU 2x + Internal resolution 50% in the same spot; pull the
    log with adb, compare fps/max ms, and battery temp (`dumpsys battery`, was 25.0 C at 18:25).
  - 2026-12-21 18:40: The user set Log file ON + Frame rate 60 mid-run (ini at 18:32) and redid the run, but NO log file exists anywhere
    (not in Android/data/.../files, not in run-as files/, no totkrecomp* under /sdcard depth 3), and logcat still has no game lines (same pid 32134).
    Likely the game's stderr never reaches log_pump on this ROM, or the file only opens on a fresh start. NEXT: the user closes and reopens the app,
    then check again for the log. The user saw flicker on Turnip V39 (= upstream #170). Repo data (docs/TODO-2026-11-20.md): V37, V39 and Swap2-Turnip
    tie on fps, so V37 is the safe swap. No repo data on MrPurple Turnip builds. Pick one driver, then do both GSR1 and NPU runs on it.
  - 2026-12-21 18:38: At the user's request, downloaded two drivers to the Odin's /sdcard/Download: `Turnip_Gen8_V37.zip` (2,767,183 B, from
    GameNative's list, https://downloads.gamenative.app/drivers/Turnip_Gen8_V37.zip, meta author StevenMXZ, Vulkan 1.4.359) and
    `turnip_mrpurple_T31v2-toasted.adpkg.zip` (3,493,266 B, github.com/MrPurple666/purple-turnip release T31v2, 2026-12-11, Mesa 27.0.0-T31v2,
    libraryName vulkan.purple.so; the app reads libraryName). The user installs them from the app's driver screen. Neither tested in TotK yet.
  - 2026-12-21 18:45: FOUND THE LOG. The user's picked log folder is on the SD card: `/storage/126F-8ABD/Totklog/totkrecomp-log.txt` (and
    `totkrecomp-log-previous.txt`), readable with plain `adb shell cat`. (Found via `run-as com.totkrecompandroid ls -l /proc/<pid>/fd`.) The user is now on
    Mr Purple T31v2 (pid 5420; log: driver vulkan.purple.so loaded through adrenotools, PurpleVK 27.0.0-devel git-4679de8e41). Scene 1600x896 -> sgsr1
    1920x1080. First 32 s after t=20: avg 59.1 fps, min 45.3, worst frame 43 ms. The earlier V39 log mixes the 30 fps part and menu pauses, so it is not
    a clean baseline. NEXT: 2-min GSR1 run in one spot on Mr Purple, then NPU 2x + 50% in the same spot, same driver.
  - 2026-12-21 18:43 RESULT, driver run 1 (Mr Purple T31v2, GSR1, 60 fps, scene 1600x896 -> 1080p, t=20..97 s, 39 samples of 2 s): avg 59.6 fps,
    min 45.3, worst frame 76 ms, 1 sample under 58 fps. Temps at the end (sysfs thermal_zone*, milli-C): cpuss-1-1 96.1 C, cpuss-1-0 90.7, gpuss 72.9-81.8,
    battery 26.0 C, battery 80%. The game log has no temps, so read them with adb at the end of each run. The user saw flicker earlier on V39; ask about
    flicker on each driver. Summary command used: pull the log with `adb shell cat .../Totklog/totkrecomp-log.txt`, take `[vk] t=` lines with t>20,
    average fps, min fps, max of "max Nms". NEXT (user's plan): the user switches to Turnip V37 and does the same GSR1 run in the same spot; compare
    fps, worst frame, CPU/GPU temps and flicker against run 1 to pick a driver. Then NPU 2x + 50% vs GSR1 on the chosen driver. Let the Odin cool to
    a similar start temp between runs so the comparison is fair. Downloads to delete later (user's call): Download/Turnip_Gen8_V37.zip and the T31v2 zip.
  - 2026-12-21 18:45 RESULT, driver run 2 (Turnip V37, Mesa 26.3.0-devel git-a995eaeda4, GSR1, 60 fps, same spot). Started about 2 min after run 1, so
    the chip was still warm. t>20: avg 58.8, min 29.2, worst 235 ms, but the dips are all at t=22.9-24.9 (load-in, 294 shader compiles in one sample).
    Fair compare with load-in cut (t>26, both from the same log method): Mr Purple 37 samples avg 60.0, min 58.2, worst frame 76 ms; V37 38 samples
    avg 60.0, min 59.9, worst frame 38 ms. Temps at the end of V37: cpuss-1-1 93.8 C, cpuss-1-0 87.6, gpuss 73.3-78.7, battery 26.0 C. Same fps on
    both; V37 had half the worst frame and ran 2-3 C cooler. Short runs (~75 s each), one try each. Flicker: still waiting on the user for both.
  - 2026-12-21 18:50 DECISION: Turnip V37 is the driver. User saw no flicker on V37 (flicker was seen on V39 before). Same 60 fps as Mr Purple, half the
    worst frame, 2-3 C cooler. NEXT: NPU 2x (Odin) + internal resolution 50% vs the GSR1 run 2 numbers above, on V37, same spot, after a cool-down.
    Read the `[npu]` lines and `[post]` line too.
  - 2026-12-21 18:52 NPU run 1 did NOT use the NPU: log `[npu] could not start the NPU at 960x538 (qnn_dev_0x36b1): Snapdragon GSR 1 instead`.
    logcat: linker "libcdsprpc.so ... is not accessible for the namespace clns-7", then QnnDsp "Failed to load skel 4000 / Transport layer setup
    failed 14001", deviceCreate rc=0x36b1. npu-enable.sh had worked (/dev/fastrpc-cdsp 0666 at 18:48, cdsprpcd started). Cause: targetSdk 36 apps only
    see public vendor libs they declare; libcdsprpc.so is in /vendor/etc/public.libraries.txt but the manifest had no <uses-native-library>. Fixed in
    AndroidManifest.xml (required=false). APK built 18:53, not installed yet (game was open, pid 6131). That run was GSR1 at 50% (960x538 -> 1080p),
    ~8 min with menus (worst frame 52 s), so no fair numbers; end temps cpuss-1-1 87.2 C, gpuss 55.6-60.2 C. NEXT: user closes the game, install,
    redo the NPU 2x + 50% run on V37, check for `[npu]` success lines.
  - 2026-12-21 18:54 Installed the 23cde85 APK (game closed, pidof empty). dumpsys shows libcdsprpc.so in the app's native libraries. NEXT: user does
    the NPU 2x + 50% run on V37, same spot, ~2 min after a cool-down. Then: log must show `[post] ... npu2x` and `[npu]` lines without "could not
    start" (also check logcat tags WinlatorFSR4NPU / WinlatorNpuSr for QNN errors). If it runs, compare with V37 GSR1 run 2 (t>26: avg 60.0, min 59.9,
    worst 38 ms, cpuss-1-1 93.8 C, gpuss 73-79 C) and ask the user about image quality. If it still fails, the next suspect is the V79 vs V81 naming
    in fsr4_qnn.c (code says libQnnHtpV81Stub, files on device are V79; the Odin 3's SoC is CQ8725S). Later: code review.
  - 2026-12-21 18:56 NPU RUN 2: the NPU runs (QuickSRNet 2x 960x538 -> 1920x1076 ready in 414 ms; NPU 1.75 ms + copies 0.26 ms a frame; no QNN
    errors; overlay 60 fps, GPU 4.8 ms). Picture broken (user: "looks so weird"; screenshot): 2x2 blocks, flat colour bands, orange edge fringes.
    Cause: the scene is linear float (format 122, B10G11R11) and npu_scale.frag wrote it straight to RGBA8 with no curve, so a dark scene got a
    few levels and the gamma-trained model got linear input; the 8-bit result was brightened again by the game's composite.
  - 2026-12-21 19:02 FIX installed (game closed): npu_scale.frag pc.a.z = 1 encodes (Reinhard x/(1+x), then gamma 1/2.2) going in, 2 decodes
    coming out (exec.c scene_upscale_npu). GSR1/FSR1 untouched. NEXT: user reruns NPU 2x + 50% on V37, same spot, ~2 min; compare look with GSR1,
    then t>26 stats and temps vs V37 GSR1 run 2. Minor: the NPU output is 1076 tall and gets resized to 1080 (bilinear).
  - 2026-12-21 19:04 NPU RUN 3 (gamma fix 1b844c4, V37, 50%, 60 fps): NPU runs (1.75 ms + copies 0.27 ms). t>26 (only 17 samples, to t=58.7):
    avg 59.9, min 59.0, worst 79 ms; cpuss-1-1 91.5 C; overlay GPU 6.0 ms. Look (screenshot): colour banding gone, shading smooth now, but edges
    still stair-stepped with dark specks along them. Not plain pixel doubling (only 6.8% of horizontal pairs identical), so the model runs but
    adds little; likely the QuickSRNet Small model's own quality (from the Eden fork; model work is in C:\dev\odin-npu-sr). Not fixable in the
    recomp's glue. Waiting on the user's call: model work vs keep GSR1.
  - 2026-12-21 19:10 Model work (C:\dev\odin-npu-sr, session npu-upscaler-model) already explains run 3: its HANDOFF measured today's QuickSRNet
    LOSING to bilinear on jaggy (no-AA) input (31.9 vs 35.6 dB): it sharpens stair-steps. A new teacher/student model is training to fix that
    (teacher at step ~54k/100k at 19:10, ~0.18 s/step; students after). The new model ships as a .wpack, which this app already loads
    (files/npu_sr/quicksrnet_small_2x.wpack) - but its converter adds a signed residual + ElementWiseAdd, so fsr4_qnn.c's wpack loader may need
    that op/tensor kind. Its renders are gamma PNGs, so the 1b844c4 gamma curve stays right. NEXT here: GSR1 stays the setting; when the new
    .wpack is ready, check the loader handles it, copy it to the Odin (game closed), rerun NPU 2x at 50% vs GSR1. Then the code review.
  - Leftovers, all the user's call to delete: the PC scratchpad `totk\` (XCI, NCAs, keys, Eden), `C:\tdump` (now also romfs.bin, 17 GB), WSL `/root/totk`
    (romfs + romfs.bin, ~33 GB), and a 19 MB partial dump in `eden/app/user/dump`.
- Review notes: `android_npu_request` has no stub when TOTK_NPU is off (only called inside `#if TOTK_NPU` in exec.c, so OK). `nativeNpuPaths` is package-private (NeuralScaleNpu calls it). Present-path `pmode == 99` (env A/B only) treats NPU as no sharpening: fine.
- 2026-12-21 ~19:40 CODE REVIEW of the fork's code (974d9c9..HEAD), 10 findings. Top 5 FIXED (built, NOT installed or device-tested yet):
  1. Exit race: `npu_upscale_set_paths("","")` now waits (max 3 s) until the worker has closed its QNN session before Java switches the CDSP off.
  2. `npu-disable.sh` undoes only what `npu-enable.sh` did: enable writes its state file (now with "v2", "dsp started", "module loaded") BEFORE changing
     anything; disable stops the DSP / rmmods only if ours. A DSP our Winlator/Eden forks switched on stays on. Old state files without "v2": stop + rmmod as before.
  3. New model without the overwrite: put it at `/sdcard/TOTKDroid/npu_sr/quicksrnet_small_2x.wpack`. Each start copies it to files/npu_sr/custom.wpack and
     uses it in place of the bundled one. The game log's `[npu] paths ... , model <path>` line shows which model ran.
  4. `npu_sr.c` refuses a model that isn't RGBA8: in_c/out_c must be 4, exactly one u8 input and one u8 output tensor, no signed I/O. The bundled model passes.
  5. onDestroy no longer blocks the UI thread on the disable script (`NeuralScaleNpu.stopInBackground`).
  Not fixed (lower): alloc failure retries every frame (npu_upscale.c buf_w=0); the "copies" stat leaves out the input memcpy, so the 0.26 ms reported earlier is low;
  0666 device nodes while the NPU is on; two CPU copies a frame even though fsr4_qnn has a zero-copy AHB path; three "once" guards mean no retry after a failed start.
  ElementWiseAdd is already supported by fsr4_qnn.c, so the new model's residual add should load.
  Model session (npu-upscaler-model): teacher at 56.6k/100k, about 38.5 dB on jaggy frames vs 35.5 bilinear and 31.9 today's model; ends ~21:30, then the students train.
  NEXT: install this build (check `pidof` first, game closed), quick NPU 2x run to confirm exit/start still work; then the new model at /sdcard/TOTKDroid/npu_sr/ vs GSR1 at 50%.
- 2026-12-21 20:40 INSTALLED 836060d on the Odin at 19:18 (game was closed, pidof empty). Not device-tested yet: user asked to do
  a short NPU 2x run (play ~1 min, quit, start once more), then switch back to GSR 1. On "Run done": read the game log for the
  `[npu] paths ... model` line (bundled model), a clean NPU close on exit, and no "[npu] the NPU session was still open after 3 s".
  Told the user: normal play stays GSR 1; NPU 2x still uses today's model (looks weird) until the new one lands.
  Model session at 20:37: teacher 82.8k/100k, 38.6 dB jaggy / 41.9 smooth (bilinear 35.5/36.1, today's 31.9/38.7); ends ~21:30, students next.

## 2026-12-21 21:05 - NPU 2x stutter fixed (d189d8d)
- User: NPU 2x felt like half the frame rate at a steady 30 fps (GSR 1 was smooth).
- Cause: MAX_LAG counted GPU submissions (several per frame), so last frame's NPU result was often "too old": NPU and GSR frames alternated.
- Fix: MAX_LAG = 3 frames, plus an `[npu] frames:` stats line every 600 frames.
- Device run 21:04: 598 new NPU pictures, 1 repeated, 1 GSR, 0 not copied; pictures 1.00 frame old on average. NPU 1.72 ms, copies 0.29 ms. User: "feels a lot better".
- NPU pictures are still 1 frame behind the HUD (by design: the render thread doesn't wait for the NPU).

## 2026-12-22 ~23:00 - waiting on Mark 3
- NPU 2x on the Odin: smooth after d189d8d (see above). Normal play can stay GSR 1 until Mark 3 is compared.
- Model session (npu-upscaler-model, local_dda487e2..., C:\dev\odin-npu-sr): found black-card leaves and noisy shadows in the training scenes; re-rendered 528 new scenes (all pass a damage check). Training tests are past step 3,000 of 14,000 and finish a little after midnight. Mark 3 is expected about 5-7 AM. Leave the PC on and awake.
- Its open question for the user: compare Mark 1 vs Mark 2 in a game - which looks better, any shimmer or bright outlines? (It sets how sharp Mark 3 gets.) No answer yet.
- Next here: when Mark 3's .wpack is ready, put it at /sdcard/TOTKDroid/npu_sr/quicksrnet_small_2x.wpack (game closed), run NPU 2x at 50% vs GSR 1, read the `[npu] frames:` and `[npu] ... NPU x ms` lines, and make no quality or speed claim without those numbers.

## 2026-12-23 ~01:00 - Mark 3 training
- Idea tests done. Best mix gains only ~0.1 dB on scenery (new scenes helped most; hard-spot weighting a little; averaged weights hurt and were dropped). Expect Mark 3 to look close to Mark 2.
- Full Mark 3 round running (80,000 steps), now expected about 7-9 AM. Two-frame model (16,000 steps) still level with one frame; its answer due ~1:30-2 AM.
- Mark 1 vs Mark 2 question for the user still open. Next steps unchanged (see entry above).

## 2026-12-23 ~04:30 - overnight model status
- Mark 3 at step 47,500 of 80,000, no errors, expected ~6 AM. When ready: game closed, put .wpack at /sdcard/TOTKDroid/npu_sr/quicksrnet_small_2x.wpack, run NPU 2x at 50% vs GSR 1, read `[npu] frames:` and NPU ms lines.
- Idea ranking (PC tests only): texture tweak best single-frame gain (Mark 1 +1.05-1.3 dB, Mark 2 +0.2-0.4 dB on textures, no extra NPU work). Edge data from emulator only ~+0.15 dB, not worth it alone.
- Older frames lined up (clean rerun, still scenes): 2 frames +1.28 dB, 4 frames +3.05 dB, 4 misaligned +1.93 dB; won all 24 views. Needs emulator camera jitter + motion data; TotK is the easiest place to try. Bigger project - waiting on user yes/no.
- 720p model (Winlator, model session): training-start flaw found and fixed (channels dying). Corrected 720p size test running. Never run on the Odin yet; needs Odin plugged in, Winlator closed.
- Still open: Mark 1 vs Mark 2 question for the user.

## 2026-12-23 ~07:20 - morning model status
- Mark 3 done (PC tests): smooth-scenery 27.00 dB vs Mark 2 26.87; fine detail 63% vs 56%; but white dots 306/M px vs Mark 2 144. Menu text slightly worse than Mark 2.
- White-dot fix training (step 7,500 of 8,000); early PC scores ~90% fewer dots, same quality. If it holds on game screenshots it becomes Mark 4.
- 720p models (720p->1080p direct, Winlator): Light -0.18 dB at ~1/3 work, Middle -0.08 dB at ~1/2, Full -0.03 dB same work. Training restarted from step 10,000 with channel repair, expected ~noon.
- Winlator build with Original/Mark 1/2/3 ready, not installed: Odin not connected.
- Next for TotK: Odin plugged in, game closed, put Mark 3 or Mark 4 .wpack at /sdcard/TOTKDroid/npu_sr/quicksrnet_small_2x.wpack, run NPU 2x at 50% vs GSR 1, read `[npu] frames:` and NPU ms lines. Probably wait for Mark 4.
- Still waiting on user: older-frames project yes/no; Mark 1 vs Mark 2 question.

## 2026-12-23 ~11:10 - new Mark 3 on the Odin for TotK
- Names changed by the user: Mark 3 = the white-dot fix (odin-npu-sr runs/wpack/mark3.wpack, sha256 2f317486...), Mark 4 = the coming 720p->1080p model.
- Pushed new Mark 3 to /sdcard/TOTKDroid/npu_sr/quicksrnet_small_2x.wpack with TotK closed; hash checked. Old Mark 2 (f17deae6...) kept as mark2.wpack.bak in the same folder (to go back: copy it over the .wpack).
- Not run in the game yet. Next: user plays NPU 2x at 50%, then read `[npu] frames:` and NPU ms lines and compare with GSR 1. Ask about white dots.
- Other apps: Winlator has new Mark 3 (98d2811). Eden and Xendroid+ do NOT yet; the model session does them after Winlator is confirmed good.

## 2026-12-23 ~23:15 - Winlator's latest upscaler changes ported to TotK (built, NOT installed, NOT run in the game)
- User: "add whatever is the latest on the WinLater upscaler." Ported from Winlator `claude/npu-sr-v2` (de69165, f03286c):
  - npu_sr.c: models that enlarge 1.5x (Mark 4, 720p -> 1080p) and RGB8 output; the stricter wpack checks kept.
  - Settings > Video (shown under Upscaler when it is NPU 2x), all OFF / unchanged by default:
    - **NPU model**: Default (as before: /sdcard/TOTKDroid/npu_sr file, else bundled) / Mark 3 / Mark 4 (720p). ini `npu_model`.
      Mark 3 and Mark 4 are bundled as assets (sha256 2f317486..., 2171547e...), copied next to the default model.
    - **NPU glitter guard**: ini `npu_glitter_guard`. The worker keeps the NPU's input after its output; `npu_out.frag`
      clamps each pixel to the 3x3 scene pixels (+4 levels, +0.1 x range), like Winlator's NpuOutShader.
    - **Texture detail** Off / Light / Strong: ini `texture_detail`, mip LOD bias -0.25 / -0.5 on mipmapped samplers
      (textures.c), read at start: applies from the next launch.
- Mark 4 needs an even input size; at 50% it gives 1.5x of that, so the menu note says use it with 75%.
- Built OK, the new shader compiles (glslc). APK copy: C:\dev\builds\totkdroid-npu-latest.apk. Odin was not connected.
- Next: Odin plugged in and TotK closed (pidof) -> install. Then check the log: "[npu] mark3.wpack/mark4.wpack ... ready",
  "[npu] output ..., glitter guard on", the 600-frame NPU ms and "[npu] frames:" lines, against Default.

## 2026-12-24 ~01:30 - Dot grid found, Mark 4 replaces Mark 3, HDR look

- User saw faint dots all over with NPU 2x (old app from 12-21 + Mark 3 file in /sdcard/TOTKDroid/npu_sr), not with GSR/FSR.
- Cause: the NPU's run of Mark 3. Same bump in every 8x8 input tile, about 5-6 levels, at every clock setting, also on a
  perfectly smooth picture. Real 720p game picture: Mark 3 5.08 levels, with glitter guard 4.36, Mark 4 0.08.
  (Test: runtime/nvn/vulkan/npu run from adb shell, output folded over 8x8 tiles.) Why this model does it: not known.
- Mark 4 still has the random spots (glitter); the glitter guard is for those.
- User: "Add the Mark 4 instead of Mark 3". NPU model is now Mark 4 (default) / Own file (sdcard file, else the bundled 2x model);
  ini `npu_model = mark4|own`. mark3.wpack removed. An odd scene size uses the own/2x model (1.5x needs even).
- New toggle Settings > Video > "HDR look" (ini `hdr_look`, off by default): Winlator's grade (40% S-curve, 18% saturation) in the
  last draw to the window, HUD included, menus not. Not real HDR output.
- Built, shaders compile. NOT run in the game yet: check the picture, `[npu] mark4.wpack ... ready` and the NPU ms.
- APK copy: C:\dev\builds\totkdroid-npu-latest.apk
- **State:** 5dd2a71 is built and pushed, NOT installed (TotK was open). Next: when `adb shell pidof com.totkrecompandroid` is empty,
  `adb install -r C:\dev\builds\totkdroid-npu-latest.apk`, check lastUpdateTime, tell the user. A background wait for the game to close
  was running in the session; if it is gone, check by hand.
- After the user plays: read `[npu]` in /storage/126F-8ABD/Totklog/totkrecomp-log.txt, ask about dots, moving sparkles (then the
  glitter guard) and the HDR look.
- Model session noted the grid too (odin-npu-sr 4e8449f). Mark 3 / Mark 4 for Eden and Xendroid+: the user decides, nothing added.
- The 4-frame model check in TOTKDroid: on hold, needs the user's yes.

### 2026-12-24 01:15 - 5dd2a71 installed on the Odin

TotK was closed (pidof empty), `adb install -r` succeeded, lastUpdateTime 2026-12-24 01:15:04. Settings at that time:
upscaler npu, resolution 75%, output 1080. Mark 4, the glitter guard and HDR look are still not checked in the game.
Mark 4 sizes, from the code (not tested in the game): any even scene size from 16x16 up to 1920x1080. An odd size gets
the bundled 2x model, a larger one GSR 1. At 1080 output: 50% = 960x538 and 75% = 1440x806 are even; 25% should come
out 269 high (odd). At Match display and above there is nothing to enlarge, so no upscaler runs.

### 2026-12-24 - NPU double check, Mark 4 at every size (built, NOT installed: TotK was open)

- The glitter is the NPU's own random errors (odin-npu-sr HANDOFF, 2026-12-23 11:08), so more training can't remove it.
  New toggle **NPU double check** (`npu_double_check`, off by default): each frame runs twice, and pixels where the runs
  differ by more than 2 levels take the value nearer the plainly enlarged game picture, limited to the 3x3 game pixels
  (`runtime/nvn/vulkan/npu/npu_double.h`).
- Measured on saved Odin NPU output (early Mark 4, one 720p game picture, 12 runs; the median counts as right). Pixels
  per frame off by more than 16 levels: one run 393, glitter guard 101, double check 10 (by more than 8: 1216 / 881 / 63).
  The compare step took about 0.6 ms on the Odin's CPU. NPU time doubles (one run in the game: 2.7 ms at 1440x806).
- Mark 4 now takes odd sizes (one extra row / column, cropped again) and scenes up to 2560x1440 (was 1920x1080).
- Tried on the PC, not added (PSNR smooth / jaggy, dB): at 50%, Mark 4 + bilinear 40.82 / 36.93, + bicubic 40.57 / 36.40,
  Mark 4 twice in a row 39.31 / 35.33. At 25% the same order. Bilinear stays.
- Seen in the user's game with 5dd2a71: Mark 4 1440x806 -> 2160x1209, 2.70 ms, 600 of 600 pictures new.
- Not checked yet: sizes over 1080p and odd sizes on the NPU, and the double check in the game.

**Update 01:25: 17e93e1 is installed on the Odin** (TotK was closed). Run on the NPU outside the game, one run each:
480x270 0.42 ms, 960x538 1.09, 1440x806 1.99, 1600x896 2.31, 1920x1080 4.36, 2560x1440 5.72 ms. Double check with the
final Mark 4 (same picture, 12 runs): off by more than 16 levels 927 -> 27 pixels a frame (guard alone 89), by more
than 8 2913 -> 130. Still not checked: the double check and odd sizes in the game.

**Next steps (2026-12-24):**
1. The user plays with NPU double check on (Video settings), glitter guard off, Internal resolution 75%.
2. Then read `[npu]` in /storage/126F-8ABD/Totklog/totkrecomp-log.txt: "double check on", NPU ms (about 5.4 expected), new /
   repeated / GSR frames. Ask about sparkles in motion, the dot grid, the HDR look and heat.
3. User decides: double check in Winlator, and Mark 4 (with or without it) in Eden and Xendroid+. Nothing added there yet;
   the model session (odin-npu-sr fefc77c) has the notes.
4. Mark 5 (reported by the model session, not checked here): trained and built into Winlator, about 3.1 ms a frame like
   Mark 4 in a short test, more detail than Mark 4, 61 white dots per million pixels (Mark 4: 24). The user has yet to judge
   it in Sekiro. TOTKDroid still uses Mark 4; port Mark 5 here only if the user says so. Details: C:\dev\odin-npu-sr\HANDOFF.md.
   The double check is still useful with it, since the NPU's random errors can't be trained away.
