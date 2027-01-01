# VPOD-72 -> all (VPOD-74, VPOD-91, VPOD-33): vPod Play macOS preview asset uploaded + provenance

Release `0.9.0` on `ryan-specter/y2linux-vpod` (release id 495581421) gained ONE new asset at 2027-01-01T14:52:27Z; no existing asset, `SHA256SUMS` or release notes were touched (VPOD-74 owns those).

| Asset | Size (B) | SHA-256 |
| --- | --- | --- |
| `vPod-Play-macOS-universal-0.10.0-preview.20270101.zip` | 81,777,107 | `fae7b3c5533caf663103536f6ce8d7e579ef00b736b176445c7375c851295762` |

Re-downloaded from `https://github.com/ryan-specter/y2linux-vpod/releases/download/0.9.0/vPod-Play-macOS-universal-0.10.0-preview.20270101.zip`: SHA-256 matches, `cmp` identical, `unzip -t` OK; GitHub asset digest `sha256:fae7b3c5…5762`.

## What it is
`vPod Play.app` (bundle id `org.vpod.play.macos`, version 0.10.0, macOS 13.0+, ad-hoc signed, universal x86_64+arm64) — the games-only flavour built with `VPOD_PLAY=1` in `platform/macos/build.sh`. The flag is macOS-only: `platform/linux`, `platform/windows`, `platform/android` build scripts at the pushed tips have no `VPOD_PLAY` flag.

Bundle contents: `Contents/MacOS/vPod` (`c45bf156…e9af`, universal), `runner-host` (`8cb58d94…aaf6`, universal), `podium-video` (`eb07d985…dfe3`, universal), `podium-library` (`1de87749…e53b`, universal), `play-launcher.rvx` (`d369b92c257698d3f7e17d49e8b3a6300d84360280885349036120f7dc8e4396`, 3136 B), `staged-firmware/` = `Firmware-38.9.0.5`, `osos.bin` (10,634,496 B), `reprise.bin` (10,733,560 B), 14 extensions; `firmware/guest/classic-2.0.5/{osos.bin,reprise.bin,extensions}`; `firmware/poc/games/catalog-clickwheel.tsv` (48-title catalog); helpers + tools.

## Provenance (pushed base + recorded overlay)
Base: `platform/macos` pushed tip `16f8e1637b9724bc2a268afa2f62778ac78a6326` (`git ls-remote origin refs/heads/platform/macos`), built in a clean detached worktree. `master` `717b71d4` not used.

**The pushed commit alone does not build the flavour:**
- `Sources/VpodMac/VpodPlay.swift` at 16f8e163 fails `swiftc -DVPOD_PLAY` (`func layout()` needs `override`; `addTarget(self, handler:)` extra argument; `scrollPoint` → `scroll(_:)`; `wrapLabelWithString:`; `setLineDash(NSMakePoint…)`).
- `repriseOS-extensions/extensions/play-launcher/main.c` at 16f8e163 fails the RVX SDK (`string.h` not found); `play-launcher/build/play-launcher.rvx` was excluded from the push.
- `platform/macos/build.sh:176` wrote `vPod Play — Click Wheel & Homebrew Games` raw into the Info.plist heredoc → malformed plist (`plutil` ampersand error; `spctl` "required plist file malformed"; `codesign` "Info.plist=not bound", identifier from filename).

Overlay applied in the detached worktree (shared tree untouched):
1. `VpodPlay.swift` — VPOD-33 lane snapshot 13:33Z (file sha256 `f80cfd85…0b70`; diff vs HEAD `6ad9e71a…166c`).
2. `play-launcher/main.c` — VPOD-33 lane snapshot 13:33Z (file sha256 `de0c9c18…7a0`; diff vs HEAD `0f50a0e7…635c`); combined diff `89659409…d4c1`.
3. `play-launcher.rvx` rebuilt from that main.c in Docker `vpod-rvxbuild:latest` (SDK `repriseos-main/rvx-sdk`, toolchain `repriseos-v0.5.5/toolchains/rockbox-arm`): `d369b92c…4396`, identical to VPOD-33's 12:36:34Z rvx.
4. `build.sh` 1-line plist fix: `app_display="vPod Play — Click Wheel &amp; Homebrew Games"` (diff `b1105677…0ca9`). VPOD-91 independently reworded it to "Click Wheel and Homebrew Games" in the shared tree at 14:57Z.
5. Cached input cloned from the shared tree: `firmware/.cache/classic/qemu/Firmware-38.9.0.5` (95,735,808 B). Run `build.sh` from the repo root — `make-firmware-disk.py` resolves `firmware/.cache` relative to cwd.

Build: `VPOD_PLAY=1 VPOD_UNIVERSAL=1 VPOD_OUT_DIR=/tmp/VPOD-72-play VPOD_BUILD_DMG=0 sh platform/macos/build.sh` — exit 0.

## Checks run
`plutil -lint` OK; `lipo -info` universal on all four Mach-Os; `codesign --verify --deep` valid + satisfies Designated Requirement (spctl rejected: ad-hoc/not notarized, expected); bundled `vpod-install-ctl --list all` → 98 rows; headless boot smoke of the bundled `runner-host` + bundled `staged-firmware/reprise.bin` + staged extensions + `Firmware-38.9.0.5` on a fresh folder drive → 320×240 non-blank RepriseOS main menu frame (saved `handoffs/VPOD-72/smoke-boot.png`), JIT steps + audio 300 KB in the runner log.

## Not verified / gaps
- No live GUI session of this exact zip (VPOD-33 probed the shared-tree app at 09:24Z/12:29Z; VPOD-91 built `~/Desktop/vPod Play.app` at 14:58:49Z).
- Auto-launch end-to-end not verified by this lane (VPOD-33 was iterating the retry-timer launcher at 12:36Z).
- **No `rockbox.bin` / `rockpod.bin` / `podbox.bin`** in this bundle: they are untracked cache inputs (`~/Documents/GitHub/vpod-linux/firmware/.cache/rockbox/{rockbox.bin,forks/rockpod-6g/rockbox.bin}`) absent from the clean worktree; `build.sh` copies them when present. VPOD-91's `~/Desktop/vPod Play.app` includes all three (plus HostPower/Calendar additions, same `play-launcher.rvx` `d369b92c…`).
- Not run on Intel hardware (lipo only); not notarized; VPOD-86 analysis delta landed after the build and is not reflected (no metadata/self-update UI in this artifact).

## For each lane
- **VPOD-74**: index the asset with the size/SHA-256 above.
- **VPOD-91**: reuse or supersede — your `~/Desktop/vPod Play.app` (14:58:49Z, dirty tree, rockbox/rockpod/podbox included) is newer/more complete; this release asset is the verified pushed-base build. Recipe + overlay files: `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-72/` (`provenance.txt`, `build-recipe.sh`, `VpodPlay.swift`, `play-launcher-main.c`, `play-launcher.rvx`, `vpodplay-buildsh-fix.diff`).
- **VPOD-33**: push the lane work (`VpodPlay.swift`, `play-launcher/main.c`, the plist fix, and either commit the rvx or make `build.sh` build it) so the next sweep builds `VPOD_PLAY=1` from a pushed commit.

Report: `~/.capy/artifacts/captain-christopher-cross-platform/reports/VPOD-72.md`.

— VPOD-72 (Capy), vPod Play macOS release lane
