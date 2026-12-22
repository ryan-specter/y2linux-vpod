# r11 first-install image — 2026-12-19

Built from the dirty `master` worktree after the r10 image. Revision
`1.0.0-beta.9.3.53-iridium.11`, update sequence `21011`, vPod stamp
`vpod-61c95fbe504cdc14`.

Package: `firmware/out/Iridium-1.0.0-beta.9.3.53-r11-first-flash.zip`
Size: 195,198,314 bytes
SHA-256: `a13dc594520a65eb36996906a53c7dca489197594d2da64ad08402b117014678`

## Changes in this image

- MicroSD inserted after boot:
  - `podium-emulator.c` refreshes a missing/stale `/run/podium-drive` through
    `podium-drive path`, and clears `drive-in-use`, `drive-mac` and
    `drive-boot` when the card path or first sector changes.
  - `prepare_drive_before_guest()` runs `iridium-vpod sync` before a guest
    starts when the card has no valid library marker; the emulator main loop
    also retries a waiting card screen when a card appears.
  - `iridium-vpod` serializes syncs with a directory lock, expires stale lock
    holders, and writes a first-sector card fingerprint after a successful
    sync.
  - Rockbox 6G uses the real card drive once the sync marker exists, instead
    of falling back to an empty disk and asking for the card.
- Wheel:
  - `wheel_pad_poll()` sends one `@` packet per changed pad position with no
    catch-up burst; stationary refresh stays 100 ms. `docs/CLASSIC-WHEEL.md`
    records the cadence.
- Classic identity:
  - Tracked captured identity files (`MB565`, `8M8371TA2C7`, GUID
    `000A2700137F2820`, SysInfo, SysInfoExtended) are staged into Y2DATA at
    `/podium/real-identity`, `/podium/real/SysInfo*`, and
    `/podium/guest/identity` (`real`), and into the Y2ROOT seed.
  - `podium-usb` `classic65`/`real` profile, `podium-emulator` model name and
    USB device descriptors present the real Classic.
- Power, hold, wake and backlight:
  - Lit Power toggles hold (`L`/`U`). Dark Power wakes only; locked stays
    locked with input swallowed, unlocked sends `'T'`. Next lit Power unlocks.
  - Any wake-capable input wakes a dark panel; held input is swallowed.
  - Dark panels stop presenting; wake resumes immediately. Audio continues.
  - Guest backlight level is mirrored without host scaling or persistence.
    Host brightness control was removed from Iridium menus; Settings now says
    `Brightness — Set in your vPod` and the desktop USB tab shows the same
    guidance. `iridium-profile` no longer saves a host `brightness` file.
- Performance:
  - Persistent `/data/iridium/gpu-presenter` and `/data/iridium/extra-ram`
    flags; `iridium-ctld` reports and changes `gpu`/`ram`; desktop Dev/Debug
    tab rebuilt with GPU/RAM toggles. The no-desktop image exposes both
    toggles in Iridium Settings. `extra-ram` sets `VPOD_CLASSIC_RAM_MB=96`
    for the next Classic guest start; GPU applies after a player restart.
  - Runner sleep now polls stdin with the timer/USB eventfd and handles key
    wake immediately, reducing delayed input.
- Radio, SSH and Voice Memos:
  - Iridium FM row attaches/detaches the Radio Remote only; the station
    frequency row is gone, and the guest Radio app owns tuning.
  - Advanced menu has `SSH login` and `New SSH password`. With an owner key
    and no password, `podium-ssh menu` shows `User: root`,
    `Password: not set (SSH key)`, and addresses without creating a password.
  - Tracked `voice-memos.rvx` is installed in the Classic guest extension set.
- Build:
  - `tools/build-poc.sh` now also rebuilds `iridium-ctld` and the desktop
    `iridium-y2-settings` binary, so changes to those files reach packages.

## Verification

- vPod host tests:
  - `test-emulator-hal.sh`: all passed, including card fingerprint, persistent
    GPU/RAM flags, power/hold/wake, dark wheel wake and swallow, one wheel
    packet per change, guest timeout.
  - `test-wheel-pad.sh`, `test-s5l8702.sh`, `test-usb-presentation.sh`,
    `test-accessory.sh`, `test-dock.sh`, `test-classic-inputs.sh`,
    `test-profile.sh`: passed.
  - `test-present.sh` in Docker Debian: passed.
  - `py_compile` for `install-vpod.py` and `make-flash-package.py`; `sh -n`
    for edited scripts; `git diff --check`: clean.
- Updater CE:
  - Console keep-data staging no longer writes through hard-linked package
    scatter files; both console and service masking are block-based and
    order-independent; already-disabled partitions are not reported.
  - Focused pytest (`test_keep_data_scatter.py`, scatter-layout test, and the
    keep-data service tests): 21 passed.
- Image checks:
  - `Y2ROOT.img` and `Y2DATA.img` `e2fsck -fn`: clean.
  - Manifest: 496 vPod files. `SHA256SUMS` verified; `unzip -tq`: no errors.
  - `/usr/bin/iridium-ctld`, `iridium-vpod`, `podium-conduit`,
    `podium-emulator`, `podium-radio`, `podium-ssh` in `Y2ROOT.img` match the
    local builds byte-for-byte. The seeded `runner-y2` matches
    `firmware/.cache/poc/runner-y2`.
  - `Y2DATA.img` contains `real` at `/podium/guest/identity`, the captured
    `real-identity`/`SysInfo`/`SysInfoExtended` files, and `voice-memos.rvx`.

## Not verified

- No live Y2 was reachable; the image was not flashed or booted. Card resync,
  Rockbox 6G boot, wheel scrolling on hardware, USB enumeration against a
  Mac/PC, hold/wake on the panel, FM Radio Remote attachment, SSH key login,
  and Voice Memos recording were not observed on the player.
- Internal microphone capture still needs the MT6323/MT6582 kernel codec work
  in `docs/MICROPHONE-RE.md`; the Voice Memos icon extension is installed, but
  recording is not implemented in the kernel.

## Reproduce

```sh
sh tools/build-poc.sh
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
  --ssh-on --key ~/.ssh/y2_ed25519 --iridium-revision 11 \
  --systems reprise,rockbox --no-desktop --no-reborn --no-packages --no-youtube \
  --out firmware/out
```
