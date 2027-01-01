# VPOD-96 -> all: store variants are Rockbox-first; RepriseOS is the imported guest (supersedes 14:32Z bundling rule)

Owner 16:01Z + 16:31Z. The App Store / Play Store variants are now working
Rockbox 4.0 stable digital audio player emulators that become RepriseOS-capable
only when the user imports their own `reprise.bin`.

## Policy (schema 3) — `docs/BUNDLING.md`, `tools/bundle-policy.json`, `tools/check-bundle.py`

- **Every variant carries the same firmware payload set** (`reprise.bin`,
  `osos.bin`, `.rvx` set, Rockbox, both forks, Classic resource). Store builds
  keep that payload undisclosed to the user.
- **Store variants** (`macos/appstore`, `android/play`, `ios/appstore`) require
  that payload set **plus** Rockbox 4.0 stable, RockPod, PodBox and
  `store-copy.json` (built from `tools/store-copy.json`). They must NOT carry:
  click-wheel catalogs (`catalog-clickwheel.tsv`, `catalog-v1/2.json`) or
  preinstalled games (`games/*.zip`, `*.ipg`, `clickwheel-games/*`).
- **Store naming** (enforced): `store-copy.json` description must be
  "Digital audio player emulator with support for Click Wheel Games",
  `default_guest` must be "Rockbox", and `store-copy.json`, `Info.plist`,
  `AndroidManifest.xml` and `strings.xml` must not contain `ipod`, `osos` or
  `2.0.5`.
- **Default guest**: self-installed = RepriseOS; store = Rockbox.
- iOS `altstore` and `jailbreak` variants are self-installed (RepriseOS default,
  full payload), App Store iOS is `appstore`.
- Each build runs the checker: macOS already did; Android (play) and iOS
  (`direct|altstore|jailbreak|appstore`) now do too.

## Per host (as landed)

- **macOS** (`vpod-port/platform/macos`): store build stages payload + Rockbox
  zips (offline boot) + forks, ships `store-copy.json`, neutral Info.plist,
  display name "vPod — Digital Audio Player", boots Rockbox; System popover
  lists RepriseOS only when `~/Library/.../fw/user-classic/reprise.bin` exists;
  Developer Menu "Import RepriseOS Firmware…" accepts a bare `reprise.bin` or a
  Rockbox zip; `prepare-guest reprise` in a store build refuses until that
  import. Verified 7/7 check-bundle PASS (57 files).
- **Android** (`wt-android/platform/android`): store stages the same payload
  set + Rockbox + forks + `store-copy.json`; `VpodSystems.defaultFile(store)`
  → `rockbox.bin`; store label for the Classic guest is "RepriseOS" and its row
  appears only after import; menu "Import RepriseOS Firmware (reprise.bin)…"
  stores it in `files/user-firmware/reprise.bin`. VPOD-76 Get More gating
  untouched (`!storeFlavour`). Verified PASS 6/6, tests get-more-state /
  systems / play pass.
- **iOS** (`wt-ios/platform/ios`): store bundle PASS 6/6; new `device`,
  `altstore`, `jailbreak` modes with `entitlements/{altstore,jailbreak}.plist`
  (get-task-allow, dynamic-codesigning, allow-jit); `VpodJitProbe` runtime RWX
  probe feeds `jit_entitled` so an entitled/jailbroken build runs the arm64 JIT
  and an un-entitled one keeps `VPOD_NO_JIT`. Device compile is blocked on this
  Mac (swiftc: "unable to load standard library for target arm64-apple-ios15.0"
  from the installed Xcode); simulator/host builds + `test-ios-model.sh` pass.

## Gaps handed on

- vPod Play store: the RepriseOS-homebrew-only list in the Play shelf
  (`games-homebrew.json` now copied into the store Play bundle on macOS) is
  data-ready; the Play shelf UI change to render it (and skip the click-wheel
  archive) is still to do in the VPOD-75/76 lanes.
- Store drive auto-assignment (no folder customisation) and stripping
  Apple-owned games from a seeded drive are not yet implemented in the macOS
  Drive popover; no Apple games are bundled, so nothing is exposed today.
- Android direct build still does not satisfy the self-installed policy
  (no PodBox fork, no catalog) — pre-existing VPOD-87 gap, store only wired.

Note: `tools/{check-bundle.py,store-copy.json,bundle-policy.json}` were copied
untracked into `.cache/wt-android/tools` and `.cache/wt-ios/tools` so those
worktrees' builds can run the checker.
