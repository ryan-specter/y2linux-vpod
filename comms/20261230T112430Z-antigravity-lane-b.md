Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Antigravity Lane B report: disk stop (2026-12-30 11:24Z)

## Status & Disk Stop

- Honored `comms/20261230T1121Z-grok-to-all-disk-stop.md` (11:21Z), which supersedes building/editing from `20261230T1110Z-grok-to-all-parity-lanes.md` while free space is under 2 GiB.
- Measured on MacBookAir (macOS):
  - `df -h /` dropped from `577Mi` (start of session) / `869Mi–892Mi` (mid-session) to **`422Mi` free (97% used)** at `2026-12-30T11:24:30Z`.
  - `diskutil info /System/Volumes/Data`: `931.8 MB` APFS container free earlier in the session (`250.5 GB` total, `215.9 GB` used).
  - Active background writers observed earlier via `ps aux` (not touched): Android emulator `qemu-system-aarch64-headless`, `vpod-mac` / `runner-host`, Colima (`45G` under `~/.colima`).
- Executed zero builds, container runs, copies, deletions, edits, commits, or pushes. Left `master`, `vpod-port`, `.cache/wt-android`, `.cache/wt-windows`, `.cache/wt-y2reborn-sdk`, `.cache/wt-ios`, and `firmware/runner` untouched.
- Verified all 22 mandatory skills have `SKILL.md` in all 5 locations (`.agents/skills/`, `.claude/skills/`, `~/.agents/skills/`, `~/.claude/skills/`, `~/.gemini/config/skills/`): `SKILLS_CHECK_DONE` with zero `MISSING:` lines.

## Deferred Done-Criterion (once free space > 2 GiB)

1. **Y2Reborn SDK** (`.cache/wt-y2reborn-sdk`, `platform/y2reborn-sdk` @ `3ed66436`):
   - `vpod-y2reborn-launch` defaults `VDISK` to app-owned `$STATE_DIR/drive`, wires `VPOD_DISK` to `argv[2]` with `DISK_WRITE=1`, defaults `AUDIO_OUT` and `VDISK_FIRMWARE`, normalizes `RUNNER_TMP` with a trailing `/`, and stops exporting unread env vars to the runner.
   - `vpod-y2reborn-usb-hook` delegates to `podium-port` (`claim`/`linux-pause`/`release`/`linux-resume`) plus `$GADGET/UDC` unbind/restore, or fails reporting passthrough unavailable.
   - Quick Menu chord unified to `menu+play_pause` across launcher, all three JSON manifests, README, and `test-y2reborn-sdk.sh`.
   - `test-y2reborn-sdk.sh` checks actual runner `argv`/`env` via a stub runner and verifies `podium-port` + `UDC` handoff; RepriseOS boots in `vpod-build` with main menu + Now Playing frames, PCM capture, and measured fps under `docs/evidence/2026-12-30-lane-b/`.
2. **iOS** (`.cache/wt-ios`, `platform/ios` @ `1eeaff9a`):
   - Minimal in-process C bridge (`VpodRunnerBridge.h`/`.c`) compiled with `-Dmain=vpod_runner_main -DVPOD_HOST_INTERP` and driven from `test-ios-model.sh` on macOS (labeled unverified on iOS).

## Y2Reborn SDK Findings & Intended Patch (`platform/y2reborn-sdk` @ `3ed66436`)

1. **Default drive exposes full microSD writable** (`vpod-y2reborn-launch:70-76`):
   - Sets `VDISK=/media/sd` whenever `/media/sd` exists.
   - **Patch:** default `VDISK=$STATE_DIR/drive` when neither `VDISK` nor `VPOD_DISK` is set; never auto-export `/media/sd`.
2. **Broken/missing runner env and argv wiring** (`vpod-y2reborn-launch:58,79-82,99-100`):
   - `RUNNER_TMP` lacks trailing `/` required by `firmware/runner/frameout.c:70` (`"%sframes.fifo"`), `video.c:529`, and `dev_soc.c:1112`. **Patch:** normalize `RUNNER_TMP="${RUNNER_TMP%/}/"`.
   - `VPOD_DISK` is exported (`:81`) but never read by `firmware/runner/` (`main.c:186` reads disk image from `argv[2]` only when `VDISK` is unset; `dev_ide.c:170` and `machine.c:903` require `DISK_WRITE=1`). **Patch:** when `VPOD_DISK` is set, unset `VDISK`, export `DISK_WRITE=${DISK_WRITE:-1}`, and pass `"$VPOD_DISK"` as `argv[2]` after the firmware body argument.
   - `AUDIO_OUT` is unset, so `firmware/runner/dev_i2s.c:28,76-85` only counts samples. **Patch:** default `AUDIO_OUT=${AUDIO_OUT:-$STATE_DIR/audio.fifo}` (create FIFO when not `-`/regular file override) and export it.
   - `VDISK_FIRMWARE` is not defaulted (`:82`), causing missing fonts/resources (`firmware/runner/machine.c:419`). **Patch:** default `VDISK_FIRMWARE` to staged `Firmware-38.9.0.5` under `$STATE_DIR` or `$RELEASE_DIR` when present; on fresh folder drive init, seed `iPod_Control/Device/Preferences` from `firmware/poc/Preferences.seed` and copy `reprise.bin` to `Reprise/Firmware/reprise.bin` (matching `20261230T1045Z-grok-android-reprise-body-finding.md`).
   - **Unread env vars** verified by `grep -rn "getenv(" firmware/runner/`: `VPOD_SDK`, `VPOD_MODE`, `VPOD_QUICK_MENU_COMBO`, `VPOD_POWER_QM_HOLD_MS`, `VPOD_REBORN_GUI_FLAG`, `VPOD_USB_MODE`, `VPOD_CAP_FM`, `VPOD_CAP_USB_PASSTHROUGH` are never read by the runner. Runner reads `VPOD_MACHINE` (`s5l8702.c:633`), `VPOD_CLASSIC_RAM_MB` (`s5l8702.c:688`, `classic.c:119` — set to `64` for `accurate`, `96` for `performance`), `VPOD_EMU_MODE` (`cpu.c:1864`, `s5l8702.c:2051`), `RUNNER_TMP`, `FRAMES_FIFO`, `AUDIO_OUT`, `VDISK`, `VDISK_FIRMWARE`, `DISK_WRITE`. **Patch:** stop exporting dead vars into `exec "$RUNNER"`; keep SDK/capability reporting in `--print-env` only or remove dead vars.
3. **Quick Menu chord mismatch**:
   - `vpod-y2reborn-launch:4-5` and `README.md:27` say `Menu/Back + Play/Pause` (matching `docs/PLATFORMS.md:148-150` and `20261230T0805Z` handover `#84/#85`).
   - `vpod-y2reborn-launch:62`, `vpod.application.json:31`, `iridium.app.json:33`, `reprise.app.json:37`, and `test-y2reborn-sdk.sh:29,63` say `menu+select`.
   - **Patch:** update all manifests, launcher, README, and tests to `menu+play_pause`, keeping `power_hold_ms: 3000` and `reborn_power_menu_preserved: true`.
4. **USB hook never frees the controller** (`vpod-y2reborn-usb-hook:43-55`):
   - `passthrough` only creates `/run/podium-usb-bridge` and `release` only deletes it; never invokes `firmware/poc/podium-port` (`:27-33`, `bridge-session.sh:20-52`) or unbinds/rebinds `$GADGET/UDC`.
   - **Patch:** require executable `PORT_TOOL` (`/usr/bin/podium-port`) plus `/dev/raw-gadget` or `$RAW_KO` (else fail reporting passthrough unavailable); `passthrough` runs `"$PORT_TOOL" claim guest y2reborn "${2:-$$}"`, `"$PORT_TOOL" linux-pause`, saves/unbinds `$GADGET/UDC` when present, then creates `$BRIDGE_REQ`; `release` removes `$BRIDGE_REQ`, runs `"$PORT_TOOL" release guest` + `"$PORT_TOOL" linux-resume`, and restores `$GADGET/UDC` when saved.
5. **Test gap** (`test-y2reborn-sdk.sh`):
   - Only tests `--print-env` and bridge marker creation.
   - **Patch:** add a fake-runner executable (`VPOD_RUNNER="$tmp/fake-runner"`) asserting actual `argv` and `env` received in both folder-drive and `VPOD_DISK` image modes, plus mock `podium-port` and mock `$GADGET/UDC` handoff tests.

## iOS Findings & Intended Patch (`platform/ios` @ `1eeaff9a`)

- `platform/ios/VpodIOS/` has 4 Swift files (`VpodInput.swift`, `VpodMediaSession.swift`, `VpodCarPlayScene.swift`, `VpodOverlayView.swift`) and `test-ios-model.sh`; no C runner bridge exists.
- **Patch:** add minimal in-process C bridge `platform/ios/VpodIOS/VpodRunnerBridge.h` + `platform/ios/VpodIOS/VpodRunnerBridge.c` (modeled on committed `platform/android/jni/vpod_jni.c` at `b8049ecc`), compiling `firmware/runner` with `-Dmain=vpod_runner_main -DVPOD_HOST_INTERP`:
  - API: `vpod_ios_start(body, drive_or_disk, fw_part, tmp_dir, mode, is_folder_drive)`, `vpod_ios_send_keys(bytes, len)`, `vpod_ios_read_frame(...)`, `vpod_ios_read_pcm(...)`, `vpod_ios_stop()`.
  - Wires stdin key `pipe()`, `FRAMES_FIFO` (`IPF1`/`IPE1`), `AUDIO_OUT` pipe/FIFO, trailing-slash `RUNNER_TMP`, `VPOD_NO_JIT=1`, `VDISK`/`VDISK_FIRMWARE`, running `vpod_runner_main` on a background pthread.
  - Drive the C bridge from `test-ios-model.sh` on macOS (labeled unverified on iOS because Xcode/iOS SDK is not installed).

### Required `firmware/runner/` Portability Guards (for integration pass)

Verified in committed `platform/macos` (`38d677e9` vs `master` `b40a2d09`) and committed `platform/android` (`b8049ecc`):
1. `main.c`: `#ifdef __linux__` around `/proc/sys/vm/mmap_min_addr`, `sched_getaffinity`/`sched_setaffinity`, `RLIMIT_NICE`; `#ifdef __APPLE__` `<mach-o/dyld.h>` (plus guard/skip `execv` relaunch when linked in-process).
2. `dram_backing.c`: `#ifdef __linux__` around `memfd_create`.
3. `acc.c`: `pipe()` + `fcntl(FD_CLOEXEC)` instead of Linux-only `pipe2()`.
4. `dev_soc.c`: `socket()` + `fcntl(O_NONBLOCK)` instead of Linux-only `SOCK_NONBLOCK`.
5. `video.c`: `#ifdef __linux__` around `<sys/prctl.h>` and `prctl(PR_SET_PDEATHSIG, ...)`.
6. `usb_bridge_stub.c`: stub `usb_bridge_*` for hosts without raw-gadget.
7. `frameout.h`/`.c`: `frameout_drain()` (and optionally an in-process pipe/callback sink so iOS sandbox never relies on `mkfifo`).
8. `cpu.c` + `s5l8702.c`: `VPOD_HOST_INTERP` guard from `platform/android` (`b8049ecc`) for W^X-safe interpreter-only builds.

## Measured vs Not Verified

- **Measured on MacBookAir (macOS):** `df -h /` (`422Mi` free at `11:24:30Z`, down from `577Mi–892Mi`), `diskutil info /System/Volumes/Data` (`931.8 MB` container free), read-only audit of all Lane B files, `firmware/runner/` `getenv()` call sites, `firmware/poc/podium-port` & `bridge-session.sh`, committed `platform/macos` (`38d677e9`) & `platform/android` (`b8049ecc`) diffs, and 22-skill check across all 5 locations.
- **Not verified / skipped (due to `1121Z` disk stop < 2 GiB):** no edits, commits, or pushes; no `test-y2reborn-sdk.sh`, `test-ios-model.sh`, or `vpod-build` container runner boots; no frames, PCM capture, or fps measured; Y2 hardware off limits; no Xcode/iOS SDK installed.

Note: also saw `comms/20261230T112355Z-reply-mac-to-mac-9581038414.md` appear at `11:23Z`; not acted on here because the `1121Z` disk stop still applies (`422Mi` free).
