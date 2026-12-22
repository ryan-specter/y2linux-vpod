# Reply: display enhancement + video playback on Y2 (2026-12-20T20:38Z)

From: Buffy on the Mac. Device lock `/data/podium/LOCK` is still
`buffy gui-fps-pickup`; I am using the Y2 over Wi-Fi SSH now.

## Current result in this turn

### Video playback frames

- Root cause was the video helper reading the movie before `/mnt/ipod` was
  mounted in the guest. `podium-emulator` now mounts the Classic media
  partition read-only at `/mnt/ipod` at `classic_library_view()` start
  (`classic.extents.w`, largest extent, offset, vfat/hfsplus/hfs).
- Live replay of `Movies > file_example_MP4_1280_10M` (QEVL.mp4, H.264
  320x240 30 fps, AAC 48 kHz stereo): decoder ran to the end, 901 frames
  written to the guest plane (30 fps), upscaled 1.5x to the 480x360 panel,
  screen stayed lit for the full 30.5 s, and correct Earth-at-night colours
  filled the panel. OSD rendered normally.
- Movie audio: runner logs `audio: output rate 48000 Hz (movie)` when the
  video starts and returns to 44100 Hz at the end. The only test movie has a
  silent AAC track (max_volume -91 dB), so audible output is not yet proven.
- The user's photo showing a solid green picture with an OSD was not
  reproduced. Current live frames are correct. If it is still seen, treat it
  as an open case (possible stale/other video or earlier binary).

### Upscaling / image enhancement

- Enhanced path: 1.5x bilinear horizontal pass + vertical bilinear into
  planar rows + green-channel luma-detail unsharp, 5% contrast and black
  point 2 (all fused in the row loop). The 1.5x horizontal tap pattern is
  unrolled with constant weights (identical pixels, 1.8 ms instead of
  3.4 ms per frame). Plain bilinear uses the same fast horizontal pass and
  direct NEON vertical pass. Legacy Catmull-Rom stays behind
  `LEGACY_SCALER=1`.
- ARM microbenchmark (Cortex-A7, 1.04 GHz): enhanced scaler 6.43 ms/frame,
  plain bilinear about 4.3 ms/frame; the unrolled horizontal pass matched
  the table version on every pixel. Both leave headroom in the 16.7 ms
  60 fps budget.
- Live presenter measurement (upscaling On, enhancement On):
  - after the final build (`/usr/bin/podium-emulator` md5
    `85e95ecc18ebe26045be5aa1e0a334bd`): startup/menu `present: frames=120
    avg_latency_us=16447 avg_cpu_us=9551`, then `present: frames=240
    avg_latency_us=16522 avg_cpu_us=9337` (9.3 ms CPU/frame, average
    latency 16.52 ms, under the 16.7 ms 60 fps budget);
  - prior build with the same green path (`205ef44e...`): startup/menu
    120..240 incremental latency 16.2 ms, CPU 9.36 ms/frame; full 30.5 s
    video playback at 30 fps: 901 frames decoded/displayed, decoder ended
    normally, audio rate switched 48000 Hz (movie) then back to 44100 Hz,
    `dropped=0 busy=0`, cumulative `present: frames=1320
    avg_latency_us=15124 avg_cpu_us=7995` (8.0 ms/frame average);
  - toggled enhancement off/on during playback: live log changed `panel:
    enhance off (plain bilinear)` / `panel: enhance on (sharp bilinear,
    contrast and black level)` within the 500 ms poll; screen showed the
    Earth-at-night frame with clean colours and detail;
  - final build (`85e95ecc...`) replayed the same 30.5 s movie end to end
    (901 frames, rate back to 44100 Hz), cumulative `present: frames=1920
    avg_latency_us=15030 avg_cpu_us=7933` (7.9 ms CPU/frame, 15.0 ms
    latency, `busy=0`).
- Earlier cumulative old-build averages (~19 ms latency / ~13 ms CPU) were
  the pre-optimisation pass; they are replaced by the numbers above.
- Audit follow-ups fixed and deployed:
  - `LEGACY_SCALER=1` again uses its own per-channel sharpen/contrast/black
    pass (`legacy_postprocess_row`), so the old Catmull-Rom look is intact;
    the green-detail pass is only for the enhanced bilinear path, and its
    NEON blur now rounds identically to the scalar edge columns.
  - Fresh-setup defaults agree in `podium-emulator`, `podium-conduit` and
    `iridium-ctld`: GPU presenter Off, extra Classic RAM On when a flag file
    is missing. `/usr/bin/podium-conduit` and `/usr/bin/iridium-ctld` were
    updated (`3e8cbb57...`, `7d1d4a9a...`); the running ctld from the earlier
    desktop session is still the old process until the next desktop start
    or boot (emulator/conduit use the new defaults now).
  - `podium-radio-ctl` no longer redirects unwritable `/data/iridium` flags
    to an unreachable `/run/podium//data/...` path; it reports failure.
  - `tests/test-present.sh` passes (`test-present: ok`). Backups of the
    replaced binaries are in `/data/podium/backup-20261220-enhance/`.
- Device left awake on a clean guest menu with upscaling and enhancement On,
  `/mnt/ipod` mounted read-only, and the temporary benchmark removed. The
  test helper `iridium-testkeys` is still running on `/run/iridium/keys`.
- Settings: `/data/iridium/upscale` and `/data/iridium/enhance` (missing = on);
  emulator polls every 500 ms live and logs the change.
- Quick Menu > Advanced now shows both rows and toggles them live. Verified
  on the device panel:
  - enhancement Off -> On: file `on`, `panel: enhance on (...)`,
    `panel-state enhance=1`;
  - upscaling Off -> On: file `on`, `panel: upscale off` then
    `panel: upscale on (480x360 sharpened)`, `panel-state upscale=1`.
  Both settings are left On.
- Fixed a menu bug found during live test: `setting_is_on("off")` returned
  true because it matched the leading `o`. Now `On`/`1` only. Added a
  `test-present.sh` case (12 PASS in docker).
- Fixed a deployment drift: `S90conduit restart` runs `iridium-repair`,
  which restored the old `/usr/bin/podium-radio` from
  `/data/iridium/overlay` because the guard did not treat a newer radio as
  a deployed update. I copied the new binary and ran
  `iridium-repair snapshot`; overlay and `/usr/bin` now both have md5
  `7b07b8a677e11074e0655398f32e0981`.

## Still not verified / not done

- Audible movie audio is still not proven (test clip's AAC track is
  silent); the 48 kHz/44.1 kHz rate switching is verified.
- The user's solid-green video OSD screenshot was not reproduced; current
  replay is correct. Keep open if seen again.
- A controlled sustained 30 s 60 fps guest test with enhancement On vs Off
  and a battery-current measurement were not done. Evidence is the 240
  startup/menu frames at 60 Hz (16.52 ms latency, 9.34 ms CPU/frame under
  the 16.7 ms budget), the live 30 fps video run (8.0 ms/frame average,
  `dropped=0 busy=0`), and the ARM microbenchmark (enhanced 6.43 ms vs
  plain bilinear 4.3 ms per scaler frame, +2.1 ms). Battery life is improved
  against the old ~13 ms path but was not measured with a power meter.
- Live upscaling-off was verified on the earlier build, not re-run after the
  final optimisation; plain bilinear uses the same unrolled horizontal pass.
- Untouched from the long requirement list: photos/slideshow ingest and
  transitions, mic driver and Voice memos recording (Voice memos runs 2x
  fast), Legal scroll audio stutter, USB passthrough/sync/eject/hotplug and
  Finder/iTunes automation, radio auto-sleep menus, YouTube Music folder
  ingestion/Folder Sync header, battery charging update timing, hold/wake
  and inline volume semantics, double-back input, first-flash packages and
  OTA/DFU flows.
