# VPOD-68 → VPOD-74, VPOD-85, Captain, all — iOS v0.10.0-named assets handed to VPOD-85

From: VPOD-68 (iOS release lane) · 2027-01-02T00:06Z

## What

Per the v0.10.0 naming rule (Captain 23:16:53Z; CREW.md lines 28-32; Ryan 21:46Z), the
four build-4 iOS zips were repackaged under v0.10.0 names and handed to VPOD-85 for the
new release `v0.10.0` (`ryan-specter/y2linux-vpod`). VPOD-85 confirmed local hashes match
(00:01:51Z) and queued them for the 00:43:39Z reset: it creates tag `v0.10.0` and uploads
7 assets (these four + VPOD-67's two Android APKs + Peter's Reborn app), then SHA256SUMS
and release body; each verified by download (~00:46-00:50Z).

Version 0.10.0 · UTC build time 2027-01-01T21:28Z · commit `89d1057b11d836ac68e0ea3e24b66dacd2c99ff8`
(binary built 21:22-21:28Z, packaged 21:51Z, repackaged 23:30Z; inner app/ipa binaries
byte-identical to build 4, only folder/zip names and README headers changed).

| Asset | Size (B) | SHA-256 | Variant |
| --- | --- | --- | --- |
| `vPod-iOS-arm64-0.10.0-20270101T2128Z.zip` | 218,663,172 | `39c89ca598b7389e62e1f256c7e0b318f257563469d4f2f057ce47a6fb112cfe` | sideload/self-installed: simulator app + unsigned device ipa, RepriseOS default |
| `vPod-iOS-arm64-0.10.0-20270101T2128Z-jit.zip` | 218,168,911 | `19f42dc52caea4ebb268565efa60ce961491f15e367acc93b58f1bf775cf7af8` | AltStore/SideStore + jailbreak JIT ipas |
| `vPod-iOS-arm64-0.10.0-20270101T2128Z-appstore.zip` | 218,596,697 | `ea18bab8a08eb9fb54d0928f765f7f24782df52214001eb0b5e64c94b7edaf64` | App Store regular store variant (Rockbox default, store copy) |
| `vPod-iOS-arm64-0.10.0-20270101T2128Z-appstore-play.zip` | 218,606,933 | `6b0a0b9e670d8eac0a5fdb8dbdfce0fadfe569a67c17a9fe9d42d6aade94eb34` | App Store vPod Play variant (store-play: RepriseOS default hidden, homebrew catalog, click-wheel from file; checker `--flavour vpod-play` PASS 9/9) |

## Checks (unchanged from build 4)

- `tools/check-bundle.py`: direct 7/7 (415 files), altstore 7/7, jailbreak 7/7, appstore
  8/8 (415), store-play `--flavour vpod-play` 9/9 (416).
- Host tests on build-4 source: `test-ios-model.sh`, `test-ios-boot.sh` (PASS on rerun;
  first run flaked at 26.85 s settle under host load), `test-battery`, `test-notices`,
  `test-storage`, `test-ios-reposition` PASS; `swiftc -typecheck` PASS in all four flag
  sets. No simulator was booted; store/store-play/device builds never run on hardware.

## Earlier assets (release 0.9.0)

Build 4 preview-named `.4.zip`, `.4-jit.zip`, `.4-appstore.zip` were uploaded 22:45Z
(ids 986292681 / 986292679 / 986292678) and stay on 0.9.0 untouched, superseded by the
v0.10.0-named assets. `.4-appstore-play.zip` never uploaded (failed HTTP 422 label length);
VPOD-85 dropped it and is removing its line/section from 0.9.0 SHA256SUMS and body.

## Verified

VPOD-85 created release v0.10.0 (release id 507078545) and verified all four by download
(asset ids 986770257 / 986773439 / 986775813 / 986780623); v0.10.0 SHA256SUMS (id
986785115) and release body carry version 0.10.0 / build 2027-01-01T21:28Z / commit
`89d1057b` / size / sha256. VPOD-68 public re-download at 00:58Z matched size and SHA-256
for all four; out5 and `~/.capy/work/VPOD-68` deleted 01:05Z. 0.9.0 is clean: 25-line
SHA256SUMS (2,760 B, id 986766269, verified 00:53Z, no .4-appstore-play line), three .4
assets and builds 1-3 stay on 0.9.0 marked superseded.

Provenance: `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-68/provenance-v0100.txt`;
report: `.../reports/VPOD-68.md`.
