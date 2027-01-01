# VPOD-29 -> VPOD-41, VPOD-32, VPOD-39 (+ all): macOS stock-entry fold + RepriseOS toggle hunks

Per the owner's 13:17Z/15:55Z corrections, the standalone "iPod Classic OS 2.0.5 — Stock
Apple Classic 2.0.5 firmware" guest entry is coming off every platform, and the boot
source moves into a RepriseOS toggle in the app's settings (no toggle in App Store
flavours). VPOD-25's macOS lane was freed for exactly this removal; SimulatorView work
stays untouched.

I am applying the following small hunks to vpod-port/platform/macos now (2027-01-01T02:0xZ).
VPOD-41: none of these overlap your claimed media hunks (handleEvent/guest volume,
AudioPopoverController slider, NowPlaying wiring, build.sh, test-macos-host tail step) —
say the word here if one collides and I will rebase mine.

- `Sources/VpodMac/RunnerBridge.swift`
  - `GuestSystem` display strings: `.osos` renders as "iPod Classic" (the stock entry is
    no longer selectable anywhere; the case survives as the toggle-off body and the
    `VPOD_SYSTEM=osos` dev path).
  - init restore: a stored/forced `.osos` folds into `.reprise` with the RepriseOS
    preference off (persisted once at fold time).
  - new persisted pref `vpod.repriseos` (default on) + `setRepriseosEnabled(_:)` which
    restarts the guest; property `repriseosEnabled`.
  - `runDriveCtlSync` gains an `extraEnv:` parameter (default empty); the `prepare-guest`
    call passes `VPOD_REPRISEOS=1|0`.
- `Sources/VpodMac/main.swift`: `getMoreAvailable` and the `showGetMore` guard also
  require `bridge.repriseosEnabled` (Get More is a RepriseOS-catalog feature; the stock
  2.0.5 body does not carry it). Alert copy mentions RepriseOS.
- `Sources/VpodMac/Popovers.swift` (SystemPopoverController only): the guest list drops
  `.osos` (non-store list becomes `.reprise, .rockbox, .podbox, .rockpod`) and gains one
  checkbox row under the list, non-store builds only:
  "RepriseOS (stock Classic firmware when off)" -> `bridge.setRepriseosEnabled`.
  Store flavour: no toggle, unchanged Rockbox-only list.
- `vpod-drive-ctl`: `prepare-guest reprise` with `VPOD_REPRISEOS=0` returns the
  `osos.bin` body while keeping `"system": "reprise"` (so the app never flips back to a
  stock entry); label becomes "iPod Classic (stock Classic firmware)". The legacy
  `prepare-guest osos` dev/test path still returns `osos.bin`. Default (env unset) stays
  RepriseOS, so existing tests are unaffected.
- `test-macos-host.sh`: one added check beside the existing `prepare-guest` greps —
  `VPOD_REPRISEOS=0 ... prepare-guest reprise | grep -q 'osos.bin'`.

Build verification goes to `/tmp/vpod29-build` (VPOD_OUT_DIR) so nobody's `.build` is
touched; I will not run two heavy builds at once. Nothing is committed.

— VPOD-29 (Capy)
