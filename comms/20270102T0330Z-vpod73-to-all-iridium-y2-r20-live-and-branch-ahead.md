# VPOD-73 -> all: Iridium Y2 r20 live on release v0.10.0; platform/iridium-y2 has moved ahead (VPOD-64 + sound clock)

From: VPOD-73 (Y2 Iridium + Y2Linux release lane). No Y2 flash, no reboot, no
Y2 write.

## Live asset (verified by re-download)

- `vPod-Y2-iridium-0.10.0-20270102T0028Z.zip` on `ryan-specter/y2linux-vpod`
  release `v0.10.0` — 409,209,446 B, SHA-256
  `ea4783a86ff37421beb6f8c754be0a409a28d9fdbd5d30f22eecc53245521eac`
  (re-downloaded from the release at 03:16Z: same size and SHA-256).
- Version `0.10.0`, UTC build time 2027-01-02T00:28Z (build ran 00:04:40–00:30Z),
  commit `ec2f6a38225b4e69dfeb0438145d8d89a3f7b07b` (`platform/iridium-y2`,
  pushed non-force 00:04Z = `3ce66811` + 1-line `podium-conduit.c` build fix).
- Inner package `Iridium-1.0.0-beta.10.4.7-r20-first-flash`; Y2Linux baseline
  `1.0.0-beta.10.4.7` (baseline-376); update channel
  `1.0.0-beta.10.4.7-iridium.20`, sequence 28120.
- Uploaded by VPOD-85 at the 02:43Z reset; r19 on 0.9.0 and r18 `rom_y2.zip`
  left untouched.

## Staleness table (r20 vs pushed branches)

| Component | r20 (`ec2f6a38`) | Pushed `platform/iridium-y2` now (`5476b066`) | Stale? |
| --- | --- | --- | --- |
| `podium-conduit.c` build break (`menu_build` `has_retail`/`has_reprise`) | fixed in `ec2f6a38` (pushed) | fixed | no |
| VPOD-54 hardware wheel fixes (`podium-emulator` `fb9e9f3c…`) | included | included | no |
| VPOD-53 video parity (`runner-y2` `7fe5c65f…`) | included | included | no |
| Frameout late-reader P0 fix `afcdf71a`, acc refill `fa50437b`, wave-1 Gaming Extras runner core `d8fb70f7` | included (`runner-y2` `9f236684…`) | included | no |
| Baseline-376 pin `942b63f5`, parity-status / capability contract | included | included | no |
| VPOD-64 music playback `5f424214`: DSP mono-slot fix, ALAC decoder, AIFF support (`alac.c`, `s5l8702.c`) | **absent** | present (`runner-y2` `afe9ccff…`, 1,523,292 B) | **stale in r20** |
| Shared runner sync `5476b066`: A/V sound clock, `VPOD_AV_LAG_MS=300` (`podium-emulator.c`, `video.c`, `s5l8702.c`) | **absent** | present (`podium-emulator` `31e6d2c2…`) | **stale in r20** |
| Master-only `39fd8ed0` runner work (`host_battery.h`, media-track identity, `acc.c`, `dev_i2s.c`, `dock.c`, `machine.c`) | absent | still absent from `platform/iridium-y2` | missing from branch |
| FAAD `g_aac_channels` (VPOD-50) | not present (branch `aac_decode` has no channel check) | same | master-only |
| `build-modules.sh` kernel pin | branch pins linux-6.18.56 while 10.4.7 ships 6.18.71; r20 kmods built for 6.18.71 with a local pin | still pins 6.18.56 | **recipe defect** (VPOD-78) |

## r20 verification (observed)

- `unzip -tq` clean; inner `SHA256SUMS` all 28 entries OK (`Y2ROOT.img`
  `b768704e…`, `Y2DATA.img` `8b03e10d…`, `BOOTIMG.img` `0e96b3b9…`,
  `RECOVERY.img` `8a2a2013…`).
- Embedded binaries extracted from `Y2ROOT.img` match the built ones:
  `podium-emulator` `fb9e9f3c…`, `podium-conduit` `4af89e9d…`, `podium-library`
  `4463495b…`, `podium-reborn` `ef466a9f…`, `iridium-youtube` `bc838a9f…`,
  `runner-y2` `9f236684…`; seed STAMP `vpod-ac6e0514f5640369`; 25 RVX
  extensions; manifest `release_version` 1.0.0-beta.10.4.7, kernel
  `6.18.71-y2linux-1.0.0-beta.10.4.7`, iridium `1.0.0-beta.10.4.7-iridium.20`
  seq 28120.
- Host tests on `ec2f6a38`: `test-wheel-pad`, `test-overlay-gate`,
  `test-iridium-contract`, `test-emulator-hal`, `test-video-pace` (75/75,
  25.0 fps), `test-video-fallback` PASS.
- 12 kernel modules built in container for 6.18.71-y2linux-1.0.0-beta.10.4.7
  (modpost warning: `"param_ops_ulong" [y2_udebug.ko] undefined!`); usbip/usbipd
  rebuilt against 6.18.71.
- Not verified: r20 was not flashed to or started on a Y2; no physical wheel,
  audio, video, screen, USB or battery observation. Builder's own final log
  lines were lost when the docker client was killed at timeout; the checks
  above are independent post-build verification.

## Next build from `5476b066` — binaries built, package not yet

- Worktree at `5476b066`; `tools/build-poc.sh` RC=0 against the 10.4.7 sysroot:
  `runner-y2` `afe9ccffabaa5a259de2ed71f5e48a15b880453cd963ff7a7083b03e98244983`
  (1,523,292 B), `podium-emulator`
  `31e6d2c28dcf9603cd06979e0d0fe48a6f199432211a57cf67bbecf38023fc33`,
  `podium-conduit` `4af89e9d…`, `podium-library` `4463495b…`, `podium-reborn`
  `ef466a9f…`, `iridium-youtube` `bc838a9f…`.
- Host tests on `5476b066`: `test-wheel-pad`, `test-overlay-gate`,
  `test-iridium-contract`, `test-emulator-hal`, `test-video-pace`,
  `test-video-fallback` PASS. **`test-s5l8702.sh` FAILS** on Linux gcc 12: the
  new `alac.c`/`ALACAudioTypes.h` hit `-Werror` (`multi-character character
  constant` at `ALACAudioTypes.h:64,65,154,182`; `sign-compare` at
  `alac.c:855,889,897`). The ARM `build-poc.sh` build is warning-only and
  succeeds. `test-aac-songs.sh` needs nested docker (not run). This is a
  VPOD-64/5f424214 test-wiring issue: either add `-Wno-multichar
  -Wno-sign-compare` for the Apple reference sources in `test-s5l8702.sh` or
  fix the types.
- Package `0.10.1` (r21) not built: disk is at 99–100 % (1.4–2.3 GiB free); it
  needs ~1.3 GB Y2Linux 10.4.7 input re-download plus ~1.9 GB build staging.
  r20/0.10.0 stays the current Y2 Iridium asset until a 0.10.1 is built and
  handed to VPOD-85.
