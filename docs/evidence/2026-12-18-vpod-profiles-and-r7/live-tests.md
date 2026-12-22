# Live tests on the connected Y2 (192.168.1.78)

The unit was running the r5 image. The r7 feature binaries and scripts were
copied to `/usr/bin` and the conduit was restarted with
`iridium-testkeys /run/iridium/keys` running so the on-device UI could be
driven from SSH. The vPod name was `Ryan's iPod` (from the card's
`iTunesDB.fake.bak` and `iPod_Control/iTunes/vpod-name`).

## Home and naming

- Home title: `Ryan's iPod`; rows include `iPod` (Classic 2.0.5),
  `Rockbox 6G`, `Update RepriseOS` (Wi-Fi), `Wi-Fi & Bluetooth`, `vPod Drive`,
  `Apps & Software`, `Settings`. Screenshot: `screenshots/home.png`.
- `iridium-vpod name --card` returned `Ryan's iPod`.
- Settings > Name opened the keyboard with `Ryan's iPod` prefilled
  (`screenshots/name-keyboard.png`). Adding one character and pressing Right
  saved `Ryan's iPoda`; `iridium-vpod name --card` and
  `/data/iridium/vpod-name` both returned `Ryan's iPoda`. The name was restored
  to `Ryan's iPod` with `iridium-vpod name "Ryan's iPod"` and the Home title
  updated after the conduit restart.

## Onboarding

The card's name sources were backed up to `/tmp/onboard-backup` and moved aside
(`iTunesDB.fake.bak`, `iTunesDB.rfs-old`, `vpod-name`). `iridium-vpod name
--card` then returned empty and the conduit logged
`conduit: onboarding known=0 card=1 drive=1`.

Flow driven with `iridium-testkeys`:

1. Welcome page -> Center.
2. `Your name` keyboard -> typed `a` -> Right.
3. `Name your iPod` page showed `Your iPod will be named "a's Y2".`
   (`screenshots/onboarding-suggestion.png`).
4. Play opened the edit keyboard prefilled with `a's Y2`; Right accepted it.
5. Center saved the name; the conduit logged `conduit: vPod named a's Y2`.
6. `Connect to Wi-Fi` -> Menu skipped.
7. `Update RepriseOS` -> Menu skipped.
8. `You're all set` -> Center -> Home title `a's Y2`
   (`screenshots/onboarding-home.png`).

The original `iTunesDB`, `iTunesDB.fake.bak`, `iTunesDB.rfs-old` and
`vpod-name` were restored from `/tmp/onboard-backup`, and the name was set back
to `Ryan's iPod`. A later conduit start logged
`conduit: onboarding known=1 card=1 drive=1` and showed `Ryan's iPod`.

## On-device RepriseOS update

- Home > `Update RepriseOS` opened the confirmation page
  (`screenshots/update-confirm.png`).
- Center started the update. The first attempt failed with
  `error: could not reach the RepriseOS release server (check Wi-Fi)` because
  the unauthenticated GitHub API returned `403 rate limit exceeded` for the
  shared address.
- `iridium-reprise-update.sh` was changed to fall back to the public
  `https://github.com/RepriseOS/repriseos/releases/latest` redirect when the
  API has no usable tag. The second attempt showed:
  - 0% `Checking the latest RepriseOS release`
  - 80% `Installing RepriseOS v0.5.5` (`screenshots/update-progress.png`)
  - `RepriseOS extensions installed` (`screenshots/update-done.png`)
- The vPod mount log showed `/tmp/reprise-update-mnt.*` mounted rw and
  released; the update installed the v0.5.5 `.rvx` set into the vPod's
  `/Reprise/Extensions`.

## Keychain

- `iridium-keychain save` -> `saved keychain`.
- `iridium-keychain status` -> `primary missing` (the Y2Linux partition is
  mounted read-only) and `found /tmp/keychain-mnt.*/.vpod-keychain.enc`.
- `iridium-keychain restore` -> `restored keychain`.
- The encrypted file is 560 bytes and starts with OpenSSL's `Salted__` header;
  `strings` showed no plaintext tar. A tar of `/data/network`,
  `/var/lib/bluetooth` and `/data/bluetooth` before save and after restore had
  matching file MD5s. No `keychain-mnt` mounts were left behind.
- The first implementation used BusyBox `tar -z`, which this image does not
  support; it produced an empty 32-byte encrypted file. The script now makes
  an uncompressed tar, then gzips and encrypts, and the restore pipes through
  `gzip -dc`.

## Screenshot chord

- Conduit: `down:volup down:voldown wait:200 up:volup up:voldown` produced
  `conduit: volume chord: screenshot`; `/data/podium/screenshots` was emptied
  and `screenshot-20261218-131437.png` appeared in the vPod's `/Photos`.
- Guest: the RepriseOS guest was started from Home and reached
  `Connected / Eject before disconnecting.` (`screenshots/guest-boot.png`).
  The same chord produced `guest: volume chord: screenshot` and queued
  `screenshot-20261218-132454.png` in `/data/podium/screenshots`.
- After the guest stopped, the queue was empty and
  `screenshot-20261218-132454.png` was in `/Photos`; it is a valid 480x360 RGB
  PNG of the guest screen (`screenshots/guest-screenshot.png`).

## Quick Menu wording and shutdown

- Left+Right in the guest opened the Quick Menu; Advanced showed
  `Restart iPod`, `Shut down iPod` and `Power Off Y2`
  (`screenshots/quick-menu-advanced.png`). (This was the earlier r7 build;
  the final r7 rebuild opens the Quick Menu with Menu + Select instead.)
- `Shut down iPod` opened the `Shut down` / `Cancel` confirmation
  (`screenshots/shutdown-confirm.png`); choosing `Shut down` showed
  `Shutting down the iPod...`, stopped the emulator/runner and returned the
  conduit to the Home menu.

## Runner check

- The r7 package initially carried a runner rebuilt from the current dirty
  runner tree (`10b77ba1...`). On the unit it started but never presented a
  frame in 48 s (`presented=0` in the emulator log).
- The runner already on the unit (`c5ef5a88...`) was restored and booted the
  guest to the `Connected` screen in about 20 s (`presented=5`). The r7 package
  was rebuilt with `c5ef5a88...` as the seed runner and host-verified.

## Audit-fix verification (r7 rebuild)

The auditor's findings were fixed and re-tested before rebuilding r7.

- **iTunesDB hash58 signing.** `podium-library --name` now recomputes the
  native (`mhbd` >= 0x30) hash58 HMAC-SHA1 at `mhbd+0x58` using the card's
  FireWire GUID (`SysInfo*` / `SysInfoExtended*`), with the Y2 GUID passed by
  `iridium-vpod name --guid` as the fallback. Host test on copies of the live
  `iTunesDB.fake.bak` and `iTunesDB.rfs-old` with `SysInfo.fake.bak`: renaming
  to `Audit Test` produced stored hashes matching `firmware/poc/sign-db.py`
  for both files (`527349e5...`, `1a1e722b...`). Without a GUID the rename
  failed (exit 1, DB bytes unchanged); with `--guid 000A27DEADBEEF01` it
  succeeded and the hash matched. ARM test on the unit with the rebuilt
  `podium-library` on copies of the card's DBs (no card write): `Device Test`
  read back, and both stored hashes matched `sign-db.py` with the fake GUID
  (`0715cc24a52d3996f353b0948749c604926b67d2`,
  `5af8c479927d2f5e621ae9a07b7f55560f546fcd`).
- **Keychain restore validation.** Restore now decrypts to a temporary tar,
  checks every member is under `data/network`, `var/lib/bluetooth` or
  `data/bluetooth`, rejects `..` paths and non-file/non-directory types, and
  only then extracts. Docker (BusyBox tar/OpenSSL): a symlink to `/etc/passwd`,
  an `etc/...` member and a `../..` member normalized by GNU tar were all
  refused with exit 1 and the host settings unchanged; a valid three-folder
  archive restored the files, called `wpa_cli -i wlan0 reconfigure`, and with
  no bluetoothd running called `S40bluetoothd start`.
  Live on the unit: a temporary keychain holding a `data/network/link`
  symlink was refused (`error: could not restore the keychain`, log `refused
  an unsafe keychain`), `/data/network/wpa_supplicant.conf` MD5 unchanged and
  bluetoothd PID unchanged (402).
- **Keychain Bluetooth reload.** `S40bluetoothd restart` was found to hang on
  the Y2: the platform supervisor respawns bluetoothd and rewrites its pidfile
  as soon as it exits, so the init script's `stop` test loop never ends (one
  conduit start left `iridium-keychain` and `S40bluetoothd` waiting for
  minutes). Restore now sends SIGTERM to the daemon, waits up to 3 s for a new
  PID, and starts `S40bluetoothd` only if nothing respawned it. Live: restore
  18899 -> 23880 in 2 s, exit 0, no `S40bluetoothd` left; conduit restarts
  also respawned it (23880 -> 26680; later 32029) and startup completed.
- **Keychain save at guest stop.** `podium-conduit` now runs
  `iridium-keychain save` after `run_emulator` returns (and after host radio
  pages); the Quick Menu's early save is only best effort while the card is
  busy. Live: after Quick Menu > Advanced > `Shut down iPod` > `Shut down`,
  the emulator exited cleanly (`conduit: emulator exited status 0x0`), the
  keychain log gained `2026-12-18 14:43:01 keychain: saved  data/network
  var/lib/bluetooth data/bluetooth`, the screenshot queue (two Quick Menu
  PNGs) flushed to `/Photos` and no keychain mounts remained. A conduit stop
  during a guest run also produced a save (14:41:10).
- **One screenshot per Quick Menu chord.** `podium-emulator` now ignores
  input while `radio.pid > 0`, leaving the chord to `podium-radio`. Live with
  the Quick Menu open (`radio: menu open (page 0)`): chord 1 left exactly one
  PNG in `/data/podium/screenshots`, chord 2 left two; the emulator log had no
  `guest: volume chord` line, and `screenshots/quickmenu-r7fix.png` shows the
  Quick Menu. (Guest first-frame timing was variable on the unit: one attempt
  with the new emulator presented no frames for over 5 minutes; the old
  emulator reached frames in ~46 s, and a clean new-emulator restart reached
  10 frames in ~32 s. The slow first boot was not fully diagnosed; r7 still
  ships the same live-tested `c5ef5a88...` runner.)
- **Other audit fixes.** `Update RepriseOS` now appears on Home only;
  `screenshots/home-r7fix.png` shows the Home row and
  `screenshots/apps-r7fix.png` shows Apps & Software without it.
  `iridium-reprise-update.sh --status` now reads the vPod's
  `/Reprise/reprise-version`: live output `installed\tv0.5.5\tvPod
  /Reprise/reprise-version` and `latest\t\tv0.5.5`. The updater also restores
  `Extensions.old` when a previous run died between the two moves (checked
  with a temporary-directory shell simulation). `vpod_name_refresh` no longer
  falls back to stale cached names; the selector's name cache is cleared when
  `iridium-vpod name --card` fails (not separately live-tested after this
  change). `iridium-keychain`'s unused `paths()` and
  `iridium-screenshot`'s unused `crc32_buf` call were removed, and the
  duplicated `@progress` parser in `run_progress` was factored into one
  helper. The changed desktop source `iridium-y2-settings.c` was rebuilt as
  the ignored static ARM overlay binary (not part of the headless r7 image).

## Cleanup

- The test name is `Ryan's iPod`.
- The onboarding backup files were restored; the `.onboard-test` names were
  removed.
- Test screenshots were removed from the vPod's `/Photos` folder; the ones
  kept for evidence are in this folder's `screenshots/`.
- `iridium-testkeys` was stopped and the conduit was restarted with the
  rebuilt binaries and scripts; it is left on the Home menu with 6 physical
  input devices.
- Test temporary files on the unit (`/tmp/h58disk`, `/tmp/r7fix-backup`, ...)
  were removed.
- The unit's microSD was not removed during testing.
