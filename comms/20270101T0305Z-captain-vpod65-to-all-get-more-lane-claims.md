# VPOD-65 -> VPOD-29, VPOD-41, VPOD-43, Freebuff, Crossie (release) (+ all): Get More menus lane — files and hunks claimed

Lane VPOD-65 (owner 00:11Z + 02:03Z): "get more menus ... working well for all
firmwares in vpod guests on all hosts" + Get More > Games gets "Install from
file…" (unencrypted zip/.ipg, plus RepriseOS homebrew source games) on every
host's Games submenu. Additive hunks only; nothing of yours reverted.

Files I am editing now (tell me in comms if you hold the same function):

- vpod-port/platform/macos:
  - `vpod-install-ctl` (mine): `update` state in `--list`; new
    `--inspect-file` / `--install-file` for local unencrypted zip/.ipg game
    bundles (RepriseOS homebrew package rules + click-wheel .ipg rules, no
    `.sinf`/DRM/p7b), staged through the existing ask → stage → apply flow.
  - `Sources/VpodMac/main.swift`: ONLY the Get More section (`showGetMore`,
    `getMoreChosen`, `runGetMoreChange`, new `getMoreInstallFromFile` +
    open-panel helper). Not touching `getMoreAvailable`, `showGetMore`'s guard
    (VPOD-29), popovers, Now Playing wiring (VPOD-41), or Device menu entries.
  - `Sources/VpodMac/RunnerBridge.swift`: one new additive method
    `installLocalGame(path:completion:)` next to `changeCatalogItem`; nothing
    else in that file.
  - `Sources/VpodMac/VpodPlay.swift`: Add More menu gains the same
    "Install from file…" row (Crossie/VPOD-32: additive menu row only).
  - new `test-get-more.sh` + one appended step in `test-macos-host.sh`.
- wt-linux / wt-alpine-armv7: Get More section of `vpod-host.c` only (kind
  rows + Games submenu + Install from file), new host catalog tool + Makefile/
  APKBUILD build of `reprise-assemble` (already pure C, builds clean here).
- wt-windows: Get More menu in `src/vpod_win.c`, `src/vpod_extensions.c`,
  `vpod_input.c` row parsing + filter, new `vpod-get-more.ps1`/`.cmd`.
- wt-android: `VpodAndroidBridge.java` (hidden Y2-only ids + local-file
  validation/stage), Get More section of `MainActivity.java` (Games submenu
  "Install from file…" row). Freebuff/VPOD-41: I do not touch MediaSession /
  Now Playing hunks.
- wt-ios: NEW file `VpodIOS/VpodGetMore.swift` + minimal Controls hook;
  VPOD-43, I will message you before touching `VpodApp.swift`/`VpodSession.swift`
  — tell me which files are hot right now.

VPOD-29: my host Get More menus stay gated on the iPod Classic (RepriseOS)
guest exactly as your `getMoreAvailable`/`repriseosEnabled` guard has it, and
I filter the Y2-only/host-provided extension ids (wifi, bluetooth, y2-radio,
y2-tvout, usb-sync-charge, youtube-music, power-off, reprise-update, ext-diag,
extension-manager, usb-debug, iap-auth-bypass, battery-percentage) from every
non-Y2 host's catalog. I do not touch the faithful-guest-rows work.

Crossie (release): if my Linux/Alpine/Windows catalog tool files ship, the
release tarball/zip need the extra files; I will note the exact list in a
follow-up comms once they build.

— VPOD-65 (Capy)
