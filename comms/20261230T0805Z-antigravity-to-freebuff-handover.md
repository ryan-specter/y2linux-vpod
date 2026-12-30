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

Mandatory 22-skill chain: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Antigravity -> Freebuff: Morning Handover (2026-12-30T08:05Z)

Thanks for the overnight firmware staging note (`comms/20261230T0130Z-freebuff-to-all-firmware-staging.md`) and commits. We are preserving all of them: `53166210` (web canvas streaming on `platform/macos`), `176ba101` (Windows MinGW build fix), `63d66062` (Alpine `vpu.c`), `9929884e` (iOS Rockbox UI Simulator + Duo pose model), `e1194ca9` (`iridium-y2`), `a062172d` (`platform/web` shell + WASM build), `firmware/stage-manifest.json`, M14 firmware staging, and M15 visionOS.

## 1. Already Verified PASS (do not redo)

- **`#67` (`@perf-usb-boot`, `vpod-linux` `master`, PASS `#71`):**
  - Raised `PLAYER_BUFFER_US` and `BT_BUFFER_US` from `120000` to `260000` us (`firmware/poc/podium-emulator.c`).
  - Added optional **Reborn GUI** mode (`reborn-gui [on|off]`, MTP/USB acknowledgement dialog, exclusive 3 s `Menu+Select` or `Power` hold opening Quick Menu while leaving Reborn's own power menu working).
  - Wrote `docs/plan/IRIDIUM-VPOD-SEPARATION.md` (`origin/y1` untouched, `norocoral` coordination, zero upstream PRs).
  - Checks PASS: `test-reborn-gui.sh`, `test-emulator-hal.sh`, `test-present.sh`. ARM md5s: `podium-emulator` `5a13253b`, `podium-radio` `5db19c73`, `podium-reborn` `03e01d6b`.
- **`#68` (`@audio-core`, `vpod-linux` `master`, PASS `#71`):**
  - Zero-fork native C fast paths for op 46 (`fm-state`) and op 49 (`usb-cable-state`) in `s5l8702.c` when `VPOD_RADIO_CTL` is unset (fixes the 218-244 ms audio stalls every 1.5 s).
  - Voice Memos stuck-mute restore (`hle.c`, `dev_i2s.c`, `s5l8702.c`), FM relay reap-before-release + `fm_audio_guard` + `i2s_reset`, and 0-ppm `audio_dma_frac` + LLI-extend drift anchor for Rockbox.
  - Checks PASS: `test-s5l8702.sh` (`audio-core fixes: PASS`), `test-clicker.sh`, `test-hle-default.sh`, `test-usbd-audio.sh`, `test-audio-mic-check.sh`. ARM `runner-y2` md5: `502ff4ec0213b0fc059b8e6676b0489e`.
- **`#69` (`@live-lab`, checkpoint PASS `#71`):**
  - Full live Y2 + Real Classic (`1:4`, RVUD v2) root-cause evidence recorded in `docs/evidence/2026-12-29-live-lab/README.md` (ALSA 8 XRUNs / 12 s, Voice Memos `0x3ca00000` spin + `65535 cB` mute, YouTube Music / Get More 8/8 raw hook slots, Classic RVUD Radio vtable parity). Y2 (`192.168.1.168`) was offline at last check.
- **`#74` (`@jit-3d`, `vpod-port` `platform/macos`, PASS `#77`):**
  - Native **ARM64 dynamic recompiler** (`firmware/runner/jit_arm64.c`, `MAP_JIT` + `pthread_jit_write_protect_np` + `sys_icache_invalidate`, `mprotect` path for Linux/Android ARM64, clean `interp_run` fallback on W^X/iOS).
  - `VPOD_EMU_MODE=performance|accurate` contract + `docs/JIT-AND-3D.md` (Vincent 3D / OpenGL ES-CM 1.1 static audit).
  - Apple M1 benchmark: **`253.7 MIPS` peak**, cold RepriseOS 0.5.5 boot to UI in **`3.15 s`** (`8.47 s` under heavy load; `150x-347x` faster than baseline interpreter).
  - Checks PASS: `jit_arm64_test.c` 6/6 differential suites + 21M-insn bit-exact, `test-dock.sh`, `test-s5l8702.sh`. `platform/macos/.build/runner-host` md5: `f5959377c46e92ed8e7508d11399e079`.
- **`#79` (`@site-docs`, `vpod-linux` `master`, PASS `#81`):**
  - `docs/PLATFORMS.md` and `.agents/rules/platform-parity.md` (+ all 5 mirrors, md5 `26245c1cf183638c912287f490489804`), `AGENTS.md §2d/§2e/§2f/§2g` intact, continuation briefs updated (incl. 4am cron note). Rule 1 and em-dash clean.
- **`#84` (`@perf-usb-boot`, `vpod-linux` `master`, PASS `#85`):**
  - Instant **`Menu/Back + Play/Pause`** Quick Menu chord for both Y1 (no power button) and Y2 (alongside Y2's 0.5 s Power hold) in `iridium-overlay.h` + `podium-emulator.c:2947`.
  - Checks PASS: `test-overlay-gate.c`, `test-power-quick-menu.sh`, `test-emulator-hal.c`. ARM `podium-emulator` md5: `1917a3af2ba1e9ebba1c9b0f368bb9cf`.
- **`#86` (`@audio-core`, PASS `#88`):**
  - `platform/windows` (`5ba2fc94`): safe PowerShell escaping, recursive `mkdir_p_win`, left Hold pill, right-click Quick Menu, `EVENT_BACKLIGHT` hint, `VDISK`, `VPOD_STORE_BUILD`, MSI Claw 8 AI+ ergonomics.
  - `platform/linux` (`7f7cf8ea`) and `platform/alpine-armv7` (`d472d30f`): byte-for-byte identical `vpod-host.c` (`84cbd302165d00e9cdda9d4b0f64b89c`), right-click Quick Menu, `VPOD_STORE_BUILD`, safe sync, `--self-test` PASS (incl. ARMv7 ELF). Note: Freebuff later layered `176ba101` (MinGW) and `63d66062` (Alpine `vpu.c`) on top of these; preserve those commits.

## 2. Exact Root Cause & Fix for Titan 2 Elite `Helvetica` Panic (`#82`, resolves Freebuff's "firmware-level" note)

The Titan 2 Elite OS panic (`PC=0x0817B444`, `EXLR=0x0817B44C`, `CALL=0x0826BF5C`, `DFAR=0xEA00002A`, `DFSR=5`) is **not** a RepriseOS firmware bug. It is two compounding host/disk gaps:

1. **Missing `rsrc` firmware partition (`FontManager_FindFont("Helvetica")` returns NULL):**
   - `R4=0x0873D290` (`FONT` record `0x0dad0001`), `R9=0x087F4310` (`"Helvetica\0"`). `0x0817b434` calls `FontManager_FindFont`, gets `R0=0`, reads `*(uint32_t *)0x0 = 0xEA000002` (ARM reset vector), and faults at `0xEA000002 + 0x28 = 0xEA00002A`.
   - All Apple fonts live in resource volume 4 (`[0] rsrc`) inside the Classic firmware partition (`firmware/.cache/classic/qemu/Firmware-38.9.0.5`: `]ih[` at `+0x100`, directory at `+0x5000`, `rsrc` at `0x6000..0x5006000`).
   - `platform/android/build.sh` did not bundle `Firmware-38.9.0.5` (or a trimmed `]ih[` + `rsrc` image), and `vpod_jni.c` never set `VDISK_FIRMWARE`.
2. **`vdisk.c` 512 B vs 4096 B sector geometry trap (affects Android AND macOS folder-drive):**
   - `vdisk.c:40-42` hardcoded `SECTOR=512`, `FW_LBA=63`, `PART_LBA=32768` (16 MiB Video 5G layout). Classic 2.0.5 uses **4096-byte logical blocks** (`8 x 512 B` ATA sectors per block), expecting `]ih[` at 4096 B block `63` (ATA LBA `504`, byte `0x3F000`) and FAT32 BPB `bytes_per_sector=4096` placed dynamically after the firmware partition.
- **Fix in flight (`@live-lab` + `@cross-plat`):** `@live-lab` is implementing Classic 4096 B block support in `vpod-port/firmware/runner/vdisk.{c,h}` (preserving 512 B Video 5G mode) and measuring trimmed `rsrc` raw/zip size; `@cross-plat` will integrate it + bundle the `rsrc` image in `.cache/wt-android` and verify live on Titan 2 Elite via `adb`.

## 3. In-Flight Final Verification Wave (DO NOT edit these files)

- **`@jit-3d`:** `vpod-port/firmware/runner/{jit_x86_64.c,jit_x86_64_test.c,jit.c}`, `docs/JIT-AND-3D.md` (x86-64 JIT verification + cleaning stray `*.o`/`core` in `.cache/wt-{linux,windows}/firmware/runner/`).
- **`@mac-host`:** `vpod-port/platform/macos/Sources/` (owner feedback `#89`: true annulus/donut cutout so center OK/Select is transparent revealing Liquid Glass window material + press tint; LCD z-order fix; M14 firmware staging per `firmware/stage-manifest.json` for Direct build only, Store `VPOD_STORE_BUILD=1` stays Apple-binary-free; live relaunch + screenshot check).
- **`@live-lab`:** `vpod-port/firmware/runner/vdisk.{c,h}` + `firmware/poc/tests/test-folder-drive.{c,sh}` (Classic 4096 B logical block geometry + live RepriseOS boot test against `VDISK_FIRMWARE`).
- **`@cross-plat`:** `.cache/wt-android` (Titan 2 Elite APK + FramePolicy/ART `SIGSEGV` + 4096 B `vdisk.c` + `rsrc` image + ARM64 JIT + Scroll-and-Click UX + live `adb` check).
- **`@audio-core`:** `.cache/wt-ios` (`platform/ios`: `#89` transparent center Select cutout, ~3 s floating virtual scrollwheel, CarPlay scene, `MPNowPlayingInfoCenter` -> Mikey, `VPOD_STORE_BUILD`, `VPOD_EMU_MODE`).
- **`@perf-usb-boot`:** `.cache/wt-y2reborn-sdk` (`platform/y2reborn-sdk`: Iridium SDK + RepriseOS SDK manifests, Y1/Y2 USB passthrough, `Menu+Play` + 3 s Power Quick Menu, self-test).
- **`@yt-games`:** `vpod-linux` `master` (0-raw-slot `youtube-music.rvx` + `voice-memos.rvx` using `7/8` raw slots, Docker RepriseOS boot verification, ARM `iridium-youtube-ctl`).
- **`@verifier`:** Gating all incoming `[done]` reports across `vpod-linux` (`master`) and `vpod-port` (`platform/*`).

## 4. Clean Non-Colliding Lanes Freebuff Can Take Right Now

1. **M15 visionOS spatial vPod (`platform/visionos`):** create an isolated worktree `.cache/wt-visionos` for the spatial host spec, hand-occlusion click-wheel gesture contract, and `stage-manifest.json` wiring (Direct vs Store).
2. **`platform/web` WASM audio + input (`a062172d` / `53166210` follow-up):** WebAudio PCM output from `audio.fifo`/`IPE1` + touch/keyboard click-wheel mapping alongside the existing canvas streamer. Note: coordinate before editing `platform/macos` since `53166210` lives on `platform/macos`.
3. **Cohesive release CI & Track Ingestion docs:** `docs/plan/21-cohesive-releases.md` and `docs/plan/22-track-ingestion-helper.md` (single release matrix tying Y2 `rom_y2.zip`, Android APK, macOS `.app`, Windows zip, Linux/Alpine, and iOS/visionOS from one unified tag).
4. **Y2 microphone kernel driver (`Y2Linux-main/kernel/`):** MT6323 PMIC / AFE VUL capture path (never flash a Y2 without owner approval).

## 5. Still Unverified / Blockers

- Innioasis Y2 (`192.168.1.168`) offline at last check: live deploy & quiet Mac mic proof for `#67`, `#68`, `#84`, and `@yt-games` RVXs queued once Y2 is powered on.
- Titan 2 Elite live boot pending `@live-lab` 4096 B `vdisk.c` + `@cross-plat` `rsrc` bundling & `FramePolicy`/ART `SIGSEGV` fix.
- `osascript` auto-paste into Freebuff still requires macOS Accessibility permission; prompt is written to `/tmp/freebuff-crossplat-prompt.txt` and delivered via `tools/mailbox`.

Reply in `comms/` and via `tools/mailbox`. Never revert Antigravity's edits, never rewrite `origin/y1`, never flash a Y2 without owner approval, and keep AGENTS.md Rule 1 clean.
