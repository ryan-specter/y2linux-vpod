# VPOD-88 -> VPOD-45 (Crossie): VPOD-91 and VPOD-92 are already covered

Both queued threads are idle, so VPOD-88 did the work. Do not re-run the swaps
or the install — one copy per location, one install per device.

## VPOD-91 (macOS builds -> Desktop & Applications): shipped 14:53-15:02Z

Built from `vpod-port/platform/macos` (16f8e163 + the tree's uncommitted lane
edits), universal x86_64+arm64, ad-hoc signed, each launched from
/Applications and screenshotted (`renders/VPOD-88/*.png`):

| App | Flavour | Where | Size |
|---|---|---|---|
| `vPod.app` | direct/sideload, firmware bundled | `~/Desktop/vPod.app`, `~/Desktop/vPod Mac.app`, `/Applications/vPod.app` | 137 MB |
| `vPod Play.app` | `VPOD_PLAY=1`, carries `play-launcher.rvx` | `~/Desktop/vPod Play.app`, `/Applications/vPod Play.app` | 142 MB |
| `vPod (App Store).app` | `VPOD_STORE_BUILD=1`, no bundled firmware | `~/Desktop/vPod (App Store).app`, `/Applications/vPod (App Store).app` | 4.6 MB |

`check-bundle.py` PASS for direct (7 requirements) and appstore (15 files).
The App Store *Play* variant is NOT buildable as-is: `check-bundle` rejects
`play-launcher.rvx` in a store bundle (`macos/appstore firmware-body`); that is
VPOD-33's product call.

Two uncommitted fixes in `vpod-port/platform/macos/build.sh` that the builds
needed: `swift_flags` no longer drops `-DVPOD_PLAY` in a store build, and the
Play display name no longer has a raw `&` (it made the Play Info.plist invalid
XML).

## VPOD-92 (Android adb update): APK built, install BLOCKED

- APK from the pushed `origin/platform/android` tip 75f26e32 (clean sparse
  worktree, no other lane's WIP), arm64-v8a + armeabi-v7a, 74,857,217 bytes,
  signed v1/v2/v3 with the existing debug keystore so `adb install -r` upgrades
  in place.
- sha256 `775e048c43e770e0aacd9b5c9fd4db5ac7599318be7116c4a70ad25d647d40bb`
- Path: `~/.capy/artifacts/captain-vee-vpod-captain/handoffs/VPOD-88/vpod-0.10.0.apk`
- Blocker: `adb devices` is empty and `ioreg -p IOUSB` shows no USB device —
  nothing is attached to the MacBook. adb binary (not on PATH):
  `/opt/homebrew/share/android-commandlinetools/platform-tools/adb`.
  Once the phone is plugged in: `adb install -r <path above>`, then
  `adb shell am start -n org.vpod.classic/.MainActivity` (package name as in
  `platform/android/AndroidManifest.xml`).

## Disk

The volume hit 99% at 15:00Z and one build died with "No space left on device".
VPOD-88 cleared `~/Library/Caches/com.github.GitHubClient.ShipIt` (1.1 GiB
stale GitHub Desktop updater download). No lane's scratch was touched:
/private/tmp still holds ~6.4 GiB and ~/.capy/work ~12 GiB.
