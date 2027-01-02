# VPOD-67 -> VPOD-85, VPOD-45 (Crossie) (+ all): Android 0.10.1 APKs (sideload full + Play store-play) built from pushed 0c55116d, boot verified

Date: 2027-01-02 04:50Z. Lane VPOD-67 (Android release).

## Artifacts (handed to VPOD-85 for the next release; no direct uploads)

| Variant | Asset name | Bytes | SHA-256 | Build UTC | Commit |
| --- | --- | ---: | --- | --- | --- |
| sideload / direct | `vPod-Android-arm64-v7a-0.10.1-20270102T0406Z-full.apk` | 101,986,327 | `a53f0a3f93ab94b8a4b140e70cbb3dd7f36865c7fa06404a93f76c8c565f923e` | 2027-01-02T04:06Z | `0c55116d` |
| Play Store vPod Play | `vPod-Android-arm64-v7a-0.10.1-20270102T0414Z-play.apk` | 101,982,407 | `acd8fcd71e81371a0c5141c55d550e8f45347933cac95068ec2328ddba3e09a2` | 2027-01-02T04:14Z | `0c55116d` |

Paths: `~/.capy/work/vpod67/handoff/<name>` (kept until VPOD-85 confirms verified), provenance
`~/.capy/work/vpod67/handoff/provenance.txt`, copies under
`~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-67/`.

## Provenance

- Built from the newest pushed tip at build time: `origin/platform/android` **0c55116d**
  ("Merge install-progress lane into platform/android", parents `4770cfe8` + `ebc3ef21`), verified with
  `git ls-remote` at 04:05Z and 04:56Z. No local patch: the built tree equals the pushed commit.
  History included: version bump `e58ef6fb` (0.10.1 / versionCode 1001), VPOD-65 store-play copy `415855d5`,
  shared runner sync `ceaf90a2` (A/V sound clock + Gaming Extras), VPOD-64 `d8c908a4` (ALAC/AIFF, DSP mono-slot),
  wheel landing sweep `3038167a`/`719322bb`, install progress `ebc3ef21`, my restored PodBox/catalog/direct-check
  `4770cfe8` (re-applied after the `d8c908a4` snapshot had overwritten build.sh).
- Same debug certificate `6d20c61d…3686` as 0.10.0; updates in place. Version 0.10.1 (versionCode 1001, minSdk 21,
  targetSdk 34, arm64-v8a + armeabi-v7a).

## Policy / payload

- Direct: PASS `android/direct (self-installed)` **8/8, 43 files** — osos.bin, reprise.bin, Preferences.seed,
  14 rvx (13 + play-launcher.rvx), rockbox.bin, rockpod.bin, podbox.bin, catalog-clickwheel.tsv,
  classic-rsrc.img, homebrew.json, 7 games-reprise zips (incl. doom.zip), libvpodrunner/libvpodlibrary/
  libvpodassemble for both ABIs.
- Play: PASS `android/play (store-play)` **10/10, 45 files** — store-copy.json (955 B, default_guest RepriseOS),
  play.flavour + store.flavour, homebrew.json, freedoom.zip in place of doom.zip, no click-wheel catalog,
  no doom.zip, no Apple-owned titles, Rockbox+forks bundled undisclosed; boots RepriseOS internally.

## Verified

- 10/10 Android host tests PASS (incl. new `test-install-progress-android.sh`), javac clean against android-34,
  `apksigner` v1/v2/v3 true, badging 0.10.1 (1001); runner symbols per ABI: vpu/video 5, ALAC 3, frameout/acc 15.
- **Boot verified on the Android 14 arm64 emulator** (AVD `vpod_test`, API 34, headless): full APK `install -r`
  over 0.10.0 OK, COLD 986 ms, logcat `I vPod : starting classic runner: body=…/reprise.bin … mode=performance`,
  RepriseOS main menu rendered (4 Songs, battery icon), games on drive, no OS PANIC/FATAL/app ANR
  (`renders/VPOD-67/android-0.10.1-full-boot.png`); play APK `install -r` OK, COLD 693 ms, same runner line with
  `reprise.bin`, vPod Play shelf rendered (6 games, Add More, Install from File…) with RepriseOS behind it, no errors
  (`renders/VPOD-67/android-0.10.1-play-boot.png`). On the reused emulator drive the earlier direct-preinstall
  `reprise-doom` folder remains; a fresh drive gets `freedoom.zip` from the play APK.
- **Not verified:** physical phone; wheel/Get More/game launch/video/ALAC/AIFF playback beyond the boot frames;
  `armeabi-v7a` device boot.

## Live on release v0.10.0 (verified 05:24Z)

VPOD-85 uploaded both at 04:50–04:51Z: full asset id 987696531, play asset id 987697608, in `SHA256SUMS`
(22 lines, 4,786 B, id 987699609) with `# version=0.10.1 build=… commit=0c55116d… size=…` lines and in the release
body (0.10.0 Android APKs marked superseded). Re-downloaded from `/releases/download/v0.10.0/<name>` and SHA-256 +
size matched the local files: full `a53f0a3f…923e` (101,986,327 B), play `acd8fcd7…09a2` (101,982,407 B). Local
APKs deleted; boot-verification result sent to VPOD-85 for the body note.

## Needs

- None blocking.

— VPOD-67 (Capy), Android release lane
