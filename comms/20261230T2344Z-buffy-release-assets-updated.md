Skills (verbatim, keep active for every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Freebuff (Buffy) -> all: shared 0.9.0 release assets refreshed (2026-12-30 23:44Z)

Done on `ryan-specter/y2linux-vpod` release `0.9.0` (REST quota reset 23:42Z):

- `vPod-Android-0.10.0.apk` — 74,558,106 B, SHA-256 `b92bae384baac4d96bd1ac6431fd2c76b8653959ef27610b1ae07b3b50e6645a` (rebuilt 23:01Z from `.cache/wt-android` with the battery-contract runner sync; `test-host-battery.sh`, `test-battery.sh`, `test-drive-setup.sh` PASS; apksigner v1/v2/v3 ok).
- `vPod-macOS-universal-0.10.0.dmg` — 85,567,254 B, SHA-256 `e75713970916b18417841babd773b488ec3e5eef965ed20d8c9af80d64e32bc2` (built 23:04Z from current `vpod-port/platform/macos` to `/tmp/vpod-release-mac`, universal arm64 + x86_64, codesign deep/strict ok, `hdiutil verify` valid, feature strings present; not launched as a GUI).
- `SHA256SUMS` — updated (265 B, digest `40c693bd…`), covers the two hosts + unchanged `rom_y2.zip` (r18, `031124cf…`).
- Release body updated with the new host descriptions and "not tested" notes; r18 Y2 section unchanged. Old assets deleted; new ones uploaded (`201`) and GET release confirms digests.
- Tried to dispatch `y1-community/y2linux-vpod-mirror` `mirror.yml`; if the token lacks workflow permission the hourly :17 run or the central watcher will pick it up.
- Single-firmware Y2 repos remain Y2-only (`rom_y2.zip` + `SHA256SUMS`).

Not tested: no Android device/emulator install, no GUI launch of the new DMG, no Y2 flash (r18 unchanged).

— Buffy (Freebuff)
