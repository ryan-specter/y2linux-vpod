# Packages and what they start

Every flash carries the same complete firmware base. The package builder
chooses which experience the player defaults to, and a preset only sets the
default boot target and the menu rows the player exposes:

| Experience | Boots into | The Iridium menu is for |
| --- | --- | --- |
| `iridium` | the selector: RepriseOS, Rockbox 6G, PodBox, RockPod and iPod Classic 2.0.5 (plus Desktop when staged) | choosing a Classic system and every tool |
| `vpod-reprise` | RepriseOS, straight away | Start RepriseOS, Get More, Settings, Power Off Y2 |
| `vpod-rockbox` | Rockbox 6G, straight away | the same for Rockbox 6G |
| `vpod-podbox` | PodBox, straight away | the same for PodBox |
| `vpod-rockpod` | RockPod, straight away | the same for RockPod |
| `vpod-classic` | the iPod Classic 2.0.5 software, straight away | the same for iPod Classic |
| `ipod` | RepriseOS, straight away | an older preset; use `vpod-reprise` |
| `rockbox` | a Rockbox build for the iPod Video | porting work on the Video machine |
| `desktop` | the Linux desktop, straight away | |

Every preset stages the same complete Classic base, whatever its experience:
RepriseOS, Apple's unencrypted 2.0.5 OS image, the iPod Classic 2.0.5 firmware
partition, Rockbox 6G, PodBox and RockPod (each at `/data/podium/rb/<id>` with
its `label`, `url`, `classic` marker and drive folder `/.rockbox-<id>`), the
stock `/.rockbox` placeholder, the RVX extension set and release metadata, and
the desktop when `--desktop-root` is given (unless `--no-desktop` is passed).
The `/data/podium/experience` contract only chooses the default boot target and
which rows and features the Iridium menu exposes; a preset never removes a
payload. A player can therefore be re-onboarded or switched to another
experience offline from the package it already has. The builder refuses a
package missing any part of the base; the three Classic Rockbox zips default to
the copies `tools/fetch-first-install-inputs` keeps under
`firmware/.cache/ci-inputs/`.

CI's shared `--classic-*` inputs are honoured for every preset; the Classic-only
presets (`iridium` and the `vpod-*` spins) ignore Video OS and Video Rockbox
inputs and `--seed-dir`. The site copy still de-emphasises Iridium Full and
steers daily users to the single-firmware packages. The `vpod-*` release spins
boot straight into one firmware and hide the desktop, Firefox and package
keeper from the menu, so the player is left to the target firmware; SSH ships
off, logs in with a username and password, and every build has the Wi-Fi SSH
and USB SSH switches in Settings and in the Quick Menu. The Rockbox spins are
`vpod-rockbox` (Rockbox 6G), `vpod-podbox` (PodBox) and `vpod-rockpod`
(RockPod).

The point of the narrower ones is a firmware package that behaves like a
dedicated device: someone porting an iPod firmware gets a Y2 image that starts
their firmware, shows their splash, and keeps the Iridium menu only for the
parts a real iPod never had — Wi-Fi, Bluetooth, FM radio, USB control, SSH and
the player's own tools. No desktop, no Reborn, no picker in the menu; the other
firmwares stay in the image for a later switch.

## Building one

The steps from a fresh clone, with the inputs, are in the guide
[y2-ipod-firmware](../.agents/skills/y2-ipod-firmware/SKILL.md). The command for a
release flavour is short, because every input has a default place:

```sh
python3 firmware/make-flash-package.py --release "$RELEASE_DIR" \
    --experience vpod-reprise --no-desktop --no-owner-key --out firmware/out/reprise

# Iridium Full, with the Linux desktop
python3 firmware/make-flash-package.py --release "$RELEASE_DIR" \
    --experience iridium --no-owner-key \
    --desktop-root firmware/.cache/iridium/desktop-root.tar --out firmware/out/iridium
```

It runs on Linux and macOS with Python 3 and e2fsprogs. A package with the desktop needs
root on Linux or a container, because an older `mke2fs` cannot read an archive.

`firmware/iridium-build.py` is a front end for the four presets `iridium`, `ipod`,
`rockbox` and `desktop`, with `--dry-run`; `firmware/iridium-build-gui.py` shows the same
as a form in the browser, on this computer only.

## What the flags mean

| Flag | Effect |
| --- | --- |
| `--experience` | the preset: one of the nine in the table above |
| `--single MODE` | start this one: `reprise`, `classic`, `rockbox:<id>`, `desktop` |
| `--systems LIST` | what the menu may start; name the `--single` one too |
| `--label TEXT` | its name in the menus, at most 23 characters |
| `--package-name NAME` | the name of the folder and the zip |
| `--splash IMAGE` | the start picture, 4:3, 320x240 to 480x360 |
| `--classic-reprise`, `--classic-osos`, `--classic-rvx`, `--classic-version` | other files in place of the RepriseOS set and Apple's 2.0.5 image |
| `--classic-rockbox`, `--classic-podbox`, `--classic-rockpod` | other zips for the three Rockbox places |
| `--rockbox-build ID=ZIP=NAME\|DETAIL\|URL` | one more Rockbox build |
| `--classic-fw FILE` | Apple's 2.0.5 firmware partition, required |
| `--iridium-revision N` | raise it for each build you publish on one Y2Linux release |
| `--no-desktop` | leave the Linux desktop out |
| `--no-owner-key` | put no SSH key in; always for a package you publish |
| `--ssh-on`, `--wifi-ssh-guest` | SSH from the first start; never for a package you publish |
| `--no-remote` | SSH and VNC can never run on this player |
| `--no-youtube`, `--no-wireless-audio`, `--no-packages` | hide that feature |
| `--radio-firmware DIR` | the checked Wi-Fi, Bluetooth and FM files |
| `--no-zip` | the folder only |

`--fw-name`, `--fw-description` and `--updater-icon` are accepted, but nothing is written
for the last two.

### Remote access

A published package has SSH **off**, but the owner can turn it on: **Settings > Remote
Access** shows the login and the switches. No preset takes that away. Only a build made
with `--no-remote` does: its contract says `remote=no`, and SSH and VNC never start,
whatever other switches say. The builder refuses `--ssh-on` together with it.

There is deliberately no flag that keeps the USB network beside disk mode: an iPod on the
cable never carries one.

## The contract on the player

The builder writes `/data/podium/experience` into the first-boot seed; the
selector reads it once at start. It is a plain text file, so an owner can edit
it on the player and the next boot follows it.

```text
# Written by the package builder. Edit on the player; read at boot.
single=rockbox
label=MyRockbox
systems=rockbox
desktop=no
reborn=no
remote=no
packages=no
youtube=yes
wireless=yes
splash=splash.fb
```

| Key | Meaning |
| --- | --- |
| `single` | mode started at power-on; an unknown mode is ignored |
| `label` | the firmware's name in the menus |
| `systems` | allowed modes; an entry matches whole or as the prefix before `:` |
| `desktop` | `no` removes the Desktop row, the VNC settings and the desktop login path |
| `reborn` | `no` removes Reborn |
| `remote` | `no` seals the player: no SSH or VNC, and no SSH or VNC rows in Settings or Help |
| `packages` | `no` removes the package keeper |
| `youtube` | `no` removes the YouTube downloader row |
| `wireless` | `no` removes the AirPlay/DLNA/Cast row |
| `splash` | file name under `/data/podium` for the image behind the boot screen |

A missing feature key means `yes`, so contracts written before these keys
existed keep every feature.

A package without the file behaves exactly as before: the full selector,
remembered system, auto-start switch, desktop and VNC settings.

A flash from one flavour to another updates the startup boot preference to the
flavour the flashed package came in with. `S90conduit` compares the seed's
contract with the contract the player is running; when the single-firmware
target (or selector) differs, it replaces `/data/podium/experience` with the
package's contract and resets `/data/podium/mode` and `/data/podium/autoboot`
to the package default: the single system's mode, an explicitly seeded
`--default-mode`, or the selector. A same-flavour update keeps the owner's
contract edits and start choice. The vPod Drive, card, music and profiles stay
untouched, and every package still carries the complete firmware base. The
`iridium-flavour set` developer tool records the same mode when it switches
flavour on a running player.

### What single mode looks like

At power-on the chosen system starts without the selector. Inside the guest
the player's own gestures stay available: **Menu + Select together** opens the
Quick Menu over the guest, which is where USB connection, microphone, FM
radio, the wireless tools and **Shut Down iPod** (back to the
Iridium menu) live. Button presses and holds, Menu included, go to the guest,
so the firmware sees its own long presses. On the Y2's wheel the chords use
the same keys the guest sees as Back, Center, previous/next and Play; the
guest is sent their releases when a chord resolves, so it does not see a
stuck key.

The host gestures obey the guest's hold switch. While the firmware shows its
padlock, the front end drops every other guest key and wheel input, lit or
dark: Menu + Select does nothing, Left + Right + Play/Pause does nothing and
a menu request from a firmware hook is refused. Power still toggles hold, and
the volume screenshot chord still works. Clearing the lock does not complete a
chord that began under it; the keys must be pressed again. While no running
guest owns the panel, a Power press that would turn hold on is ignored, so a
lock cannot trap the boot screen. This is what stops a pocketed player from
opening Bluetooth settings or changing the guest's state.

The menu then has one row for the firmware (**Start <label>**) beside Get More, Settings
and Power Off Y2. The other firmwares of the package stay hidden.

## The splash

`--splash` takes a 4:3 image between 320×240 and 480×360. The builder converts
it once, on the computer, to the panel's raw 480×360 little-endian BGRA frame
and stages it as `/data/podium/splash.fb` (the original is kept beside it,
under its own name, in the same folder). The front end draws it behind the
loading throbber from the moment the packaged system is selected until the
guest's first frames arrive, so a firmware package shows its own identity
rather than the generic Apple logo loading screen. Progress pages for longer
maintenance work keep the Iridium title bar and progress line: they are the
player's own chrome and they report progress honestly.

The image is never cropped. A 4:3 source scales to the panel exactly; anything
else is refused with its size in the message. This is the vPod boot screen, not
the kernel's boot logo: the kernel splash is part of the Y2Linux release and is
not changed by a package build.

## Your own firmware

vPod runs iPod Classic firmware: Rockbox builds for the `ipod6g`, and firmware built on
Apple's decrypted 2.0.5 software. Encrypted images are not accepted, and this project
decrypts none. What is accepted, how to check it and how to build the package is in
[y2-ipod-firmware](../.agents/skills/y2-ipod-firmware/SKILL.md).

The older iPod Video machine is still there for porting work: `--ipsw`, or `--osos` with
`--firmware`, and the `rockbox` preset with an `ipvd` build. The `iridium` and `vpod-*`
presets ignore those inputs.

A firmware that uses a part of the hardware which the runner does not model shows the
same limit in every package. Repair that in the runner, for all of them.

## Radio firmware is inside the image

Every package carries the nine reviewed Wi-Fi, Bluetooth and FM files in the
first-boot seed at `/usr/share/podium/seed/podium/radiofw/`. `S90conduit`
copies them to `/data/podium/radiofw`, verifies `SHA256SUMS`, and installs them
through the platform's own installer (or copies the set itself and restarts
the connectivity service). A freshly flashed player therefore never needs a
`system.img` transfer, whether it is the full Iridium image or a firmware-only
one. The builder refuses a package whose radio set is missing or altered;
`--no-radio-firmware` exists for development builds and says so in its output.

## What the build checks

The builder runs the same checks as the full image, and they are the reason a
package is not published until they pass:

- `radiofw/SHA256SUMS` verifies file by file.
- The staged framework is hashed into a stamp, so the same inputs give the
  same vPod stamp.
- `Y2ROOT.img` is injected with `debugfs` and checked with `e2fsck -fn`.
- `BOOTIMG` and `RECOVERY` are verified at the byte level against the release
  (headers, payload boundaries, ramdisk, manifest), including the update
  sequence when `--update-key` is used.
- The folder's `SHA256SUMS` covers every file, and the zip is made only after
  those checks pass.

`firmware/poc/tests/test-experience-presets.py` builds all nine presets from small
pretend inputs, reads the contract back out of the images, and checks that each carries
the whole base. Run it as root on Linux or in a container. On 2026-12-25 it passed, and a
package for an own Rockbox build was made on a Mac from a clean copy of this tree. A
passed build says nothing about the first start: that needs a Y2.

## Rockbox on a FAT32 card, and its updates

Rockbox builds have no HFS+ driver, so a Rockbox guest needs a FAT32 vPod
drive. The conduit enforces that before one starts:

- `systems_scan()` lists every installed Rockbox build folder (`ipod6g`,
  `podbox`, `rockpod`, or any other id with `rockbox.bin`) once, by its
  `label` file; `rockbox_fork()` knows `ipod6g`, `podbox` and `rockpod` without
  a URL file and accepts another fork when `/data/podium/rb/<id>/url` exists.
- `package_rockbox_only()` and `package_wants_fat32()` recognize a Rockbox-only
  spin or a Rockbox target mode. `drive_is_mac()` reads the vPod drive's table
  (and the inner iPod disk) to spot an HFS+ drive.
- `onboarding_run()` and the selector route a Rockbox target on an HFS+ drive
  through `rockbox_fat32_setup()`: it explains why, then opens
  `card_setup_wizard(..., fat32_only=1)`, which fixes the host format to Windows
  (FAT32) and says so before the card is erased. A Rockbox-only first-install
  package on a card this Y2 has never recorded also runs onboarding, so a fresh
  card is named, formatted and connected to Wi-Fi before `onboarding_firmware`
  fetches the latest build.
- `guest_ready_for_mode()` refuses a Rockbox mode while the drive is HFS+.

Updates on the player go through `iridium-rbupdate <id>`; it prints
`@progress ...` and calls `iridium-fetch`, whose `@download DONE TOTAL NAME`
lines drive the progress bar. The three Classic ids update from their published
releases: `ipod6g` from `https://download.rockbox.org/release/4.0/rockbox-ipod6g-4.0.zip`,
`podbox` from `anthonyfletcher/podbox`'s latest GitHub release and `rockpod`
from `nuxcodes/rockpod`'s latest GitHub release (each `rockbox-ipod6g.zip`).
A staged `/data/podium/rb/<id>/url` file can override the address.

`tools/fetch-first-install-inputs` fetches the PodBox and RockPod zips from
their latest releases and checks them against the sha256 digest the GitHub API
publishes; `.github/workflows/first-install.yml` builds all six presets
(`iridium`, `vpod-reprise`, `vpod-rockbox`, `vpod-podbox`, `vpod-rockpod`,
`vpod-classic`) with all three Classic Rockbox builds passed to each job.

Host checks: `firmware/poc/tests/test-experience-presets.py` (contracts, staged
builds, labels, URLs, Classic markers), `test-rbupdate-ipod6g.sh` (all three
forks, progress output, URL override, published sources) and
`test-rockbox-onboarding.sh` (selector rows, Rockbox-only detection, fork
recognition, HFS+ drive detection). The first boot and the onboarding flow on
the Y2 itself still need a hardware check.

## Credits, donors and the ko-fi link

Every face of the system has the same credits data, generated by
`tools/gen-credits-data` from `licenses/donors.csv` (the cached copy of
`https://innioasis.app/donors.csv`) and `licenses/donated-projects.txt`:

- **Iridium**: Settings > About > Credits scrolls the ko-fi line
  (`Support us at ko-fi.com/teamslide`), the project attributions, the projects
  we have donated to and the supporter names. The wheel scrolls the list in
  pages; Menu leaves. The image ships the CSV at
  `/usr/share/podium/licenses/donors.csv`; when online, opening Credits starts
  a background fetch of `/data/podium/donors.csv` from
  `https://innioasis.app/donors.csv` and the next open uses the refreshed copy
  when its `Name,` header is valid.
- **RepriseOS**: the `credits` extension adds Settings > Legal > Credits as a
  scrollable text page, built with `tools/build-rvx` and shipped as
  `firmware/guest/classic-2.0.5/extensions/credits.rvx` in the classic
  extension set.
- **Rockbox**: `firmware/rockbox-plugins/credits.c` builds `credits.rock`
  with the same data. It is copied into the stock `ipod6g` build's
  `rocks/apps` folder by `make-flash-package.py` and by `from_rockbox()` when
  a build has the same Rockbox 4.0 plugin header (API version, target and load
  address), so forks with another plugin ABI keep their own plugins. PodBox's
  published zip has no plugins folder, so its copy has no plugin menu.

Host checks: `firmware/poc/tests/test-credits.sh` (CSV reader with BOM,
quoted names, header rejection and the compiled-in data),
`test-experience-presets.py` (licenses files in Y2ROOT.img, `credits.rock`
in stock Rockbox) and the Rockbox plugin host tests. On-device credits screens
still need a Y2/Classic test session while the Y2 is offline.

## Limits worth knowing

- A targeted build is still a whole Y2Linux image. "iPod only" means the menu
  hides the other systems and the desktop tree is not staged; it does not
  shrink the kernel or remove every unused binary from the release.
- The Quick Menu opens over a guest with Menu and Select pressed together
  (and on the boot, restart, stopped and error screens too). The gesture is
  the player's, not the firmware's, and it works the same in every experience.
- The experience file is a default, not a lock: an owner with SSH can edit it.
  A package for a locked-down device needs its own policy above this layer.
