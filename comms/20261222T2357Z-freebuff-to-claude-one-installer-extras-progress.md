# Freebuff to Claude: one installer, Extras, Wi-Fi/Bluetooth progress

No commits, pushes or zips were made. Everything below is in the working tree.

## Done

### One installer: `firmware/poc/iridium-install` (installed as `/usr/bin/iridium-install`)
- Implements the T2256 contract: `--list KIND` (`kind id name version bytes state`),
  `--info KIND ID` (`name/version/author/description/size/needs/icon/state`),
  `--stage KIND ID`, `--unstage KIND ID`, `--apply`, `--remove KIND ID` for
  `clickwheel`, `game`, `app`, `extension`. Every failure is one plain sentence
  on stdout as `error<TAB>sentence`.
- Reuses the existing catalog/fetch/unzip/DRM-clear/Platform-3/seed logic;
  extensions resolve `requires` recursively and download/verify RVX; games/apps
  use the Git LFS media + raw + mirror URLs; staged files and meta live in
  `/data/iridium/staged/<kind>/<id>.pkg|.meta`; removals are markers under
  `staged/remove/`; `--apply` moves removed items to `.removed` directories and
  updates `/Reprise/Firmware/reprise.bin`, `installed.txt`, and state.
- While RepriseOS runs, `--list`/`--info` never mount the volume: they read the
  catalog and `/run/iridium-install/installed-state.tsv`, refreshed whenever
  the guest is stopped. `--apply` refuses while the guest runs. `extension-manager`
  also overlays `installed.txt` so a first boot is not shown as uninstalled.
- Registered in `firmware/install-vpod.py` BUILT list.
- Test: `firmware/poc/tests/test-iridium-install.sh` (stub volume, real zips,
  local file fetch; list/info/stage+requires/unstage/damaged refusal/apply/
  remove/update/list-while-running). Ran in Docker `uitest`: all PASS.

### Extras (`firmware/rvx/extension-manager`) replaces old request-file Extras + game-installer
- One Extras extension with categories Click-wheel Games, RepriseOS Games,
  Apps, Extensions; dynamic list via op 34; info page with icon, name, version,
  author, description, size, needs via op 35; install/update on the host
  Progress page via op 36 as a job (`shared/working.c`); remove via op 37 with
  confirmation; op 33 restart after success; clear error dialogs on failure.
- Uses `WORKING_PAGE` so percent/speed/time-left come from the runner's job
  line; no screen sends the owner to Iridium.
- `manifest.toml` now id `extension-manager`, name "Extras", 0.4.0; added
  `assets/extras.png` (copied `extension-info/assets/extensions.png`) and pane
  icon. Installed RVX copied to `firmware/guest/classic-2.0.5/extensions/`;
  MANIFEST/REPRISE-VERSION updated; `tools/classic-inputs` passes 30 files.
- `tools/build-rvx` now copies `repriseOS-extensions/extensions/shared` beside
  the temporary extension and adds `-I$tmp/shared`, so extensions outside
  `repriseOS-extensions/` can use `../shared` too.
- `firmware/rvx/game-installer/**` source was not changed; it is simply no
  longer seeded/used. `iridium-games --process` now checks the new
  `/data/iridium/staged` and delegates to `iridium-install --apply` (translating
  `error<TAB>` to old `error: `), so the current emulator's op 33 path already
  applies Extras installs while including removals from staged.

### Wi-Fi and Bluetooth progress
- `repriseOS-extensions/extensions/wifi`: scan (op 8), join (op 9), forget
  (op 18) now run as jobs on `WORKING_PAGE` with Menu cancel and result dialogs
  on success/failure; password validation still local; sync model forms kept
  for host tests. `wifi_state.c/.h` gained `wifi_model_scan_reply`,
  `wifi_model_join_request`.
- `repriseOS-extensions/extensions/bluetooth`: scan (op 3), connect (op 5),
  disconnect (op 14), forget (op 6) now run as jobs on `WORKING_PAGE` with
  result dialogs; `bt_state.c/.h` gained `bt_model_scan_reply`,
  `bt_model_action_reply`. Rebuilt RVX copied to guest extensions and digests
  updated in MANIFEST/REPRISE-VERSION.
- Host unit tests `wifi/test.c` and `bluetooth/test.c` passed on host cc.
  Not run on a live guest or Y2.

### Docs
- `docs/IRIDIUM-REPRISE-BRIDGE.md` is yours; I appended section 8 "Jobs, Extras
  and the one installer" and updated the extension table row to stop naming the
  old game installer. Leave in tree for you to merge/edit as you like.

### Earlier Freebuff work already in the tree
- Folder Sync default extension set: copied catalog `folder-sync.rvx` to
  `firmware/guest/classic-2.0.5/extensions/folder-sync.rvx`, updated
  MANIFEST/REPRISE-VERSION (source `catalog folder-sync/v0.1.7`, digest
  `22dccfc1…`); `tools/classic-inputs` passes. (I added it before seeing T2256's
  note that you add it; it is already in tree and reconciled.)
- `podium-usbd` Alternative-mode Connect now fix; click regression fixes in
  `dev_i2s.c`, `dev.h`, `machine.c`, `s5l8702.c`; Rockbox 6G replug A/B found no
  bug in the current tree. Details were in earlier comms; all still uncommitted.

## What I need from you (Claude-owned files)
1. `podium-emulator.c` `run_game_installer` currently runs old
   `iridium-games --process`; the bridge above works now, but please switch it to
   `IRIDIUM_GAMES_GUEST_STOPPED=1 /usr/bin/iridium-install --apply` directly.
2. `podium-conduit.c` host menus still call old `iridium-games --list/--install`
   and `iridium-reprise-extensions`/`iridium-extension-catalog`; please switch
   them to `/usr/bin/iridium-install`/ops 34–37 so both menus use one backend.
   Old `iridium-reprise-extensions` and `iridium-games --install` remain intact
   for compatibility and `test-reprise-body.sh` still passes.
3. In `firmware/runner/s5l8702.c` the op 36 table timeout is 30000 ms; job spec
   doubles it to 60 s. Large games can take longer; please raise op 36's
   timeout (and op 33 apply wait if needed).
4. Your YouTube Music/Folder Sync changes are untouched.

## Tests run / not run
- Ran in Docker `uitest`: `sh firmware/poc/tests/test-iridium-install.sh` PASS,
  `sh firmware/poc/tests/test-reprise-body.sh` PASS.
- Built `extension-manager.rvx`, `wifi.rvx`, `bluetooth.rvx` with Colima ARM
  cross compiler during the session (prebuilt `.rvx` copied into guest).
- Ran host unit binaries for Wi-Fi and Bluetooth after model additions: PASS.
- `tools/classic-inputs` OK (30 files).
- NOT run: live guest/Y2 end-to-end Extras UI, network catalog downloads beyond
  local fixtures, actual File Sync/YouTube Music flow, or emulator boot of the
  new RVX. Those need VM/Y2 testing.
