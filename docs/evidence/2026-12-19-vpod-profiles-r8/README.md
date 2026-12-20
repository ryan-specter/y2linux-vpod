# 2026-12-19 vPod profile sync, drive label, clock import and r8

## Result

Built the first-install package r8:

- Folder: `firmware/out/Iridium-1.0.0-beta.9.3.53-r8-first-flash/`
- Archive: `firmware/out/Iridium-1.0.0-beta.9.3.53-r8-first-flash.zip`
- Archive size: **195,164,858 bytes**
- Archive SHA-256:
  `4d3e780fe39629c077aef4cb833c86bd3793f968e01de5d2b45963a8eb0e69ae`
- Image SHA-256:
  - `Y2ROOT.img`: `69f95bac25f2e41dd6ae83149e2df5f5e1f6c471a18ef9ed39b239b8b49c82ed`
  - `Y2DATA.img`: `fe6f95b6df68bfdd3c549c0351545bf3b620b00051d725b73d2666350e40fa60`
  - `BOOTIMG.img`: `0a90b8ddb05d0c4a733134a43e158034113510cd7dc7408d6fa37980e6b7b9f7`
  - `RECOVERY.img`: `d67520ebc81cb21ac8a4b003131bd8c09212444daecf552973bf8191c1bff1b5`
- `SHA256SUMS` SHA-256:
  `63289f4cf67e1157c9268eed2aa518391bcf0692c3dd192c7f35466f9f0dfa2c`
- `manifest.json` SHA-256:
  `f7b59bb928091bba0c176c054df7738456356b9165d3f4cba5e207b5a3f1fa2a`

The package is revision 8 (update sequence `21008`, channel
`1.0.0-beta.9.3.53-iridium.8`), stamp `vpod-3ec78849730ba5b8`, 491 vPod files.
The r7 first-flash package remains in `firmware/out` as the previous revision.

## What changed

- **vPod profile (`iridium-profile`).** The inserted microSD now carries a
  profile at `/media/sd/.vpod/profile/` (fallback `.vpod-profile` on the vPod
  drive root) mirrored to `/data/podium/profile/`:
  - `host/`: `/data/iridium/{vpod-name,brightness,click,theme,timezone,tz-lat,volume,upscale,rb-usb-fork,vpod-label}` and `/etc/TZ`.
  - `guest/`: `iPod_Control/Device/CFWPreferences` and `.bak`,
    `iPod_Control/Device/Prefs`, `iPod_Control/iTunes/iTunesPrefs`,
    `iPod_Control/iTunes/vpod-name`, `Reprise/Data/Extensions`, and each
    `.rockbox` / `.rockbox-*` build's `config.cfg`, `fixed.cfg` and `eqs`.
  - `restore` runs at conduit start before naming/onboarding: a card profile
    that is new, has a different id (a changed microSD), or is newer than the
    internal store replaces the internal store and applies host settings, guest
    prefs and the encrypted radio keychain to the drive. Same id with a newer
    internal stamp pushes internal back to the card. A blank card with internal
    data is seeded from internal; no profile anywhere adopts the current state.
  - `save` runs after a guest stops (and after Reprise updates / reset setup):
    captures the drive's guest prefs and host settings into internal, then
    writes internal to the card when it is blank or belongs to the same id. A
    card with another profile id is never overwritten.
  - `save-host` runs after host settings, Wi-Fi/Bluetooth pages and names/labels
    change. `forget-guest` runs after a vPod erase/reset: it clears guest prefs
    from the profile and resets the cached label to `IPOD` while keeping host
    settings and the card identity.
- **First-run and Wi-Fi guidance.** Naming onboarding still runs for a card
  with no vPod name. A card with no profile at boot while offline gets a Wi-Fi
  offer even when the name is already known; a card with a profile and an
  online player skips the Wi-Fi page. The RepriseOS update prompt is offered
  only when online. Restore applies the card's keychain before onboarding, so
  an inserted card with Wi-Fi/Bluetooth settings rejoins them.
- **Download preflight.** `prompt_wifi_for_download()` now gates every download
  path before work starts: Rockbox update, RepriseOS online update, vPod reset
  + install, Get Games, Install Firefox, package list update, package upgrade
  and package install. Offline it offers the Wi-Fi page, re-checks the network,
  and returns to the caller with a "Nothing was downloaded" message if still
  offline. The RepriseOS page offers the matching local seed set when Wi-Fi is
  cancelled.
- **Rockbox 6G update target.** `iridium-rbupdate ipod6g` uses
  `https://download.rockbox.org/daily/ipod6g/rockbox-ipod6g.zip`, writes
  `/data/podium/rb/ipod6g/rockbox.bin` and `/.rockbox-ipod6g` on the drive.
  The conduit picks `ipod6g` when that build is installed for the Rockbox
  update page and Reset + install latest.
- **Drive label and rename.** `iridium-fatlabel` reads/sets the FAT32 volume
  label in the primary and backup boot sectors and the root directory's
  volume-label entry (adding one if absent), with bare-volume, MBR and GPT
  discovery; HFS+ is left to the Mac. `iridium-vpod name NAME` updates the
  iPod name as before and now derives/sets the FAT drive label; `iridium-vpod
  label [LABEL]` and `label --from-name [NAME]` read and write it directly.
  Settings has a new **Drive label** row next to **Name**. After a guest
  stops, `iridium-profile save` reads any iTunes-renamed iPod name from the
  drive, refreshes the host cache, derives the FAT drive label and saves both
  to the card.
- **iTunes clock sync.** `firmware/runner/host_clock.h` decodes the 12-byte
  iPod Classic SCSI WRITE BUFFER calendar (big-endian year, zero-based
  day-of-year, signed quarter-hour effective offset, hour/minute/second, DST
  byte). `usb_bridge.c` captures the write-buffer command (opcode `0x3b`, mode
  1, buffer ID 0, high offset byte >= `0x0c`, OUT transfer >= 12 bytes) and
  calls `s5l8702_clock_from_write_buffer()`, which validates the payload, sets
  the host `CLOCK_REALTIME`, logs the conversion and persists with
  `/sbin/hwclock -w -u`. The guest keeps receiving the transfer itself, and
  its `pmu_read` calendar already derives from the host local clock; host
  `S43y2-time` keeps the clock via `ntpd` when the network is Online.
- **Image contents.** `iridium-profile` and `iridium-fatlabel` are shipped in
  `/usr/bin` mode 0755 (and the built files match the image byte-for-byte).
  `podium-conduit` (MD5 `c7535682b3b3353b035f08574574620a`), runner
  (`bfab8d47d56b930beb4e3cb6773c9344`, contains the WRITE BUFFER clock log
  string), `iridium-vpod`, `iridium-rbupdate`, `iridium-keychain` and
  `iridium-fatlabel` in `Y2ROOT.img` all match the local builds.

## Verification

- `docs/evidence/2026-12-19-vpod-profiles-r8/verify.log`:
  - `shasum -a 256 -c SHA256SUMS`: 28 files OK.
  - `unzip -tq`: no errors.
  - `e2fsck -fn` on `Y2ROOT.img` and `Y2DATA.img`: both exit 0.
  - `install.md` and `VPOD-FLASH.md` identical.
  - Seed runner MD5 `bfab8d47d56b930beb4e3cb6773c9344`, seed stamp
    `vpod-3ec78849730ba5b8`, 491 seed files.
  - Image binaries match local builds; modes are 0755.
- `docs/evidence/2026-12-19-vpod-profiles-r8/host-tests.log`:
  - `test-host-clock.sh` passed (UTC/offset/leap/DST vectors and rejected
    malformed payloads).
  - `test-fatlabel.sh` passed (derive, get/set/name, primary+backup boot
    sectors, root label add, MBR, HFS+ refusal, `iridium-vpod label`).
  - `test-profile.sh` passed (first restore, different-card replacement,
    internal-newer push, guest/host save, iTunes rename -> label, blank-card
    seeding, present, foreign-card protection, forget-guest).
  - `test-rbupdate-ipod6g.sh` passed (6G URL target, `rb/ipod6g/rockbox.bin`
    header strip, `.rockbox-ipod6g` copy).
  - Script syntax checks and `git diff --check` passed.
- ARM build via Docker Debian bookworm (`tools/build-poc.sh`) exit 0; notes in
  `arm-build-notes.txt`, package build log in `build.log`.

## Reproduce

Remove any existing `firmware/out/Iridium-1.0.0-beta.9.3.53-r8-first-flash/`
folder and `.zip` first; `make-flash-package.py` refuses to overwrite them.

```sh
tools/build-poc.sh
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
  --ssh-on --key ~/.ssh/y2_ed25519 --iridium-revision 8 \
  --systems reprise,rockbox --no-desktop --no-reborn --no-packages --no-youtube \
  --out firmware/out
```

## Not verified

- The Y2 at `192.168.1.78` was unreachable on 2026-12-19 (ping failed at
  ~15:08Z). No r8 image was flashed or booted on the unit, and no live test or
  camera screenshot was taken.
- The rebuilt r8 runner (`bfab8d47...`, which adds WRITE BUFFER clock capture)
  has not been booted live. r7 shipped the live-tested `c5ef5a88...` runner;
  that file is backed up at `/tmp/runner-y2.c5ef5a88`. The new runner is
  host-tested (clock parser and image presence) only, so guest boot, fresh
  install staging, onboarding screens, Wi-Fi prompt flows, real-card profile
  restore/swap, FAT label on a mounted PC/Mac, and download prompts were not
  observed on the player.
- A real iTunes/Apple host WRITE BUFFER capture was not run: the payload
  parser is checked with known vectors and the bridge CDB match follows the
  documented Classic command (`0x3b`, mode 1, buffer ID 0, offset high byte
  >= 0x0c), but host clock update + `hwclock -w` + guest calendar follow-up
  through an actual sync is unverified on hardware.
- HFS+ drive label updates are intentionally left to macOS; only FAT32 labels
  are written from Linux.
