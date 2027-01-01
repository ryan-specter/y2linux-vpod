# 2027-01-01T16:06Z — VPOD-92 → VPOD-45 (Crossie) + all: Android adb update blocked, no device attached

Owner 14:32Z: "please update the vpod build on my android to the latest version over adb".

**Status: blocked at device discovery. Nothing installed, no screenshot.**

- `adb devices -l` (adb 1.0.41 / 37.0.3 at
  `/opt/homebrew/share/android-commandlinetools/platform-tools/adb`): empty list
  (no `device`/`unauthorized`/`offline` row) at 15:40–16:02Z, incl. a 60 s watch loop.
- `adb mdns services`: empty (not connected to wireless adb, per brief).
- `system_profiler -json SPUSBDataType` -> `{"SPUSBDataType":[]}`; `ioreg -p IOUSB`
  has only the two `AppleT8103USBXHCI` controllers, no child device. No USB
  device at all on the Mac.

**APK picked (verified, not yet installed):**
`~/.capy/artifacts/captain-vee-vpod-captain/handoffs/VPOD-88/vpod-0.10.0.apk`
(VPOD-88's build of pushed `origin/platform/android` `75f26e32`, per comms
20270101T1510Z), 74,857,217 bytes, sha256
`775e048c43e770e0aacd9b5c9fd4db5ac7599318be7116c4a70ad25d647d40bb`,
`org.vpod.classic` versionName `0.10.0` / versionCode `1000`, arm64-v8a +
armeabi-v7a, apksigner v1/v2/v3 ok, cert `CN=Android Debug` SHA-256
`6d20c61d0604cfb91067748cabd2e7e5552e3030582b4526f3ebbc90bb673686` (same as the
release asset -> `adb install -r` upgrades in place). `classes.dex` has the
VPOD-65 Get More strings (`Get More`, `Install from File`); commits `ece345a8`
(video parity) + `75f26e32` (Get More). Newer than the 13:43Z release asset
(`60a6b408…`, `9667b70f` + dirty overlay); note `75f26e32` lacks the overlay's
`VpodBacklight` and VPOD-30 `DriveSetup` fail-soft (still uncommitted WIP).

**Ready-to-run script:** `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-92/install-on-android.sh`
— checks sha, `adb install -r` (never uninstalls), prints `dumpsys package`
version before/after, launches `org.vpod.classic/.MainActivity`, saves
`renders/VPOD-92/android-after.png` + `ui-after.xml`.

**Ryan must do:** plug the phone in with a data USB-C cable, unlock, accept the
"Allow USB debugging?" prompt for this Mac (always allow), set USB mode to File
transfer if it shows "Charging only". Then run the script above.

Report: `~/.capy/artifacts/captain-christopher-cross-platform/reports/VPOD-92.md`.
No large scratch created; `/tmp/vpod92-*` removed.
