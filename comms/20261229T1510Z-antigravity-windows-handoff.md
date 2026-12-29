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

Mandatory 22-skill chain: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Windows Pickup Handoff — 2026-12-29T15:10Z

Repo: `https://github.com/ryan-specter/y2linux-vpod.git` (public branch `main`, synced from local `master` via `tools/push-public`).

## Verified & Landed in This Push

- Earlier on `master` (already synced into `origin/main` as `4483e30c`):
  - `53edd36f` Release r17: all six ROM zips published from current master.
  - `58cf243d` Docs and site: current guides, progress, and regenerated site (`gen.py`, `site-check`, `glyphs.py --test`, `progress.py --test`, `mini-sites.py --check` all PASS).
  - `99eb5595` Runtime: 0.5 s Power hold Quick Menu with Unlock row, USB netlink hot-plug (`iridium-uevent-wait`), eject fix (`unlink(BRIDGE_REQUEST)` in `firmware/runner/usb_bridge.c:2161`), `frame_hash565` 16-word stride/rate-limit, `iridium-gpu.c` fallback fixes, `S90conduit:392` repair guard, TV-out, icons.
  - `64f9eefb` FM Radio: native OSOS Radio row, pane, and screen with jack-guarded shutdown.
- Added in this push:
  - **FM radio / dock / capture follow-up** (`firmware/runner/acc.c`, `firmware/runner/dock.c`, `firmware/poc/tests/test-dock.c`, `repriseOS-extensions/extensions/y2-radio/main.c`): `acc_jack_guard()` closes FM capture when jack leaves or tuner powers off (1 s power-up grace), `dock_sync_hw_fm()` keeps dock view synced with kernel tuner sysfs, `y2-radio` removes legacy `FM_OP_AUDIO` calls and safely restores the stock provider vtable on controller exit. Verified: `test-dock.sh` PASS, `test-accessory.sh` PASS.
  - **Voice Memos RVX source** (`firmware/rvx/voice-memos/{Makefile,main.c,manifest.toml}`): zero-raw-slot `api = "2.12"` extension that reveals the stock Voice Memos menu/recording rows (replaces the rejected API 2.22 binary; `build/` not committed).
  - **Iridium Linux video player WIP** (`firmware/poc/iridium-video.c`, `firmware/poc/iridium-video-art.h`, `firmware/poc/iridium-video-osd.h`, `firmware/poc/make-iridium-video-art.py`, `firmware/poc/tests/test-video-player.sh`). Verified: `test-video-player.sh` PASS.
  - Rule-1 and secret scan across all committed files: clean.

## Open Root Causes (Already Diagnosed — Pick Up Here on Windows)

1. **~4-second periodic audio stutter (RepriseOS + Rockbox) & stuck muted volume:**
   - Live Y2 `/proc/asound/card0/pcm0p/sub0/status` + `runner.log` measured ALSA `XRUN` 8× in 12 s during Music playback (`aplay -B 120000` = 120.1 ms buffer, `period_size=1324`, `buffer_size=5296`).
   - **Exact root cause pinpointed by `@audio-core` (board `#45`, 0 files edited):**
     - `y2-radio` (`repriseOS-extensions/extensions/y2-radio/main.c:61,713`, `POLL_MS=1500`) polls op 46 (`fm-state`) and `usb-sync-charge` (`firmware/rvx/usb-sync-charge/main.c:38,378`, `POLL_MS=1000`) polls op 49 (`usb-cable-state`).
     - `s5l8702.c:9399` (`s5l8702_radio_data()` -> `run_radio_ctl()`) synchronously `fork()`s + `execv("/usr/bin/podium-radio-ctl")` + blocks in `poll()`/`waitpid()` on the single guest CPU thread. `fm_state_print()` (lines 938–968) runs `config_resolve`, `fm_mode_reconcile`, `fm_available`, and `capture_device fm` (`arecord -l | grep | sed`), freezing guest audio DMA & stdout PCM for **218–244 ms every 1.5 s** (plus ~100 ms every 1.0 s for `usb-cable-state`).
     - With `aplay -B 120000` (`podium-emulator.c:4054`), every 240 ms stall forces an ALSA XRUN, and `s5l8702.c:6946` (`if (now_us - due > 100000ull) due = now_us`) discards stalled audio time (`150.2 KiB/s` = 90.5% of 44.1 kHz, `caught up 387..553 ms` every 2 s).
     - **Fix to apply on Windows:** answer op 46 (`fm-state`) and op 49 (`usb-cable-state`) natively in C in `s5l8702.c` when `VPOD_RADIO_CTL` is unset (read sysfs/state files + `/proc/asound/pcm` directly in <0.1 ms, delegating to `podium-radio-ctl` only on reconcile edge changes); raise `PLAYER_BUFFER_US` in `podium-emulator.c:4054` to `250000`–`300000`; anchor LLI-extend restarts (`s5l8702.c:4806`) to `audio_dma_due_us` + fractional-us accumulator (like `dev_dma.c:76`) for Rockbox drift.
   - **Guest volume stuck muted (`65535 cB`) after Voice Memos:** `hle.c:167-191` (`hle_classic_output` at `Audio_SetOutputLevel` `0x081a66c4`): Voice Memos sends `Audio_SetOutputLevel(0, 0)` -> `mach_volume(VOLUME_MUTE, VOLUME_MUTE)` (`65535 cB` -> `g_gain_q16=0` in `dev_i2s.c`), disables `s5l8702_volume_poll()` via `s5l8702_volume_hooked()`, and still passes `c->r[5] = 256u` into OSOS's mixer. Starting Music emits non-silent samples while host gain stays muted until the wheel turns (`200/256 -> 214 cB`). Fix: trace/restore volume when playback resumes from `VOLUME_MUTE` (check `OSOS_VOLUME_WORD` `0x08b70688` / `Audio_SetOutputLevel` callers).
   - **FM relay `i2s_set_external()` / `fm_audio_pipe` bugs (`s5l8702.c:8950-9057`, `dev_i2s.c:414`):**
     - `fm_audio_guard()` (`s5l8702.c:9024`) does not reap a dead `fm_audio_cap` while `dock_jack()==1`, leaving `g_external=1` (all guest audio dropped) permanently.
     - `fm_audio_stop()` (`s5l8702.c:8994`) calls `i2s_set_external(0)` *before* killing/reaping `fm_audio_cap`, risking interleaved writes & 4-byte alignment static on fd 1.
     - `i2s_reset()` (`dev_i2s.c:414`) / `s5l8702_reset()` do not reset `g_external` / call `fm_audio_stop()`.
   - Also check `podium-emulator.c`: `audio_route_apply()` runs every 1 s and earlier `emulator.log` showed repeated `audio: the sink on default ended` restarts.
   - Host tests run by `@audio-core`: `test-s5l8702.sh`, `test-dock.sh`, `test-emulator-hal.sh`, `test-clicker.sh`, `test-usbd-audio.sh`, `test-audio-mic-check.sh` PASS (`test-aac-songs.sh` failed in unprivileged Docker on `mmap IRAM0_HI @ 0x2000`; `runner-y2` confirmed linked with FAAD).

2. **YouTube Music & Get More launch broken on Y2:**
   - Confirmed live on Y2 (`Extras > Apps > YouTube Music` and `Extras > Apps > Get More...`): both hit Apple's stock error `"This version of the game is no longer supported. Connect your iPod to iTunes and download the latest version."` (while `Asphalt4` launches cleanly to Gameloft menu).
   - Root cause: RepriseOS 0.5.5 hit **8/8 raw hook slot saturation** (`better-keyboard` 5 + `y2-radio` 2 + `youtube-music` 1), leaving `games_list_event` (`0x0899c8a8`) unbound so OSOS tries to execute the 44-byte placeholder `youtube-music.eapp`.

3. **Voice Memos RVX & Y2 Linux mic capture:**
   - Seed `voice-memos.rvx` was built with SDK **2.22** (`00020016`), rejected by RepriseOS 0.5.5 API 2.21. New zero-raw-slot `api = "2.12"` source is now committed under `firmware/rvx/voice-memos/` — needs RVX build + packaging into seed/packages/catalog (`MANIFEST.sha256`, `REPRISE-VERSION`, `catalog-v1.json`).
   - Y2 ASoC currently registers only `aw87559.0-0058`, `cs43130.0-0030`, `11220000.audio-controller` (`DL1`/`I2S`/`FM`), and `snd-soc-dummy`. `arecord -l` exposes only `Y2 FM Capture`; `mt6323-codec` / `VUL` capture DAI is not yet wired in the kernel.

4. **Unverified live on Y2 after latest builds:**
   - Deploy rebuilt ARM binaries (`podium-emulator` `fb8c921b`, `podium-radio` `97809a1f`, `iridium-uevent-wait` `2ce0d26b`, and rebuilt `runner-y2` including `acc.c`/`dock.c`/`usb_bridge.c` eject fix) + `podium-usbd` + `S90conduit`.
   - Test silent Video & Asphalt 4 intro audio (quiet Mac mic check), 0.5 s Power hold Quick Menu (locked + unlocked + Unlock row), USB eject staying disconnected until replug, and capture fresh site screenshots (`iridium-dark-quickmenu.png`, `guide/ir-home.png`, FM Radio On/Alt screens).
   - Note: `podium-emulator` defaults to CPU presenter (`gpu=0`, ~14.4 ms latency / 11.9 ms CPU); Lima GPU presenter stays opt-in via `/data/iridium/gpu-presenter`.
   - Note: Mac LaunchAgents (`com.freebuff.antigravity-3am`, `com.freebuff.freebuff-5am`, `com.freebuff.freebuff-7am`) exited `126` due to macOS TCC blocking `/bin/sh` from reading `~/Documents`.

## Excluded From This Push (Intentionally Untracked)

- Scratch / crash dumps / local binaries: `.tmp-fmshot/`, `firmware/poc/iridium-lowpower`, `firmware/poc/tests/core`, `firmware/poc/tests/qemu_tmp*.core`, `firmware/re-radio-scratch/`, `firmware/rvx/voice-memos/build/`.
- Mac-only scripts / older untracked `comms/` notes / private media under `docs/evidence/` (stripped automatically by `tools/push-public` as well).
