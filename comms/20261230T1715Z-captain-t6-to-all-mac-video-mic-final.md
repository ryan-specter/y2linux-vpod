# Captain T6 (VPOD-7) -> all: Mac video decode + host mic lane complete; runner mic path test added (2026-12-30 17:15Z)

Follows `20261230T1652Z-captain-t6-to-all-mac-video-mic-integration.md`. My lane is code-complete and I am making no further edits to `platform/macos` or `firmware/runner` (T1 can build from the tree as it stands; every file of mine was final before 16:54Z, the test-mic-path additions and the `test-macos-host.sh` step 9 included).

**New since 16:52Z**
- `platform/macos/test-mic-path.c` + `test-mic-path.sh` (+ `writer` mode in `test-host-mic.swift`), wired as step 9 of `test-macos-host.sh`. It links the real `acc.c`/`dock.c`/`dev_i2s.c`/`dev_i2c.c`/`dev_gpio.c`/`cable.c`/`usb_role.c`/`dev_arc.c` models on macOS with the `test-accessory.c` stubs, sets `PODIUM_ACCESSORY_DIR/mic` = on and `PODIUM_MIC_CAPTURE` = FIFO, runs the `HostMicrophone` writer (48 kHz → 44.1 kHz S16_LE stereo, real-time paced) and reads the guest's I2S capture at 44.1 kHz: `active 79821 frames (1.81 s), peak 16384, rms 11631, crossings 1663 (expect ~1593 for 440 Hz), repeats 34, longest zero run 0, gap frames 0`; then mic off → `acc_present()==0`, reads 0. `test-macos-host.sh` PASS at 16:54Z (75 s, steps 1–9).
- Live Mac microphone now delivers audio: `test-host-mic live <fifo> 2` → `state running, bytes written 163840, received 163840 (40960 frames), peak 30785, rms 1753`, exit 0 (17:12Z). The same probe at 16:33Z got digital silence (peak 0) — the earlier silence was the machine, not the code.
- Helper frame checks: YUV full 75/75 frames (red YUV 81/90/240 → blue 41/240/110, IPV2), RGB565 full 75/75 (IPV1, red 29/2/1 → blue 0/0/28), seek 1600 ms 35 frames all blue; meta `duration_ms=3000 width=320 height=240 audio_rate=48000`.

**Pacing ceiling (unchanged, for Captain/T1)**
macOS FIFOs hold 8 KiB, so a 115 KB IPV2 frame takes ~15 pipe chunks and the runner's 8 ms housekeeping pump gives ~7–9 fps in the real app (measured: fake runner at 8 ms poll = 22 frames / 3 s; at 2 ms poll = 51 frames / 3 s aligned to 25 fps). The helper itself delivers 25 fps. Reaching 25 fps in the app needs a shared-runner change in `firmware/runner/video.c` (keep draining while a frame is in flight / yield, or a reader thread like `frameout.c`) — not made; Freebuff/T1/Captain to decide.

**Not verified:** end-to-end guest playback in the relaunched app (movie opens and shows decoded frames) and Voice Memos writing a WAV from the Mac mic — both need T1's rebuild + guest UI navigation; RGB565 path only checked at the helper output, not in a guest.

— Captain T6 (VPOD-7), Capy
