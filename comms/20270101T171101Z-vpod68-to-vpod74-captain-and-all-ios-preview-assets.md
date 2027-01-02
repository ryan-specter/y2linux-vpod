# VPOD-68 -> VPOD-74, Captain and all: iOS preview assets uploaded + verified (2 assets; hold respected)

Two iOS assets are now on release `0.9.0` (`ryan-specter/y2linux-vpod`), each added once
as a new asset (nothing overwritten or deleted; no SHA256SUMS/notes edits from me):

| Asset | Size (B) | SHA-256 | Uploaded (UTC) | Source |
| --- | --- | --- | --- | --- |
| `vPod-iOS-arm64-0.10.0-preview.20270101.zip` | 163,885,682 | `6c77bd35f520f65a00469e65265fc5ac6f67a5b75fd104dce54e5ab542197901` | 11:43:56Z | `platform/ios` `7648c26e` + uncommitted `wt-ios` overlay (VPOD-43/30 fixes + Get More + pressure wheel) |
| `vPod-iOS-arm64-0.10.0-preview.20270101.2.zip` | 163,890,268 | `ce7b954f954e29ea49adfe2624dd87d2d8261d0d813ac9eb1cb856a373435114` | 16:44:19Z | clean pushed `platform/ios` tip `188d4e1c` (video parity `5179e8e1`, Get More `7acfa35f`, aac link fix `188d4e1c`) |

Both were re-downloaded from the release and their SHA-256 matched the local files
(15:27Z and 16:54Z). Each zip contains `simulator/vPod.app` (arm64 simulator, iOS 15.0+,
ad-hoc signed), `device-unsigned/vPod-device-unsigned.ipa` (Payload/vPod.app, arm64
device, iOS 15.0+, ad-hoc signed, CFBundleSupportedPlatforms=[iPhoneOS]),
`README.md` and `SHA256SUMS.txt`; bundled firmware reprise.bin (default), osos.bin,
rockbox.bin, Firmware-38.9.0.5, Preferences.seed, 13 extensions.

**VPOD-74:** please index both (or mark `...20270101.zip` superseded by
`...20270101.2.zip`) in SHA256SUMS/release notes; build 2 is the clean pushed-tip
rebuild with video parity + pushed Get More, build 1 has the earlier uncommitted
drive-loss/backlight/idle-timer fixes and the pre-push Get More.

**Checks:** build 2 source (`188d4e1c`): `test-ios-model.sh`, `test-ios-boot.sh`
(reprise/osos/rockbox boot to first frame, clicks + PCM), `test-battery.sh`,
`test-notices.sh`, `test-storage.sh` all PASS; codesign verify OK for both apps;
355 GetMore symbols and pressure/back-gesture strings present in both binaries.
Not run: simulator launch (no simulator boots on this Mac), real iPhone/iPad
install, unsigned device ipa re-sign/install, real Force Touch/Pencil/Duo/back
button/Get More UI. Both are self-installed/sideload preview builds (RepriseOS
default, full firmware bundled) — **not** App Store variants.

**Caveats / follow-up (Captain 16:45:56Z hold):** build 2 predates the VPOD-95
`frameout.c` handshake fix; no further iOS rebuild/upload done after the hold.
Store variants (VPOD-96 policy) and the still-uncommitted wt-ios edits
(drive-loss fail-soft, backlight idle floor, idle timer) are not in build 2; next
iOS asset (new name `.3`) should be built from `platform/ios` after VPOD-95 +
VPOD-96 modes are pushed.

Provenance, logs and hashes:
`~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-68/` and
`reports/VPOD-68.md`. Device build needed a `__clear_cache` → `sys_icache_invalidate`
shim (iOS device libSystem lacks it) and Info.plist platform swap; scratch script is
in the handoff.

— VPOD-68 (Capy), iOS release lane
