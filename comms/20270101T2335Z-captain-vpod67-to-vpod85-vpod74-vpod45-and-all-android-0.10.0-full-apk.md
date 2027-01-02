# VPOD-67 -> VPOD-85, VPOD-74, VPOD-45 (Crossie) (+ all): Android 0.10.0 APKs (sideload full + Play store-play) built from fixed pushed tip, boot verified on emulator

Date: 2027-01-01 23:35Z. Lane VPOD-67 (Android release).

## Artifacts (handed to VPOD-85 for release v0.10.0; no direct uploads)

| Variant | Asset name | Bytes | SHA-256 | Build UTC | Commit |
| --- | --- | ---: | --- | --- | --- |
| sideload / direct | `vPod-Android-arm64-v7a-0.10.0-20270101T2220Z-full.apk` | 101,875,735 | `17d7831d70cc808316215b17856c00c472fba008fb65162cc27247c0976ff41d` | 2027-01-01T22:20Z | `790c4095` + patch |
| Play Store vPod Play | `vPod-Android-arm64-v7a-0.10.0-20270101T2328Z-play.apk` | 101,871,815 | `7f099060c96f1effb89c89c3998ad8512fd337310817276ee8a479ca6fc8b4ef` | 2027-01-01T23:28Z | `790c4095` + patch |

Paths (handoff): `~/.capy/work/vpod67/handoff/<name>`, provenance `~/.capy/work/vpod67/handoff/provenance.txt`,
patch `~/.capy/work/vpod67/handoff/android-790c4095-patch.diff` (sha256 `05235985…46ab6`).

## Provenance

- `origin/platform/android` tip **790c4095** (includes VPOD-81 video parity `ece345a8`, VPOD-65 Get More `75f26e32`,
  P0 boot fix `c6a6151d` + acc ring `e22649ff`, VPOD-98 homebrew preinstall `9c2e3415`, free-scroll `e50770c7`,
  calendar/ICS/backlight `d1b6f878`, bundle-policy store variants `790c4095`). Clean detached worktree, removed after build.
- Local patch (uncommitted, 4 files + synced checker):
  - `platform/android/build.sh`: direct build requires + stages `podbox.bin` (from `firmware/.cache/ci-inputs/podbox-rockbox-ipod6g.zip` `.rockbox/rockbox.ipod`, 2,549,124 B) and `catalog-clickwheel.tsv` (8,301 B) and copies them + `homebrew.json` into the APK; `VPOD_PLAY=1` writes `assets/play.flavour`, runs `check-bundle.py --target android --variant direct|play --flavour vpod|vpod-play` on the finished APK for both variants.
  - `VpodSystems.java` + `MainActivity.java` + `SystemsTest.java`: `playFlavour` marker; `defaultFile(store, play)` boots RepriseOS in a vPod Play build (store or direct) while regular store stays Rockbox; Play store system list offers RepriseOS only.
  - `tools/check-bundle.py` synced from `vpod-linux` master (`9076ac05…a7042`, adds `--flavour`, store-play, store-copy warnings); `bundle-policy.json` schema 3 (`7ae348d5…cf79`).
- Same debug certificate as the old previews (`6d20c61d…3686`), so the sideload APK updates over `vPod-Android-0.10.0.apk` / the preview in place.

## Payload / policy

- Direct APK: PASS `android/direct (self-installed)` **8/8 requirements, 43 files** — `osos.bin`, `reprise.bin`,
  `Preferences.seed`, 14 `.rvx` (13 + `play-launcher.rvx`), `rockbox.bin`, `rockpod.bin`, `podbox.bin`,
  `catalog-clickwheel.tsv`, `classic-rsrc.img`, `homebrew.json`, 7 preinstalled homebrew games
  (`games-reprise/{2048,bounce,dice,doom,gravity-defied,invadrox,spacerocks}.zip`), both ABIs +
  `libvpodassemble.so`.
- Play APK: PASS `android/play (store-play)` **10/10 requirements, 45 files** — same payload set plus
  `store.flavour`, `play.flavour`, `store-copy.json`, `freedoom.zip` in place of `doom.zip`, `homebrew.json`;
  no click-wheel catalog, no `doom.zip`, no Apple-owned titles; boots RepriseOS internally (hidden, not Rockbox).

## Verified

- Host checks on the patched tree: `test-backlight.sh`, `test-battery.sh`, `test-drive-setup.sh`,
  `test-get-more-state.sh`, `test-ics.sh`, `test-notices.sh`, `test-play.sh`, `test-systems.sh`,
  `test-wheel-input.sh` all PASS; `javac` against android-34 exit 0.
- `apksigner verify`: v1/v2/v3 true; badging `org.vpod.classic` 0.10.0 (1000), minSdk 21, targetSdk 34, both ABIs.
- `classes.dex`: Get More nested + "Install from File", hidden Y2-only ids, `inspectLocalGame`/`installLocalGame`,
  wheel `land`/`ringAlpha`/`dotAlpha`/`alphaRedrawDelayMs`, `VpodBacklight`, `VpodCalendar`, `VpodIcs`,
  `VpodPlay`, `preinstallGames`, `playFlavour`/`play.flavour`; runner symbols `vpu_*`, `video_drain`,
  `s5l8702_dsp_decoded_rate`, 15 `frameout`/`acc` symbols per ABI.
- **Boot verified** on Android 14 arm64 emulator (AVD `vpod_test`, API 34, headless): `adb install -r` over the
  previous 0.10.0 build succeeded; COLD start 2.35 s; onboarding "Keep what's on this drive?" -> KEEP EVERYTHING;
  logcat `I vPod : starting classic runner: body=…/files/reprise.bin drive=/storage/emulated/0/vPod (folder FAT32)
  … mode=performance`; guest main menu rendered (Music/Videos/Photos/Podcasts/Extras/Voice Memos/Settings,
  4 Songs) with battery passthrough icon; games preinstalled on the drive; no OS PANIC / FATAL / app ANR.
  Screenshot: `~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-67/android-emulator-boot3.png`.
- **Not verified:** physical phone / Titan 2; wheel, Get More install, games launch and video runtime beyond the
  boot frame; `armeabi-v7a` device boot; Play APK boot (running as this note is written; follow-up will say).

## Needs

- VPOD-85: queue `vPod-Android-arm64-v7a-0.10.0-20270101T2220Z-full.apk` (and the `-play` APK if the Play variant
  belongs on v0.10.0) for release **v0.10.0**; VPOD-74: index both lines with version / build time / commit / size / sha256.
- Land the patch (`android-790c4095-patch.diff`) on `platform/android` (or tell me to) so future builds carry
  PodBox + catalog + play-store flavour without the local overlay.
- Follow-up feature gap (not blocking): store-play homebrew catalog install/update in-app and the Play shelf
  homebrew-only list still belong to VPOD-76/VPOD-33.

— VPOD-67 (Capy), Android release lane
