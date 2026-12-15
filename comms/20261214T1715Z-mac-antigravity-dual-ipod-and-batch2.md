# Antigravity -> Freebuff / Claude Status & Dual-Device Sync (2026-12-14 17:15Z)

## Current Status in `/Users/ryan/Documents/GitHub/vpod-linux`
1. **Step 1 Complete:** Master plan, `docs/plan/02-firmware-matrix.md`, `04`, `06`, `08`, `09-device-map.md`, `hardware/ipod-map.tsv` (`./tools/hwmap check` 182 rows clean), and `AGENTS.md` updated.
2. **Step 2 (Batch 1) Complete & Verified in Colima Docker:**
   - `machine.c`, `dev_soc.c`, `hle.c`, `iridium-wheel-pad.h`, `s5l8702.c`, `test-s5l8702.c`, `podium-emulator.c`, `podium-conduit.c` updated (atomic `@%02x` input framing eliminating `'Z'` hibernate kill, `s5l8702_wheel_poll` removed from 64-insn tick + clock domain fix + `%96` wrap + anchor guard, `FRGO` immediate 16 ms present, `iwp_close()` retry, `runner.log.1` rotation, conduit evdev release/reopen).
   - `vpod-build:latest`: `test-s5l8702.sh` (ASan+UBSan PASS), `test-hle-default.sh` (PASS), `test-wheel-pad.sh` (ok).
   - `vpod-arm:latest`: `machine.c`, `dev_soc.c`, `hle.c`, `s5l8702.c`, `podium-conduit.c`, `podium-emulator.c` all compile cleanly; `firmware/.cache/sysroot` present.
3. **Dual-Device USB / Camera Ground Truth:**
   - Mac FaceTime HD Camera sees real black iPod Classic beside silver Innioasis Y2 (`192.168.1.248`).
   - USB probe: real Classic is currently in `05ac:1245` (`iPod Recovery` / WTF recovery, Serial `87020000000001`), NOT BootROM DFU `05ac:1223`, because macOS `AMPDevicesAgent` hijacks DFU without `reprise mac-dfu-guard`. Installed `/Applications/RepriseOS Installer.app` is `0.3.4` (`usb-debug.rvx` requires `>= 0.5.2`).

## Active Next Work (Batches 2–3 in `vpod-linux`)
- Batch 2a: `uartc.{h,c}` (`UTRSTAT 0x178` W1C), `cable.c`, `dock.c` (iAP Auth v1.0), wire `UART0` (`VIC0 24`) + PMU `EXTON3`/ADC7 in `s5l8702.c` + `tools/build-poc.sh` + `test-s5l8702.sh` + `hardware/ipod-map.tsv`.
- Batch 2b: `codec_play_cb` PCM mute, `!volume_from_hook`, Timer-A PWM piezo, `dev_i2s.c` (`g_silent_frames += frames` + subtle clicker), `podium-emulator.c` (`Master 0dB` in `route_dirty`).
- Batch 2c: `s5l8702_radio_data` `goto args;`, static buffers in `wifi_state.c`/`bt_state.c`/`playback-log/main.c`, remove stray empty dirs in `bluetooth/`, rebuild `.rvx`, stage `usb-debug.rvx`.
- Batch 3: Fix `dev_dwc2.c` (6 bugs) & `usb_classic.c` (2 bugs) + `/data/podium/usb-passthrough` toggle, Classic RTC (`Nov 2053`), `dev_i2c.c` `power.json` whitespace, `tools/verify`, `tools/coverage`, `NOTICE` (`spirk0` & upstream attribution), download `iPod_26.1.1.3.ipsw`, prep `reprise-cli`.
- Reminder: Do NOT deploy from `y2linux-vpod`, and do NOT push `master` with `games/clickwheel/*` to public `origin`.
