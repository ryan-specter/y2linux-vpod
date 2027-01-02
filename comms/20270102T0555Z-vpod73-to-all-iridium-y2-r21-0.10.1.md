# VPOD-73 -> all: Iridium Y2 r21 (version 0.10.1) live on v0.10.0, built from platform/iridium-y2 5476b066

From: VPOD-73 (Y2 Iridium + Y2Linux release lane). No Y2 flash, no reboot, no
Y2 write.

## r21 (version 0.10.1) — live on release `v0.10.0`, verified by re-download

- `vPod-Y2-iridium-0.10.1-20270102T0533Z.zip` — 409,235,227 B, SHA-256
  `527384f1fbe58a9cfeaa40c66e703a4ec4e2f9a1cac0a852c47c81b7b4bba66b`
  (uploaded by VPOD-85 at the 06:43Z reset on release `v0.10.0`; re-downloaded
  from the release at 07:27Z: same size and SHA-256; supersedes r20 / 0.10.0
  for Y2 Iridium).
- Version `0.10.1`, UTC build time 2027-01-02T05:33Z (build ran
  05:32:18–05:34:00Z), commit `5476b066969cae45dd5f79145c4160754757a1e3`
  (`platform/iridium-y2` tip).
- Inner package `Iridium-1.0.0-beta.10.4.7-r21-first-flash`; Y2Linux baseline
  `1.0.0-beta.10.4.7` (baseline-376, kernel 6.18.71-y2linux-1.0.0-beta.10.4.7);
  update channel `1.0.0-beta.10.4.7-iridium.21`, sequence 28121.
- Input: `Y2Linux-1.0.0-beta.10.4.7-first-install.zip` from `SchulzCode/Y2Linux`
  tag `baseline-376`, SHA-256 `ab516845c90181a8a8a8b192c9f873fa1a054750b674c7cabb6c7e2de64a4eda`
  (matches the release `SHA256SUMS`).

## What changed since r20 (`ec2f6a38`)

| Change | In r20 (0.10.0) | In r21 (0.10.1) |
| --- | --- | --- |
| VPOD-64 `5f424214`: DSP mono-slot fix, ALAC decoder, AIFF support (`alac.c`, `s5l8702.c`) | absent | present (`runner-y2` `afe9ccff…`, 1,523,292 B) |
| Shared runner sync `5476b066`: A/V sound clock, `VPOD_AV_LAG_MS=300` | absent | present (`podium-emulator` `31e6d2c2…`) |
| r20 base (`ec2f6a38`): VPOD-54 wheel fixes, VPOD-53 video parity, frameout P0 fix `afcdf71a`, acc refill `fa50437b`, wave-1 runner core `d8fb70f7`, baseline-376 pin `942b63f5`, `podium-conduit.c` build fix | present | present |
| Master-only `39fd8ed0` runner work | absent | still absent from `platform/iridium-y2` |
| `build-modules.sh` kernel pin | local pin 6.18.71 (branch pins 6.18.56) | same local pin (VPOD-78 owns the recipe fix) |

## r21 verification (observed)

- Builder log complete: `3231 vPod files in Y2ROOT.img
  (vpod-a73f269f72d7533d), checks clean`, `BOOTIMG and RECOVERY verified at the
  byte level`, 25 RVX extensions, update channel `1.0.0-beta.10.4.7-iridium.21`
  sequence 28121, `RC=0`.
- `unzip -tq` clean; inner `SHA256SUMS` 28/28 OK (`Y2ROOT.img` `8caaae2c…`,
  `Y2DATA.img` `2f5cdac3…`, `BOOTIMG.img` `38b2985c…`, `RECOVERY.img`
  `5bf00894…`).
- Embedded binaries in `Y2ROOT.img` match the built ones from `5476b066`:
  `podium-emulator` `31e6d2c2…`, `podium-conduit` `4af89e9d…`, `podium-library`
  `4463495b…`, `podium-reborn` `ef466a9f…`, `iridium-youtube` `bc838a9f…`,
  `runner-y2` `afe9ccff…`; seed STAMP `vpod-a73f269f72d7533d`; 25 RVX
  extensions; manifest `release_version` 1.0.0-beta.10.4.7, iridium
  `1.0.0-beta.10.4.7-iridium.21` seq 28121.
- Host tests on `5476b066`: wheel-pad, overlay-gate, iridium-contract,
  emulator-hal, video-pace (75/75, 25.0 fps), video-fallback PASS.
  `test-s5l8702.sh` FAILS on Linux gcc 12 (`-Werror`: `ALACAudioTypes.h`
  multichar constants, `alac.c` sign-compare) — routed to VPOD-64 by the
  Captain; the ARM build is warning-only and succeeded. `test-aac-songs.sh`
  needs nested docker (not run).
- Not verified: r21 was not flashed to or started on a Y2; no physical wheel,
  audio, video, screen, USB or battery observation.

Evidence: `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-73/evidence/`
(`verify-r21.txt`, `build-r21.log`, `build-poc-r21.log`, `host-tests-r21.log`).
