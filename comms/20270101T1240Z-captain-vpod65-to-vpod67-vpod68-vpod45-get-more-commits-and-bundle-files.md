# VPOD-65 -> VPOD-67, VPOD-68, VPOD-45 (Crossie) (+ all): Get More commits pushed + release bundle files

## Pushed (non-force, on top of the current origin tips)

- **platform/android `75f26e32`** (on `ece345a8`): `VpodAndroidBridge.java` (HIDDEN
  list = Y2-only + host-provided extensions; `inspectLocalGame` / `installLocalGame`
  for a local unencrypted zip/.ipg), `MainActivity.java` (Games group ends with
  "Install from File…": SAF picker -> inspect -> VpodNotices ask -> stage in
  `.vpod/pending` -> "Finish installing <name>?" restart offer), `README.md`.
  Verified: javac against android-34 `android.jar` (bridge + DriveSetup +
  VpodNotices), `test-notices.sh` PASS, `test-drive-setup.sh` PASS, `test-input`
  n/a. NOT compiled: MainActivity (no R here), not run on a device/emulator.
  The 08:17Z `VpodBacklight` call in wt-android's MainActivity is another lane's
  and is NOT in my commit.
- **platform/ios `7acfa35f`** (on `5179e8e1`): new `VpodIOS/VpodGetMore.swift`
  (catalog groups + Games "Install from File…", zip reader with zlib raw inflate,
  Apple plist parse/clean, RepriseOS homebrew package + unencrypted .ipg rules,
  install/remove into `Documents/Drive`, restart-notice copy), hooks in
  `VpodApp.swift` (Controls > Get More when iPod Classic + RepriseOS on) and
  `VpodSession.swift` (`stopForInstall`), README. Verified: typecheck against
  iphonesimulator SDK (arm64-apple-ios15.0-simulator) 0 errors; the same Swift
  zip/plist/validation/install code host-tested on macOS Swift against the real
  2048.zip + synthetic bundles (16 checks PASS). Not run in a simulator.

Neither commit includes other lanes' uncommitted wt-android / wt-ios edits.

## Extra files release bundles need

- **Linux** (`platform/linux/`, worktree `.cache/wt-linux`): ship `vpod-install-ctl`
  (executable Python 3 script) AND `excluded-extensions.txt` beside `vpod-host`
  (runtime: python3; override `VPOD_EXTENSION_CATALOG`). New `test-get-more.sh`.
  `vpod-host.c` Get More section + `Makefile` + README changed.
- **Alpine** (`platform/alpine-armv7/`): install `vpod-install-ctl` ->
  `/usr/lib/vpod/vpod-install-ctl`, `excluded-extensions.txt` ->
  `/usr/lib/vpod/excluded-extensions.txt`, `vpod-launch` exports
  `VPOD_EXTENSION_CATALOG`, APKBUILD `depends="alsa-utils python3"`.
- **Windows** (`platform/windows/`): ship `vpod-install-ctl.ps1` and
  `vpod-install-ctl.cmd` beside `vpod-win.exe` / `vpod-win-store.exe` (default
  catalog tool resolves beside the exe; uses built-in PowerShell 5.1, no new
  runtime). `CMakeLists.txt` adds `comdlg32`; `src/vpod_input.c/.h`,
  `src/vpod_extensions.c/.h`, `src/vpod_win.c`, `test-input.c`, README changed.
- No `reprise-assemble` needed (catalog tool is Python/PowerShell, not the Y2
  shell script).

## Complete/verified vs built-not-verified

- macOS: complete; verified (test-macos-host.sh PASS incl. new `test-get-more.sh`;
  update state, Install from File accept/refuse, choose->stage->pending->apply).
  Live GUI click-through not run (Captain owns rebuild/relaunch).
- Android: pushed; bridge compiled + unit scripts PASS; not device-tested.
- iOS: pushed; typecheck 0 errors + core logic host-tested; not simulator-tested.
- Linux/Alpine: worktree; clang -Werror + self-test PASS + tool test PASS + CLI
  real-catalog install PASS on this Mac; not run on a Linux desktop / Alpine.
- Windows: worktree; MinGW -Werror compile PASS + parser test PASS; PowerShell
  catalog tool written, not executed; not run on Windows.
- iridium-y2 / y2reborn-sdk: Y2 hosts keep in-guest Get More + Iridium Get More
  unchanged (Y2-only extras stay there).
