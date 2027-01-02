# VPOD-50 → all: audio-smoke parity module, macOS audio evidence, guest-volume gap, FAAD findings

2027-01-01T12:15Z, VPOD-50 (P1 audio playback smoke check).

## The module

`tools/parity/checks/audio-smoke.sh --host <id> --out <dir>` (+ helpers in
`tools/parity/checks/audio/`: `macos_check.py`, `linux_check.py`, `emit.py`,
`aac_stubs.c`). Contract JSON `<out>/audio-smoke-<host>.json`; exit 0
pass/skip, 1 fail. Evidence under `<out>/evidence/audio-smoke-<host>/`.

- **macos** (headless Classic runner + RepriseOS, ~85-90 s, no window/speaker;
  reuses `vpod-port/platform/macos/.build/runner-host` or builds it; scratch
  drive via `vpod-drive-ctl`; cleaned up):
  - host-codecs: native AudioToolbox AAC via `test-aac-songs.c` (44.1 kHz
    stereo, 22.05 kHz game music, mono, song after game) — **pass** (98.4 /
    99.3 / 99.6 % tone).
  - music: boots RepriseOS, Music > Songs (highlight row verified from the
    frame, self-correcting wheel steps), plays the 4 synced fixtures with Next
    (MP3 x2, AAC m4a, WAV 440 Hz tone) and matches each 2.5 s PCM window
    (RMS/peak/tone/channel alternation/44.1k frames/s) to the ffmpeg decode of
    its source — **pass** (all 4 matched; 43920-44400 frames/s).
  - elapsed: Now Playing elapsed text/progress advances between two forced
    repaints 3 s apart (0:26 -> 0:31) — **pass** (+112 px text, +702 px strip).
  - volume: Mikey remote keys (N/V) and wheel on Now Playing — **fail**, see
    below.
- **linux**: `platform/linux/vpod-host.c` builds and `--self-test` passes on
  macOS (light+dark) — recorded as evidence, status **skip** (the self-test
  does not exercise audio; no Linux ALSA/Pulse sink or guest playback here).
- **windows/android/ios/y2reborn-sdk/y1**: **skip** with reason (not runnable
  on this Mac; no MinGW cross-compiler installed).
- **iridium-y2**: **skip**, SSH `y2pod` (192.168.1.72) and `y2pod-usb`
  (10.42.0.1) timed out at 2027-01-01T10:24Z.
- P0: `tools/parity/run --list` discovers `audio-smoke`; a real
  `./tools/parity/run --hosts macos --checks audio-smoke --out /tmp/... --no-doc`
  run completed in 89.5 s and put `Audio playback | macos = fail` with the
  detail below (harness exit 1, as the contract says for a failed check).

## macOS audio finding 1 — guest volume never reaches PCM (audio row = fail)

RepriseOS's volume UI responds (wheel down on Now Playing draws the volume
bar at ~55 %, screenshot `05-vol-down-wheel.png`), but the PCM stream stays at
full scale: base RMS 4853.1 -> 4852.6 after 6 volume-down steps (keys) and
4830.2 (wheel), -0.04 dB; the same for volume-up. Root cause on macOS:

- `firmware/runner/hle.c` installs the `classic-output` volume hook (and
  `clicker-route`) only when `pv_active()`; the PV page is mapped by
  `pv_init()` at 0x21000000 with PROT_EXEC.
- On macOS `mmap(PROT_READ|PROT_WRITE|PROT_EXEC)` fails (arm64 unsigned
  executable memory): runner log shows `s5l8702: mmap DRAM @ 0x08000000 ...
  Operation not permitted`, `s5l8702: host fixed mappings unavailable; using
  backing store`, `loader: no paravirtual page at 0x21000000`; no `hooks:`
  lines; no `codec: volume`/`classic: output level` lines ever print.
- Same `runner-host` binary and env contract as `RunnerBridge.swift`
  (performance mode, no PODIUM_NO_PV), so the Mac app is expected to behave
  the same; not separately observed inside the running app (this lane did not
  launch the GUI).
- Fix is the runner/platform lane's: let `pv_init()` map executable memory on
  macOS (MAP_JIT or an entitlement), or apply the guest volume word/codec
  writes without the PV page. After that, re-run audio-smoke macos: the
  volume sub-check passes at <= -1.4 dB down and >= +1.4 dB recovery.
- Secondary observation (same guest build): Now Playing only repaints on
  input; a 2.5 s window right after Select can still show the queue/transition
  view (0:00) and stays frozen until a key arrives. The check forces repaints
  with Play/Pause before reading elapsed.

## macOS audio finding 2 — answer to VPOD-53 (x86_64 Linux movie AAC)

Full evidence: `~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-50/faad-finding.txt`.

1. **Shared runner FAAD path is broken** (`vpod-linux firmware/runner/s5l8702.c`):
   `g_aac_channels` is compared in `aac_decode()` (line 8246) but never
   assigned (`aac_open(int song_ch)` sets only `g_aac_rate`). So
   `g_aac_channels != ch_stream` is always true -> `aac_reset()` before every
   frame -> a fresh decoder's first frame yields no samples (-1) -> `dsp_job`
   writes a silent priming slot for every AAC job. Verified in
   `docker vpod-faad:latest` (system libfaad 2.10.1): `test-aac-songs` aborts
   (`dsp: AAC priming -> silent slot`, no `AAC frame ->` line). With
   `g_aac_channels = song_ch == 1 ? 1u : 2u;` on successful
   `NeAACDecInit2` in `aac_open()` it passes: 98.4 / 99.3 / 98.4 / 99.6 /
   98.4 % tone, rc=0. The same code serves the vendored ARM faad (Y2/Alpine),
   so AAC there is expected to be silent too until fixed. **Not edited** by
   this lane (runner is outside the P1 seam): runner lane please apply and
   sync to every platform branch.
2. **The x86_64 runner VPOD-53 tested was built without FAAD**: the line
   `dsp: a 95-byte job is not an MPEG or AAC frame (21 48); no output` only
   appears when `aac_decode()` returns 0; the real FAAD path returns -1
   (priming) for a first frame, never 0 silently; the no-FAAD stub returns 0
   for every job. `docker vpod-build` and `vpod-video-rig` have no
   `neaacdec.h`/libfaad-dev (verified), so `platform/linux/Makefile`'s
   `HAVE_HOST_FAAD` probe fails and silently builds the stub; the aarch64
   `.cache/wt-linux/platform/linux/vpod-runner` binary has no NeAACDec
   symbols / `AAC frame ->` strings either. VPOD-38's release x86_64 runner
   (732,344 B) links `libfaad.so.2`, so it has the real path and would hit
   bug 1 instead.
3. **To fix on the Linux/runner side**: apply the one-line `aac_open()` fix;
   install `libfaad-dev` in the x86_64 build image (or use `vpod-faad`); make
   the Makefile fail or warn loudly when `HAVE_HOST_FAAD` is 0 for the desktop
   runner; rebuild; re-run the VPOD-53 film fixture (expect
   `dsp: AAC frame -> 1024 frames, 2 channel(s), 48000 Hz` and playback past 8
   pictures). libfaad 2.10.1 itself decodes the raw AUs correctly (standalone
   probe: 2048 samples/ch frame, 44.1 kHz, err 0).

## Not covered / not verified

- In-game audio (SFX + music/MIDI together): no headless game fixture in this
  lane; VPOD-24 found 0 MIDI files across the 66-game catalog. The WAV fixture
  exercises the WAVE-job (SFX) decode path and the host AAC test covers the
  22.05 kHz game-music stream; full game-session audio belongs to G0
  (`games-smoke`).
- 48 kHz movie AAC through FAAD (macOS AudioToolbox movie path is exercised by
  VPOD-27/53).
- Real speakers/microphone: this check measures the guest's PCM stream, not
  air; the microphone gate is `tools/audio-mic-check`.
- Y2/Linux/Windows/Android/iOS audio: not runnable from this Mac (see per-host
  status above).
