# Targeted experiences

Every flash carries the same complete firmware base. The package builder
chooses which experience the player defaults to, and a preset only sets the
default boot target and the menu rows the player exposes:

| Experience | Boots into | The Iridium menu is for |
| --- | --- | --- |
| `iridium` | the selector: RepriseOS, Rockbox 6G, PodBox, RockPod and iPod Classic 2.0.5 (plus Desktop when staged) | choosing a Classic system and every tool |
| `vpod-reprise` | RepriseOS, straight away | radio, networking, USB, SSH, Restart RepriseOS |
| `vpod-rockbox` | Rockbox 6G, straight away | the same, and Restart Rockbox 6G |
| `vpod-podbox` | PodBox, straight away | the same, and Restart PodBox |
| `vpod-rockpod` | RockPod, straight away | the same, and Restart RockPod |
| `vpod-classic` | stock iPod Classic 2.0.5, straight away | the same, and Restart iPod Classic |
| `ipod` | the iPod software, straight away | radio, networking, USB, SSH, Restart iPod |
| `rockbox` | Rockbox (or one named build), straight away | the same, and Restart Rockbox |
| `desktop` | the Linux desktop, straight away | the same, and Restart Desktop |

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

`firmware/iridium-build.py` is the desktop builder. It chooses the experience,
checks the inputs, and calls `firmware/make-flash-package.py`; the package
format, image checks and partition set are the same as the full Iridium build.
The desktop front end offers `iridium`, `ipod`, `rockbox` and `desktop`; the
`vpod-*` release spins are called through `firmware/make-flash-package.py`
(as the CI first-install workflow does).

```sh
# Iridium Full (the release image): the full selector, Classic firmwares only
python3 firmware/make-flash-package.py --experience iridium \
    --release firmware/.cache/rel/Y2Linux-1.0.0-beta.9.3.53-first-install \
    --classic-reprise firmware/.cache/reprise-0.5.5.bin \
    --classic-osos firmware/.cache/classic/qemu/osos-2.0.5.body \
    --classic-rockbox firmware/.cache/rockbox/ipod6g/rockbox-ipod6g-4.0.zip \
    --classic-podbox firmware/.cache/ci-inputs/podbox-rockbox-ipod6g.zip \
    --classic-rockpod firmware/.cache/ci-inputs/rockpod-rockbox-ipod6g.zip \
    --desktop-root firmware/.cache/iridium/desktop-root.tar \
    --out firmware/out/iridium

# iPod software only (the Classic 6G/7G guest: single=reprise), boots straight
# in, the porter's splash until it is up
python3 firmware/iridium-build.py --experience ipod \
    --release ... --ipsw firmware/.cache/ipod/iPod_25.1.3.ipsw \
    --label "iPod" --splash artwork/splash.png \
    --out firmware/out/my-ipod

# A decrypted, unpacked pair from a firmware project
python3 firmware/iridium-build.py --experience ipod \
    --release ... --unpacked osos.bin firmware.bin --identity 2.0.5 \
    --out firmware/out/my-firmware

# A Rockbox fork for porting work
python3 firmware/iridium-build.py --experience rockbox \
    --release ... --rockbox my-rockbox-ipodvideo.zip \
    --rockbox-build "fork=my-rockbox-ipodvideo.zip=MyRockbox|A fork" \
    --label MyRockbox --out firmware/out/my-rockbox
```

`--dry-run` validates the folders, images, splash and radio set, prints the
exact builder command and builds nothing. Every path is a normal path for the
computer running it, so the same command works on Linux, macOS and Windows
(with Python 3 and `e2fsprogs`; `debugfs` and `e2fsck` are the only external
programs, as for the full build).

### The GUI

```sh
python3 firmware/iridium-build-gui.py
```

It serves a form on `127.0.0.1:8765`, opens it in the browser, and runs the
same command line as the CLI, so a package built from the form and one built
from the shell are identical. The form has every field the CLI has — release,
iPod image or unpacked pair, Rockbox zips, splash, label, allowed systems,
desktop and Reborn toggles, radio firmware, SSH, owner key — and shows the
build log as it runs. Nothing is uploaded: the server binds loopback only.

## What the flags mean

| Flag | Effect |
| --- | --- |
| `--experience` | a preset: `iridium`, `ipod`, `rockbox`, `desktop` |
| `--single MODE` | boot straight into `MODE`; the menu then offers `Restart <label>` |
| `--label TEXT` | the name on the Restart row (and the package summary) |
| `--systems LIST` | comma list of modes the menu may start; empty means every installed one |
| `--no-desktop` | hide the desktop and its VNC settings, and do not stage the desktop root |
| `--no-reborn` | hide Reborn |
| `--no-remote` | seal the firmware: SSH and VNC can never run (default for `ipod` and `rockbox`) |
| `--remote` | allow SSH and VNC in an `ipod` or `rockbox` build (development) |
| `--no-packages` | hide the desktop's package keeper (default for `ipod` and `rockbox`) |
| `--no-youtube` | hide the YouTube downloader |
| `--no-wireless-audio` | hide AirPlay/DLNA/Cast streaming |
| `--no-experience` | stage no contract at all (the old full-selector behaviour) |
| `--splash IMAGE` | a 4:3 240p–360p image shown until the packaged system boots |
| `--osos`, `--firmware` | an already-decrypted, unpacked iPod OS and firmware pair |
| `--identity NAME` | the identity written for an unpacked pair (otherwise detected) |
| `--radio-firmware DIR` | the reviewed Wi-Fi/BT/FM files; defaults to `firmware/.cache/radiofw` |
| `--no-radio-firmware` | development only: build without the radio files |

### Features: what the finished player may do

Most packages are vPod players: one iPod system, no desktop, no Reborn, and no
way into Linux. The `ipod` and `rockbox` presets are therefore **sealed**: the
contract says `remote=no`, so `podium-flags` never starts SSH on Wi-Fi or USB
and `iridium-desktop` never serves VNC, whatever `ssh_on`, `ssh_no` or Settings
files are present, and no owner SSH key is installed. `--ssh-on` or
`--wifi-ssh-guest` with a sealed build is refused at build time. Pass
`--remote` for a development build of the same experience.

Wi-Fi, Bluetooth and FM stay in every build: they are the point of the
player, and the guests reach them through their own menus (the Rockbox
plugins, and the retailOS Settings rows described in `docs/GUEST-MENUS.md`).

There is deliberately no flag that keeps the USB network beside disk mode: an
iPod presentation never carries one, so a package cannot ask for it.

The presets only fill defaults. `--experience ipod` plus `--systems ipod,desktop`
and no `--no-desktop` is a valid build: it starts the iPod software and leaves
the desktop reachable from the menu. `ipod` and `reprise` are one experience in
that list, so a package that names either allows the Classic row. Anything the flags do not say keeps the
behaviour of the full Iridium build.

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
| `label` | text after `Restart` on the menu's one system row |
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

### What single mode looks like

At power-on the chosen system starts without the selector. Inside the guest
the player's own gestures stay available: **Menu + Select together** opens the
Quick Menu over the guest, which is where USB connection, microphone, FM
radio, the wireless tools and **Advanced > Shut down iPod** (back to the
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

The menu now has one system row reading **Restart <label>**, plus Tools,
Settings and Help. Tools still has Quick Access, USB settings, YouTube Music,
Wi-Fi, Bluetooth, wireless audio and the install/repair rows, so the firmware
keeps the features a real iPod did not have. There is no picker to get lost in;
leaving the menu starts the firmware again.

## The splash

`--splash` takes a 4:3 image between 320×240 and 480×360. The builder converts
it once, on the computer, to the panel's raw 480×360 little-endian BGRA frame
and stages it as `/data/podium/splash.fb` (the original is kept beside it,
under its own name, in the same folder). The front end draws it behind its loading text from the moment
the packaged system is selected until the guest's first frames arrive, so a
firmware package shows its own identity rather than the generic Iridium
loading screen. The Iridium title bar and progress line stay: they are the
player's own chrome and they report progress honestly.

The image is never cropped. A 4:3 source scales to the panel exactly; anything
else is refused with its size in the message. This is the vPod boot screen, not
the kernel's boot logo: the kernel splash is part of the Y2Linux release and is
not changed by a package build.

## Firmware porting

Two kinds of input are accepted for the iPod software:

1. **An `.ipsw`.** The builder extracts the OS and firmware images itself, as
   for every Iridium image.
2. **An unpacked pair.** `--osos OSOS --firmware FIRMWARE` writes the two
   images exactly as given, plus an identity line. This is the path for a
   project that decrypts and unpacks a firmware itself: no IPSW is needed, and
   the pair is not re-encrypted or rewritten. `--identity` names the model
   (otherwise the builder detects it from the firmware image the same way it
   does for an IPSW).

The rest of the guest — CPU, memory map, panel, click wheel, audio, disk, USB
controller — is the vPod runtime, which is in every image. A firmware that
uses a hardware feature the runtime does not model will show the same limits
as in the full Iridium build: that is a property of the runtime, not of the
package.

6G/7G Classic software is encrypted and is not supported; a Classic 7G image
must be decrypted by its owner before it can be passed as `--unpacked`, and the
runtime's Classic support is a separate, unfinished piece of work.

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

Verified for this work on the host: an `ipod` package built from the 9.3.53
release, the 5.5G IPSW and a test splash contains `single=ipod`,
`systems=ipod`, `desktop=no`, `reborn=no`; the staged `splash.fb` is 691,200
bytes and byte-identical to the builder's conversion; the OS, firmware and
identity files are present; no desktop tree is staged; `sha256sum -c` and
`e2fsck -fn` pass; and both boot images verify.

The `ipod` preset has since been re-aimed at the Classic guest, so a package
built now carries `single=reprise` and `systems=reprise`; the figures above
describe the earlier Video-era build and are kept as its record.

A `rockbox` package built the same way (9.3.53 release, the 4.0 zip, a
320x240 test splash, label `TestBox`) carries
`single=rockbox`, `label=TestBox`, `systems=rockbox`, `desktop=no`,
`reborn=no`, `splash=splash.fb` in
`/usr/share/podium/seed/podium/experience`; its `splash.fb` is 691,200 bytes
and byte-identical to the conversion; its nine radio files plus `SHA256SUMS`
verify from the seed; the package's own `SHA256SUMS` verifies; both images pass
`e2fsck -fn`; and neither the seed nor `Y2DATA.img` contains a desktop or
Reborn tree. The GUI was exercised on the host too: the form serves every field
(`experience`, `release`, `out`, `ipsw`, `osos`, `firmware`, `splash`, `label`,
`systems`, the toggles), a POST builds the same command line as the CLI, and
its log page reports the dry run's output and exit status.

**Not checked here:** this package was not flashed or booted. The first boot,
the selector reading the contract, the custom splash on the panel, and the
Restart row are hardware checks for the owner. The full image's 9.3.53 boot is
likewise still a hardware check (`docs/IRIDIUM-FLASH.md`).

## The packages built today

One first-flash package per firmware, all from Y2Linux 9.3.53 with the
verified radio firmware and remote access (SSH) on:

| package | boots | other systems offered |
|---------|-------|-----------------------|
| `firmware/out/iridium-ipod` | the 5.5G iPod software | none |
| `firmware/out/iridium-rockbox` | Rockbox 4.0 | Rockbox, PodBox, RockPod |
| `firmware/out/iridium-podbox` | PodBox | Rockbox, PodBox |
| `firmware/out/iridium-rockpod` | RockPod | Rockbox, RockPod |

Each carries `desktop=no reborn=no`, so the internal desktop, VNC and Reborn
never appear in its menu, and each menu row is the one system's **Restart
<label>**. A Rockbox package also carries the stock 4.0 folder, which the
forks' plugins come from. Verified on every package: `sha256sum -c`, a clean
`e2fsck -fn` on the data image, byte-level `BOOTIMG`/`RECOVERY`, and the
contract line read back out of the root image (`single=ipod` in the earlier
Video-era packages and `single=reprise` in the Classic ones,
`single=rockbox`, `single=rockbox:podbox`, `single=rockbox:rockpod`).

Every package carries the firmware in the root image (the boot ROM image and
its firmware partition bytes are on the internal MMC, so they never depend on
the card) and the read-only firmware partition is served from RAM once the
guest starts. Re-flashing the same package, or installing an IPSW from the
Tools page, replaces the firmware without touching the card's music.

RepoClay, RepriseOS, revisionOS and revaliOS need their firmware images
before a package can be built for them; the same command with their osos and
firmware files is all it takes.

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
