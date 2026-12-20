# 2026-12-18 vPod profiles, on-device RepriseOS update, screenshots and r7

## Result

Built r7 with the new vPod profile features and live-tested them on the
connected Y2 (`192.168.1.78`):

- Folder: `firmware/out/Iridium-1.0.0-beta.9.3.53-r7-first-flash/`
- Archive: `firmware/out/Iridium-1.0.0-beta.9.3.53-r7-first-flash.zip`
- Archive size: **194,925,508 bytes**
- Archive SHA-256:
  `c77beb70e3668915b978c540852cd4d0a4b031a5f8e3e178e8dd8d766b76f635`
- Image SHA-256:
  - `Y2ROOT.img`: `52266cd8c3aabd85baf19aa51e281eea9876a9c22105080829cfe097c0314ca0`
  - `Y2DATA.img`: `6c77c85259e612a04b8bf4ec77cd3aaa8d116bb62cec97a3aa71acdde9876052`
  - `BOOTIMG.img`: `715615c7edd1bd94bb4cbe2f18f437d2a2c90c0c5c3808e4df5d4221211dc67d`
  - `RECOVERY.img`: `b9824159e165057953768913143c5a94ed4df02a5efac71e6825fd2bf4e33abb`

The package is revision 7 (update sequence `21007`, channel
`1.0.0-beta.9.3.53-iridium.7`), stamp `vpod-ad5419b348775b77`, 489 vPod files.
The r6 package remains in the same `firmware/out` folder as the clean-HEAD
fallback. The package was rebuilt with the startup lock fix in
[`startup-lock-fix.md`](startup-lock-fix.md); that build was host-tested only
because the unit was unreachable.

## What changed

- **vPod naming is shared with iTunes.** `podium-library --name` reads and
  writes the master playlist title in `iTunesDB` (plus the
  `iPod_Control/iTunes/vpod-name` fallback and the `iTunesDB.fake.bak` /
  `iTunesDB.rfs-old` backups when the main DB is empty). `iridium-vpod name`
  wraps it; `--card` reads only the card. The selector reads the name on every
  start and shows it in the Home title bar and Settings > Name.
- **First-run onboarding.** A card with no name gets Welcome -> your name
  keyboard -> an editable suggestion `<Name>'s Y2` -> Wi-Fi -> latest RepriseOS
  update -> ready. A card that already carries a name is adopted without
  asking. The suggestion and the Settings > Name editor open the keyboard with
  the current text.
- **Encrypted radio keychain.** `iridium-keychain` packs `/data/network`,
  `/var/lib/bluetooth` and `/data/bluetooth` into an AES-256-CBC (PBKDF2)
  tar using the Y2 FireWire GUID as the passphrase. It prefers
  `/media/sd/.vpod/keychain.enc`; while that partition is read-only it stores
  `.vpod-keychain.enc` on the vPod drive root. `podium-radio-ctl` saves after
  Wi-Fi/Bluetooth changes; the conduit restores on startup.
- **Volume-chord screenshots.** Pressing Volume Up + Volume Down together takes
  a 480x360 PNG with `iridium-screenshot`, queues it in
  `/data/podium/screenshots/`, and flushes it to the vPod's `/Photos` folder
  when the guest stops (the guest owns the vPod volume while it runs). The
  chord is handled by the conduit, the emulator (guest) and `podium-radio`.
  `iridium-testkeys` gained `volup`/`voldown`.
- **On-device RepriseOS update.** The Home menu has an `Update RepriseOS` row
  with a confirmation page and a live progress bar (`@progress` lines from the
  updater). `iridium-reprise-update.sh` is the shell updater (the image has no
  `python3`): it tries the GitHub API, then falls back to the public
  `/releases/latest` redirect when the unauthenticated API is rate-limited,
  verifies each `.rvx` with SHA-256, and installs the release set into
  `/Reprise/Extensions` with rollback staging. Progress is emitted per file
  so the slow FAT32 copy keeps moving.
- **Wording.** The Quick Menu now says `Restart iPod`, `Shut down iPod` and
  `Power Off Y2`; the selector and settings use `iPod` instead of `guest` in
  visible text. Internal action names and paths are unchanged.

## Post-audit fixes (r7 rebuild)

An audit of the first r7 build found three correctness gaps and several smaller
issues. All were fixed and the package was rebuilt with the same live-tested
`c5ef5a88...` runner:

- **iTunesDB re-signing.** Renaming a native (`mhbd` >= 0x30) DB now recomputes
  the hash58 HMAC-SHA1 at `mhbd+0x58` with the card's FireWire GUID
  (`SysInfo*` / `SysInfoExtended*`), falling back to the Y2 GUID (`--guid`).
  Host and ARM tests on copies of the live DBs match `firmware/poc/sign-db.py`.
- **Keychain save lifecycle.** The conduit saves the keychain after the guest
  stops (and after host Wi-Fi/Bluetooth pages), so Quick Menu changes are
  persisted even though the card is read-only while the guest runs.
- **Bluetooth reload.** Restore kills bluetoothd and waits for the platform
  supervisor to respawn it instead of calling `S40bluetoothd restart`, whose
  stop loop hangs when the supervisor rewrites the pidfile. `S40bluetoothd
  start` is the fallback when nothing respawns it.
- **One Quick Menu screenshot.** The emulator ignores input while
  `podium-radio` owns the panel, so a volume chord makes one PNG, not two.
- **Smaller fixes.** `Update RepriseOS` is only on Home; `--status` reads the
  installed `/Reprise/reprise-version` from the vPod; the updater recovers an
  interrupted `Extensions.old` swap; `vpod_name_refresh` clears stale cached
  names; keychain restore rejects paths outside the three radio folders and
  rejects symlinks/devices; dead code was removed and the duplicate `@progress`
  parser was refactored. The desktop-only `iridium-y2-settings` overlay binary
  was rebuilt (not shipped in the headless r7 image).

## Startup lock fix and gesture change (final r7 rebuild)

An owner report said that starting a guest and then pressing the lock/Power
button left the guest not starting and the host on a blank black screen. The
front end had stale `/run/podium/guest-power` keeping the previous guest's
screen-off state; Power during startup (including after a hidden black frame)
or on an error screen turning hold on and then dropping every key; a false
"Hold Menu to return" hint (`leave_poll()` was a no-op); a first Menu
press-and-hold being ignored until release; and a stopped guest's screen
keeping `visible_seen` set. All of these are fixed. After owner feedback the
final behavior does not use a host hold-Menu exit at all: button holds, Menu
included, reach the guest, **Menu + Select** opens the Iridium Quick Menu
(Left + Right + Play/Pause still toggles upscaling), and Quick Menu >
Advanced > Shut down iPod returns to the selector. The fix, the host test
list, the host Classic guest boot runs (hold at 0 s, 5 s and unlocked after
1 s all reached the first frame with a host runner built from the current
dirty runner tree, not the shipped ARM runner) and the new package hashes are
in [`startup-lock-fix.md`](startup-lock-fix.md). The live tests below are
from the earlier r7 build (whose Quick Menu chord was Left+Right); the final
gesture change was not deployed or tested on the unit because
`192.168.1.78` was unreachable on 2026-12-18 and 2026-12-19.

## Live tests on the connected Y2

The connected unit is running the r5 image; the r7 feature binaries and scripts
were deployed to `/usr/bin` and exercised there. See
[`live-tests.md`](live-tests.md) and the screenshots in `screenshots/`.

Confirmed on hardware:

- Home title `Ryan's iPod` and the `Update RepriseOS` row.
- `Update RepriseOS`: confirmation -> 0% "Checking the latest RepriseOS
  release" -> 80% "Installing RepriseOS v0.5.5" -> "RepriseOS extensions
  installed" (v0.5.5). The GitHub API was rate-limited during the first try;
  the redirect fallback then found and installed v0.5.5.
- Settings > Name keyboard opens with the current name; renaming to
  `Ryan's iPoda` and back updated the card and the cache.
- Onboarding with the card name hidden: Welcome -> name keyboard -> `a's Y2`
  suggestion -> Play edit keyboard prefilled with `a's Y2` -> Wi-Fi skip ->
  RepriseOS skip -> "You're all set" -> Home `a's Y2`. The original name files
  and `Ryan's iPod` were restored afterwards.
- Keychain `save` / `status` / `restore`: 560-byte encrypted file
  (`Salted__` header), restore succeeded, restored file contents matched, no
  mounts left behind.
- Volume chord in the conduit: `conduit: volume chord: screenshot` and a new
  PNG in `/Photos`.
- Volume chord in the RepriseOS guest: `guest: volume chord: screenshot`;
  the queued PNG moved to `/Photos` after the guest stopped and is a valid
  480x360 PNG of the guest's `Connected` screen.
- Quick Menu > Advanced shows `Restart iPod`, `Shut down iPod`,
  `Power Off Y2`; the `Shut down iPod` confirmation stopped the guest and
  returned to the Iridium Home menu.
- The r7 runner (`c5ef5a88...`, the runner already on the unit) boots the
  RepriseOS guest to `Connected / Eject before disconnecting.` with the new
  emulator. A rebuild from the current dirty runner tree (`10b77ba1...`)
  stalled before its first frame and is not shipped; r7 uses the live-tested
  `c5ef5a88...` runner.

## Package checks

- `shasum -a 256 -c SHA256SUMS`: 28 files OK.
- `unzip -tq` on the archive: no errors.
- `e2fsck -fn` on `Y2ROOT.img` and `Y2DATA.img`: both exit 0.
- `install.md` and `VPOD-FLASH.md` are identical.
- Seed runner MD5 `c5ef5a88ff6cdb936dc77134c13a3b6a`; seed stamp
  `vpod-ad5419b348775b77`.
- Binaries and scripts in `Y2ROOT.img` match the built outputs:
  - `podium-conduit` `3bfb7431e9262b90299ed0018e495b44`
  - `podium-emulator` `baebb49b0bf1a7a0b520b115e6f9d3c0`
  - `podium-library` `3874e0059dfff6f1e524eb6132365dd5`
  - `podium-radio` `cf20a16dc276ce2ab40cb4b7b6384b71`
  - `iridium-testkeys` `885cc59744c5d100cd41bb8608b90c0a`
  - `iridium-screenshot` `accfcb9977eceeed49204d364fef356a`
  - `iridium-vpod` `05806ed19be4f17415608ee598d4a286`
  - `iridium-keychain` `7191f506228b0b35a83537fd924c20c2`
  - `iridium-reprise-update.sh` `76cfce593c7f35b1a137b827756ecb3b`
  - `podium-radio-ctl` `a4ae3b24c9473d210756c0ff3b7639af`
  - seed `runner-y2` `c5ef5a88ff6cdb936dc77134c13a3b6a`
- `iridium-keychain`, `iridium-reprise-update.sh`, `iridium-vpod` and
  `podium-radio-ctl` are staged with mode 0755.
- `manifest.json`: `iridium.release_version`
  `1.0.0-beta.9.3.53-iridium.7`, `iridium.update_sequence` `21007`,
  `vpod.stamp` `vpod-ad5419b348775b77`.

## Reproduce

Remove any existing `firmware/out/Iridium-1.0.0-beta.9.3.53-r7-first-flash/`
folder and `.zip` first; `make-flash-package.py` refuses to overwrite them.

```sh
tools/build-poc.sh
# r7 uses the live-tested runner already on the unit (c5ef5a88...) instead of
# the rebuild from the current runner tree (10b77ba1..., which stalled before
# its first frame):
cp /path/to/runner-y2.c5ef5a88 firmware/.cache/poc/runner-y2

export PATH="/opt/homebrew/opt/e2fsprogs/sbin:/opt/homebrew/sbin:/opt/homebrew/bin:$PATH"
TMPDIR="$PWD/firmware/.tmp" python3 firmware/make-flash-package.py \
  --release firmware/.cache/rel/Y2Linux-1.0.0-beta.9.3.53-first-install \
  --ipsw firmware/.cache/ipod/iPod_25.1.3.ipsw \
  --rockbox firmware/.cache/rockbox/rockbox-ipodvideo-4.0.zip \
  --classic-rockbox firmware/.cache/rockbox/ipod6g/rockbox-ipod6g-4.0.zip \
  --classic-reprise firmware/.cache/reprise-0.5.5.bin \
  --classic-osos firmware/guest/classic-2.0.5/osos.bin \
  --classic-rvx firmware/.cache/rvx-seed-20261218 \
  --classic-version firmware/.cache/reprise-0.5.5-version.json \
  --classic-view firmware/.cache/classic-view-20261217 \
  --classic-fw firmware/.cache/classic/qemu/Firmware-38.9.0.5 \
  --radio-firmware firmware/.cache/radiofw \
  --ssh-on --key ~/.ssh/y2_ed25519 --iridium-revision 7 \
  --systems reprise,rockbox --no-desktop --no-reborn --no-packages --no-youtube \
  --out firmware/out
```

## Not verified

- The r7 image was not flashed or booted as a fresh image. Live tests ran on
  the connected r5 system with the rebuilt binaries/scripts and the
  live-tested runner; the r7 images are host-checked only.
- A real iTunes host did not sync a renamed vPod. The `iTunesDB` name parser,
  writer and hash58 re-signing were tested on the host and with the unit's ARM
  `podium-library` against copies of the card's DBs; the actual iTunes
  write-back was not observed.
- Keychain restore was tested as a save/restore round-trip of the current
  settings, not as a restore of different host settings; encryption was
  checked for the `Salted__` header and the absence of a plaintext tar.
  Path validation was tested on the host (Docker) and by refusing a symlink
  keychain on the unit; a valid restore on the unit was tested with the
  upgraded script.
- Onboarding was tested by temporarily hiding the card's name files and
  restoring them; a brand-new, never-named card was not used. The
  `vpod_name_refresh` stale-cache fix was not separately exercised after it
  was made.
- The startup lock fix was not tested on the unit: the Y2 was unreachable at
  15:33Z, 15:52Z and 16:05Z on 2026-12-18. Its checks are the host HAL
  regression test and host runs of the real Classic guest; the ARM binary and
  rebuilt r7 package were host-checked only.
- Guest first-frame timing varied on the unit: one test run presented no
  frames for over 5 minutes, while the old emulator reached frames in ~46 s
  and a clean new-emulator restart reached 10 frames in ~32 s. The slow boot
  was not fully diagnosed; no runner change was made for r7. The new emulator
  keeps the boot screen lit and offers the Menu-hold escape if a guest stalls
  before its first frame.
- Rockbox and OSOS guests were not run for the screenshot chord; the conduit
  and RepriseOS guest were tested.
- The `--classic-view` files are still tied to the owner's microSD layout, as
  in r6; rebuild the view with `tools/classic-real-view` if the card layout
  changes.
- The connected unit's microSD was not removed during these tests; the user
  plans to remove it.
