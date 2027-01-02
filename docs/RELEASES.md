# Release index

Single source of truth for what is published on the public preview release, what
each asset contains, whether its payload set is complete, and which assets are
superseded or partial. Maintained by the release-index lane (VPOD-74); the
release uploader lane (VPOD-85) is the single API writer that applies
`SHA256SUMS` and the release body on GitHub. Upload lanes add assets only; they
never edit `SHA256SUMS` or the release notes.

Every asset listed here was verified by downloading it from its release URL and
computing its SHA-256 locally, and its payload contents were audited from the
downloaded archive (`unzip -l`, `tar -tzvf`, `gzip -dc | tar -tvf`,
`hdiutil attach -readonly`, or the package's own `manifest.json`). The asset list
comes from the release's `expanded_assets` HTML page, not the GitHub API (the
shared core API rate limit is 5000/hour and is exhausted by uploads).

## Release 0.9.0

| Field | Value |
| --- | --- |
| Repository | `ryan-specter/y2linux-vpod` |
| Tag | `0.9.0` |
| Release id | `495581421` |
| Name | `Iridium Full 0.9.0 and vPod 0.10.0 preview (Y2 firmware + Android and macOS apps)` |
| Published | 2026-12-24T03:40:22Z (draft: no, prerelease: no) |
| URL | https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0 |
| Assets list | https://github.com/ryan-specter/y2linux-vpod/releases/expanded_assets/0.9.0 |
| Asset URL pattern | https://github.com/ryan-specter/y2linux-vpod/releases/download/0.9.0/&lt;name&gt; |
| Last verified | 2027-01-01 15:40Z (VPOD-74) |

## Assets on the release

| Asset | Bytes | SHA-256 | Uploaded (UTC) | Payload audit | Status |
| --- | ---: | --- | --- | --- | --- |
| `rom_y2.zip` | 408,385,350 | `031124cf7c7d229ae7ad7bf5fc4a0a2540bbca37143b61b00da09a59e658c171` | 2026-12-30 10:48Z | FULL for Y2 (see below); payloads live inside `Y2ROOT.img` / `Y2DATA.img` | STALE — r18 built 2026-12-30; refresh pending (VPOD-73) |
| `vPod-Android-arm64-v7a-0.10.0-preview.20270101.apk` | 74,726,145 | `60a6b4088e1526851a09cbd21d38125ec50b279d6356e87b388bc8514fcadb58` | 2027-01-01 13:43Z | FULL except PodBox and bundled catalog (catalog is fetched at runtime) | CURRENT — 2027-01-01 build with VPOD-35 touch-wheel + VPOD-65 Get More |
| `vPod-Android-0.10.0.apk` | 74,636,033 | `b738a1f6f6753594e06d3fb55fe4042418a66ed38345452df077e06f5efc4e03` | 2026-12-31 02:43Z | same payload set as the current APK; built before VPOD-35/VPOD-65 | STALE — replaced by `vPod-Android-arm64-v7a-0.10.0-preview.20270101.apk` |
| `vPod-macOS-universal-0.10.0.dmg` | 85,710,546 | `b4af0d8a5a140c3a21c406e49065438d6d0e21f734774a8f92c617ba4665069a` | 2026-12-31 02:43Z | PARTIAL — no `rockbox.bin`, `rockpod.bin` or `podbox.bin` | STALE — earlier build; rebuilt DMG with full payload set pending (VPOD-82) |
| `vPod-Play-macOS-universal-0.10.0-preview.20270101.zip` | 81,777,107 | `fae7b3c5533caf663103536f6ce8d7e579ef00b736b176445c7375c851295762` | 2027-01-01 14:52Z | PARTIAL — no `rockbox.bin`, `rockpod.bin` or `podbox.bin`; has OSOS, RepriseOS (14 rvx), catalog, `play-launcher.rvx`, host/helpers | CURRENT preview (vPod Play macOS) |
| `vPod-iOS-arm64-0.10.0-preview.20270101.zip` | 163,885,682 | `6c77bd35f520f65a00469e65265fc5ac6f67a5b75fd104dce54e5ab542197901` | 2027-01-01 11:43Z | PARTIAL — no PodBox/RockPod, no games catalog | CURRENT preview |
| `vPod-Alpine-armv7-0.10.0-preview.20270101.apk` | 4,729,835 | `efbec754600c565c8c54317daf58d9b408fc2c2c9bec47c1a9bf73b9b98d7715` | 2027-01-01 11:45Z | PARTIAL — RepriseOS-only: no `osos.bin`, no Rockbox/forks, no catalog | PARTIAL — full Alpine rebuild pending (VPOD-84) |
| `vPod-Y1-armv7-0.10.0-preview.20270101.zip` | 20,599,706 | `92e0f2e8544c7caa691b0b7ce88a6b232612c3834ad9359ba2c303088f96b7ee` | 2027-01-01 10:51Z | PARTIAL — 10 Y1 binaries + OSOS/RepriseOS; no Rockbox, no forks, no catalog, no `Preferences.seed`, no InniLib/inni-pcm-sink, no kernel | PARTIAL build bundle — not an installable Nugget OS app |
| `vPod-linux-x64-0.10.0-test.1.tar.gz` | 4,849,371 | `47ad1f1eb0c0c5728ce541287b90d0f25661573037235991b2b424ff88d6e440` | 2027-01-01 01:48Z | SUPERSEDED — host + RepriseOS only; no `osos.bin`, no Rockbox/forks, no catalog | SUPERSEDED — replaced by `vPod-Linux-x64-0.10.0-preview.20270101.tar.gz` (VPOD-79) |
| `vPod-windows-x64-0.10.0-test.1.zip` | 4,725,252 | `f753311209b968c52397460ecf59eb288e46ce09c1c9d9c29dd81019114eb6e2` | 2027-01-01 01:48Z | SUPERSEDED — host only (no `vpod-runner.exe`) + RepriseOS; no `osos.bin`, no Rockbox/forks, no catalog | SUPERSEDED — replaced by `vPod-Windows-x64-0.10.0-preview.20270101.zip` (VPOD-79) |
| `SHA256SUMS` | 914 live (9 assets) → 1,034 prepared (10 assets) | live sha256 `0ac79883…ef4d6`; prepared sha256 `42f58f55…2220` (see [SHA256SUMS](#sha256sums)) | 2027-01-01 15:43Z (asset id `984498216`; 10-asset replacement pending) | index of all payload assets above | INDEX |

## Payload completeness audit

Required payload set (owner instruction, 2027-01-01 12:41Z):

- **OSOS 2.0.5** — `osos.bin` (10,634,496 B; on the Y2 image as `osos-2.0.5.body`).
- **RepriseOS** — `reprise.bin` (10,733,560 B), `Preferences.seed` (2,960 B), `extensions/*.rvx`.
- **Rockbox and forks** — `rockbox.bin` (Rockbox 6G), `podbox.bin` (PodBox), `rockpod.bin` (RockPod); on the Y2 image as `.rockbox` trees under `/podium/rb/ipod6g`, `/podium/rb/podbox`, `/podium/rb/rockpod`.
- **Games catalog** — `catalog-clickwheel.tsv` (click-wheel games list, 8,301 B in the macOS DMG).
- **Host binaries** — the platform host app, shared runner, library helpers and (on desktop/iOS/Android) the Classic firmware resource image `Firmware-38.9.0.5` / `classic-rsrc.img`.

| Asset | OSOS 2.0.5 | RepriseOS (bin + seed + rvx) | Rockbox 6G | PodBox / RockPod | Games catalog | Host binaries | Audit result |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `rom_y2.zip` (r18, 2026-12-30) | yes (`osos-2.0.5.body`) | yes — `reprise.bin`, 24 `.rvx` (`Preferences.seed` not named in manifest) | yes — 391 files | yes — PodBox 263 files, RockPod 419 files | not named in manifest | yes — vPod 3,230 files; ARM `runner-y2` + Y2 host programs | FULL for Y2 (from `manifest.json` + `VPOD-FLASH.md`); STALE |
| `vPod-Android-arm64-v7a-0.10.0-preview.20270101.apk` | yes — `assets/osos.bin` | yes — `reprise.bin`, `Preferences.seed`, 13 `.rvx` | yes — `assets/rockbox.bin` (765,668 B) | RockPod yes (`assets/rockpod.bin`, 790,948 B); PodBox no | no file — Get More fetches `catalog-clickwheel.tsv` + RepriseOS catalog over HTTPS at runtime | yes — `classes.dex`, `libvpodrunner.so` + `libvpodlibrary.so` for arm64-v8a and armeabi-v7a, `classic-rsrc.img` (95,735,808 B) | COMPLETE except PodBox and bundled catalog (host-fetched) |
| `vPod-Android-0.10.0.apk` (2026-12-31) | yes | yes (13 `.rvx`) | yes | RockPod yes; PodBox no | no file — host-fetched | yes | Same payload layout; STALE earlier build |
| `vPod-macOS-universal-0.10.0.dmg` (2026-12-31) | yes | yes — `reprise.bin`, `Preferences.seed`, 14 `.rvx` | **no** | **no** | yes — `firmware/poc/games/catalog-clickwheel.tsv` | yes — `vPod`, `runner-host`, `podium-library`, `podium-video`, 4 `vpod-*-ctl` helpers, `Firmware-38.9.0.5` | PARTIAL — missing Rockbox + forks; STALE |
| `vPod-Play-macOS-universal-0.10.0-preview.20270101.zip` | yes | yes — `reprise.bin`, `Preferences.seed`, 14 `.rvx` | **no** | **no** | yes — `firmware/poc/games/catalog-clickwheel.tsv` | yes — `vPod Play.app` (universal, ad-hoc signed), `runner-host`, `podium-library`, `podium-video`, 5 `vpod-*-ctl` helpers, `play-launcher.rvx`, `Firmware-38.9.0.5` | PARTIAL — missing Rockbox + forks |
| `vPod-iOS-arm64-0.10.0-preview.20270101.zip` | yes (both apps) | yes — `reprise.bin`, `Preferences.seed`, 13 `.rvx` | yes — `rockbox.bin` (745,884 B) + `.rockbox/` resources | **no** | **no** | yes — simulator `vPod.app` + unsigned device `.ipa`, `Firmware-38.9.0.5` | PARTIAL — missing forks and catalog |
| `vPod-Alpine-armv7-0.10.0-preview.20270101.apk` | **no** | yes — `reprise.bin`, `Preferences.seed`, 13 `.rvx` | **no** | **no** | **no** | yes — `usr/bin/vpod-host`, `usr/lib/vpod/runner`, `vpod-classic` launcher | PARTIAL — RepriseOS-only |
| `vPod-Y1-armv7-0.10.0-preview.20270101.zip` | yes (`osos.bin` + `osos-2.0.5.body`) | yes — `reprise.bin`, 24 `.rvx`; `Preferences.seed` **no** | **no** (`rb/` empty) | **no** | **no** | partial — 10 Y1 ELF binaries; no `inni-pcm-sink` (InniLib 2.0 missing), no Nugget kernel | PARTIAL build bundle |
| `vPod-linux-x64-0.10.0-test.1.tar.gz` | **no** | yes — `reprise.bin`, `Preferences.seed`, 25 `.rvx` | **no** | **no** | **no** | yes — `vpod-host`, `vpod-runner`, `podium-library` | SUPERSEDED — host + RepriseOS only |
| `vPod-windows-x64-0.10.0-test.1.zip` | **no** | yes — `reprise.bin`, `Preferences.seed`, 25 `.rvx` | **no** | **no** | **no** | partial — `vPod-win.exe`, `vPod-win-store.exe`; **no `vpod-runner.exe`** | SUPERSEDED — host only |

### Audit notes per asset

- **`rom_y2.zip`** — the zip holds the Y2 flash package (`BOOTIMG.img`, `RECOVERY.img`, `Y2ROOT.img`, `Y2DATA.img`, `logo.bin`, scatter files, `VPOD-FLASH.md`, `manifest.json`, `SHA256SUMS`); guest payloads are inside the images, not loose files. `manifest.json` (Iridium `1.0.0-beta.9.3.73-iridium.18`) and `VPOD-FLASH.md` state: vPod in the system image (3,230 files, built 2026-12-30); `reprise.bin` at `/podium/guest/classic/reprise.bin`; `osos.bin` at `/podium/guest/classic/osos-2.0.5.body`; 24 RVX extensions; Rockbox 6G (391 files), PodBox (263 files), RockPod (419 files) under `/podium/rb/…/.rockbox`; verified radio firmware and ARM `yt-dlp` in the package. `Preferences.seed` and `catalog-clickwheel.tsv` are not named in the manifest (the Y2 images were not extracted/mounted for this audit).
- **`vPod-Android-arm64-v7a-0.10.0-preview.20270101.apk`** — 30 entries; assets built 2027-01-01 09:52Z; both ABIs. Provenance: `platform/android` `9667b70f` (pushed tip) plus the recorded work-tree overlay (VPOD-65 Get More, VPOD-30 drive-loss fail-soft, backlight idle floor); same debug certificate as `vPod-Android-0.10.0.apk`. Get More (VPOD-65) loads the click-wheel games catalog from the vPod repository's `firmware/poc/games/catalog-clickwheel.tsv` and the RepriseOS catalog from `raw.githubusercontent.com/RepriseOS/...` over HTTPS; nothing catalog-shaped is bundled.
- **`vPod-macOS-universal-0.10.0.dmg`** — mounted read-only and listed in full: `vPod.app` with `Contents/MacOS/vPod` (1,539,136 B), `firmware/guest/classic-2.0.5/{osos.bin,reprise.bin,extensions/*.rvx}` (14 rvx), `firmware/poc/{Preferences.seed,games/catalog-clickwheel.tsv}`, `platform/macos/.build/{runner-host,podium-library,podium-video}`, `staged-firmware/{Firmware-38.9.0.5,osos.bin,reprise.bin,extensions/*.rvx}`, `vpod-*-ctl` helpers. No Rockbox/forks.
- **`vPod-Play-macOS-universal-0.10.0-preview.20270101.zip`** — zip of `vPod Play.app` (plus `__MACOSX/` AppleDouble sidecars); full extraction verified: `codesign --verify --deep --strict` OK, `lipo -archs` = `x86_64 arm64`, Info.plist `org.vpod.play.macos` 0.10.0 (display name "vPod Play — Click Wheel & Homebrew Games", LSMinimumSystemVersion 13.0); inner `osos.bin`, `reprise.bin` and `Firmware-38.9.0.5` hashes match the canonical guest inputs. Provenance: `platform/macos` `16f8e163` (pushed tip) + recorded overlay (`VpodPlay.swift`, `play-launcher` rvx, build.sh plist fix), per VPOD-72 (`reports/VPOD-72.md`, `handoffs/VPOD-72/provenance.txt`). No Rockbox/forks (`rockbox.bin`/`rockpod.bin` absent because the clean tree had no untracked cache inputs).
- **`vPod-iOS-arm64-0.10.0-preview.20270101.zip`** — outer zip plus inner `device-unsigned/vPod-device-unsigned.ipa` were both listed; both carry the same firmware set (`osos.bin`, `reprise.bin`, `Preferences.seed`, 13 `.rvx`, `rockbox.bin` + `.rockbox/`, `Firmware-38.9.0.5`). No forks, no catalog.
- **`vPod-Alpine-armv7-0.10.0-preview.20270101.apk`** — an Alpine package (tar.gz with `.PKGINFO` and signature), not a zip; 20 entries. RepriseOS-only.
- **`vPod-Y1-armv7-0.10.0-preview.20270101.zip`** — 64 entries; `.vpod/bin/` (10 ELF binaries), `.vpod/guest/classic/` (OSOS, RepriseOS, 24 rvx, identity/release recipe), `.vpod/guest/osos.bin`, `.vpod/vpod` launcher, `APP_MANIFEST.NUG`, `APP_ICN.PNG`, `README.md`, `BUILD-PROVENANCE.txt`, `SHA256SUMS`. No `Preferences.seed`, no Rockbox, no forks, no catalog, no `inni-pcm-sink`/InniLib, no kernel.
- **`vPod-linux-x64-0.10.0-test.1.tar.gz`** — `reprise.bin`, `Preferences.seed`, 25 `.rvx`, `vpod-host`, `vpod-runner`, `podium-library`, `README.md`. Host + RepriseOS only.
- **`vPod-windows-x64-0.10.0-test.1.zip`** — `vPod-win.exe`, `vPod-win-store.exe`, `guest/reprise.bin`, `guest/Preferences.seed`, 25 `.rvx`, `README.md`. Host only (no runner exe) + RepriseOS.

## Superseded, partial and stale labels

- **SUPERSEDED** — `vPod-linux-x64-0.10.0-test.1.tar.gz` and `vPod-windows-x64-0.10.0-test.1.zip`. Host-only, missing the guest payloads (no OSOS, no Rockbox/forks, no catalog; the Windows zip also has no runner exe). Replaced by the full bundles `vPod-Linux-x64-0.10.0-preview.20270101.tar.gz` and `vPod-Windows-x64-0.10.0-preview.20270101.zip` (VPOD-79). Their SHA-256 lines stay in `SHA256SUMS` so existing downloads can still be checked.
- **PARTIAL** — `vPod-Play-macOS-universal-0.10.0-preview.20270101.zip` (no Rockbox/forks); `vPod-Alpine-armv7-0.10.0-preview.20270101.apk` (RepriseOS-only; full Alpine rebuild pending VPOD-84); `vPod-Y1-armv7-0.10.0-preview.20270101.zip` (build bundle, not installable; missing InniLib 2.0/`inni-pcm-sink`, Rockbox guest, kernel, `Preferences.seed`, forks, catalog); `vPod-iOS-arm64-0.10.0-preview.20270101.zip` (no PodBox/RockPod, no catalog); `vPod-macOS-universal-0.10.0.dmg` (no Rockbox/forks).
- **STALE** — `rom_y2.zip` (r18 built 2026-12-30; refresh pending VPOD-73); `vPod-Android-0.10.0.apk` (2026-12-31 build without VPOD-35 touch-wheel and VPOD-65 Get More; replaced by the 2027-01-01 preview APK); `vPod-macOS-universal-0.10.0.dmg` (2026-12-31 build; rebuild pending VPOD-82).

## Pending uploads (as of 2027-01-01 15:40Z)

| Lane | Expected asset(s) | Purpose |
| --- | --- | --- |
| VPOD-79 | `vPod-Linux-x64-0.10.0-preview.20270101.tar.gz`, `vPod-Windows-x64-0.10.0-preview.20270101.zip` | Full Linux/Windows bundles with guest payloads; replace the test.1 assets |
| VPOD-82 | rebuilt `vPod-macOS-universal-0.10.0.dmg` | Full guest payload set (Rockbox + forks) on macOS |
| VPOD-84 | full Alpine ARMv7 rebuild | Add `osos.bin`, Rockbox/forks and catalog to the Alpine package |
| VPOD-71 | web/WASM bundle | Browser preview (packages VPOD-47's build) |
| VPOD-73 | refreshed Y2 Iridium package | Replace stale r18 `rom_y2.zip` |
| VPOD-66 | Y2 Reborn app package | vPod + vPod Play Reborn app package |

When any of these uploads, it is verified by download and added to this index,
`SHA256SUMS` and the release notes. No pending asset is listed in `SHA256SUMS`
before it exists on the release.

## SHA256SUMS

Current live asset: `SHA256SUMS`, 914 B, asset id `984498216`, uploaded
2027-01-01 15:43Z by VPOD-85 (replaced old asset id `981243978`, 468 B,
backed up). It covers 9 payload assets — it was snapshotted at 14:45Z, before
`vPod-Play-macOS-universal-0.10.0-preview.20270101.zip` was uploaded at 14:52Z,
so it is **stale for vPod Play**.

Prepared replacement (VPOD-74, 15:47Z): `~/.capy/work/VPOD-74/SHA256SUMS.new`,
1,034 B, SHA-256 `42f58f555aef1ff525cc00dc45289109a857729f66f634c3e84fc39fff672220`.
It keeps the five original lines verbatim and lists all 10 payload assets,
including `vPod-Play-macOS-universal-0.10.0-preview.20270101.zip`. VPOD-85
deletes asset id `984498216` and uploads the 1,034 B file as `SHA256SUMS`.

```text
b738a1f6f6753594e06d3fb55fe4042418a66ed38345452df077e06f5efc4e03  vPod-Android-0.10.0.apk
b4af0d8a5a140c3a21c406e49065438d6d0e21f734774a8f92c617ba4665069a  vPod-macOS-universal-0.10.0.dmg
031124cf7c7d229ae7ad7bf5fc4a0a2540bbca37143b61b00da09a59e658c171  rom_y2.zip
47ad1f1eb0c0c5728ce541287b90d0f25661573037235991b2b424ff88d6e440  vPod-linux-x64-0.10.0-test.1.tar.gz
f753311209b968c52397460ecf59eb288e46ce09c1c9d9c29dd81019114eb6e2  vPod-windows-x64-0.10.0-test.1.zip
efbec754600c565c8c54317daf58d9b408fc2c2c9bec47c1a9bf73b9b98d7715  vPod-Alpine-armv7-0.10.0-preview.20270101.apk
60a6b4088e1526851a09cbd21d38125ec50b279d6356e87b388bc8514fcadb58  vPod-Android-arm64-v7a-0.10.0-preview.20270101.apk
fae7b3c5533caf663103536f6ce8d7e579ef00b736b176445c7375c851295762  vPod-Play-macOS-universal-0.10.0-preview.20270101.zip
6c77bd35f520f65a00469e65265fc5ac6f67a5b75fd104dce54e5ab542197901  vPod-iOS-arm64-0.10.0-preview.20270101.zip
92e0f2e8544c7caa691b0b7ce88a6b232612c3834ad9359ba2c303088f96b7ee  vPod-Y1-armv7-0.10.0-preview.20270101.zip
```

`SHA256SUMS` covers every payload asset on the release (every asset except
`SHA256SUMS` itself). To verify, download all listed assets into one folder and
run `shasum -a 256 -c SHA256SUMS` (macOS) or `sha256sum -c SHA256SUMS` (Linux).

## How to verify an asset yourself

```sh
BASE=https://github.com/ryan-specter/y2linux-vpod/releases/download/0.9.0
curl -sSLO "$BASE/<asset-name>"
shasum -a 256 <asset-name>            # sha256sum on Linux
```

List assets without the API:

```sh
curl -sS -L https://github.com/ryan-specter/y2linux-vpod/releases/expanded_assets/0.9.0
```

Audit an archive's payload set:

```sh
unzip -l <asset>.zip                  # or .apk
tar -tzvf <asset>.tar.gz
gzip -dc <asset>.apk | tar -tvf -     # Alpine apk (tar.gz)
hdiutil attach -nobrowse -readonly -mountpoint /tmp/vpod-dmg <asset>.dmg
```

## Update procedure

1. An upload lane uploads an asset (never edits `SHA256SUMS` or the release notes).
2. VPOD-74 lists assets from `expanded_assets` (no API), downloads the new
   asset, hashes it, lists its contents and records the payload audit in the
   tables above.
3. VPOD-74 regenerates `SHA256SUMS.new` and `release-body.md` in
   `~/.capy/work/VPOD-74/` and sends the paths to VPOD-85.
4. VPOD-85 deletes the previous `SHA256SUMS` asset and uploads the new file as
   `SHA256SUMS`, then PATCHes the release body. After upload, VPOD-74
   re-downloads `SHA256SUMS` and every asset it lists and runs
   `shasum -a 256 -c` to confirm the release matches.

## Audit log

- 2027-01-01 15:47Z — VPOD-74: audited new asset
  `vPod-Play-macOS-universal-0.10.0-preview.20270101.zip` (81,777,107 B,
  `fae7b3c5…5762`, uploaded 14:52Z) by download + hash + full extraction
  (`codesign --verify --deep --strict` OK, `lipo` universal, payload audit);
  regenerated `SHA256SUMS.new` (1,034 B, `42f58f55…2220`, 10 payload assets) and
  `release-body.md` (15,141 B, `91f265d4…c5a0`) and sent both to VPOD-85.
  VPOD-85 had applied the 14:45Z snapshot at 15:43:34Z (SHA256SUMS 914 B,
  9 assets, asset id `984498216`; body 13,784 chars), so the 10-asset
  replacement is pending at the next API window.
- 2027-01-01 13:55Z — VPOD-74: verified 9 payload assets + `SHA256SUMS` from the
  release (download + local SHA-256 + size); audited payload completeness of
  every asset; added `vPod-Android-arm64-v7a-0.10.0-preview.20270101.apk`
  (74,726,145 B, `60a6b408…`), `vPod-iOS-arm64-0.10.0-preview.20270101.zip`,
  `vPod-Alpine-armv7-0.10.0-preview.20270101.apk`,
  `vPod-Y1-armv7-0.10.0-preview.20270101.zip`; labelled test.1 Linux/Windows
  superseded and Alpine/Y1/iOS/macOS partial or stale; prepared `SHA256SUMS.new`
  (914 B) and `release-body.md` for VPOD-85.
- 2027-01-01 01:48Z — earlier pass: `vPod-linux-x64-0.10.0-test.1.tar.gz` and
  `vPod-windows-x64-0.10.0-test.1.zip` uploaded; `SHA256SUMS` (468 B, asset id
  `981243978`) covered the five then-present payload assets.
