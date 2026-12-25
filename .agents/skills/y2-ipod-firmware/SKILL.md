---
name: y2-ipod-firmware
description: Use when a developer wants to run an iPod Classic firmware on the Innioasis Y2 through Iridium and vPod. Covers building a flavour-specific Y2 package and rom_y2.zip, testing the firmware on a Y2 over SSH when one is available, building and validating blind when it is not, and turning fixes into firmware-agnostic PRs for ryan-specter/y2linux-vpod.
metadata:
  version: "1"
---

# Bring an iPod Classic firmware to the Y2

The goal is a flashable Y2 package that boots the developer's iPod Classic
firmware on top of the shared Iridium and vPod base, with the right label and
splash, and with every fix offered back upstream instead of kept in a private
fork.

Read `AGENTS.md` first, especially rules 2a (firmware neutrality), 2c (upstream
every firmware improvement) and 4 (device safety). Read `docs/DEVELOPERS.md` for
the three Y2 development paths and the relationship to Innioasis Updater.

## Before you start

Ask the developer one question before promising a result: **do they have an
Innioasis Y2 available for testing?** If yes, use the hardware steps below. If
no, use the blind steps and say plainly that the package is built but not
verified on a Y2.

What the developer needs:

- The iPod Classic firmware files they are allowed to redistribute or use:
  a Rockbox `ipod6g` zip, or a decrypted Classic 2.0.5 body and OS image, or
  their own firmware project's build output. Encrypted Apple images are not
  supported and must not be decrypted or redistributed by this project.
- A clone of `https://github.com/ryan-specter/y2linux-vpod`.
- Python 3.11 or later, `git`, `curl`, `unzip`, GNU `make`, `e2fsprogs`
  (`debugfs`, `e2fsck`, `mke2fs`), and an ARM hard-float cross toolchain
  (`arm-linux-gnueabihf-gcc`), or Docker/Colima for `tools/build-poc.sh`.
  Pillow is needed only when a splash image is used.
- A microSD card for hardware testing, formatted as FAT32 for Rockbox or set up
  by Iridium's first-start onboarding.

## Build inputs

In the repository root:

```sh
tools/build-poc.sh                         # ARM programs, runtime and helpers
tools/fetch-first-install-inputs baseline-324
tools/fetch-classic-firmware               # iPod Classic 2.0.5 firmware partition
tools/latest-inputs check                  # verify pinned shared inputs
```

`tools/fetch-first-install-inputs` prints the unpacked Y2Linux release folder
and the Rockbox, PodBox and RockPod zips. Use a newer Y2Linux tag when one is
available. Never put an owner key in a public package.

## Choose the build path

### A. Rockbox or a Rockbox fork

For a first port, test the fork with the stock Rockbox slot:

```sh
python3 firmware/make-flash-package.py \
  --experience vpod-rockbox \
  --release "$RELEASE_DIR" \
  --radio-firmware "$RADIOFW_DIR" \
  --classic-rockbox /path/to/myfork-ipod6g.zip \
  --label "MyFork" --fw-name "MyFork" \
  --splash artwork/splash.png \
  --no-owner-key --out firmware/out/my-fork
```

The firmware must be an `ipod6g` Rockbox build (Classic 6G/7G target). For a
dedicated flavour with its own folder, update URL and launcher entry, add it to
`firmware/make-flash-package.py`:

- `CLASSIC_ROCKBOX_FORKS` (id, label, detail, update URL);
- `CLASSIC_ROCKBOX_INPUTS` and `tools/fetch-first-install-inputs` (pinned zip);
- `EXPERIENCE_PRESETS` and `FIRMWARE_PRESET_SLUGS` as `vpod-<id>`;
- `firmware/latest-inputs.json` (version, SHA-256, upstream and backup);
- `.github/workflows/first-install.yml` (add the preset to the build matrix);
- the tests named under "Checks" below.

Every Rockbox profile keeps its own `.rockbox*` folder. The shared base also
carries the Rockbox add-ons and the one-slot Rockbox onboarding contract in
Iridium Full. Do not add a firmware-specific runner branch for the fork.

### B. RepriseOS, RevisionOS or another Classic 2.0.5 body

A Classic-family firmware has a bootable body and, for RepriseOS-derived
builds, an extension directory. Supply the files directly rather than editing
the tracked defaults:

```sh
python3 firmware/make-flash-package.py \
  --experience vpod-reprise \
  --release "$RELEASE_DIR" \
  --radio-firmware "$RADIOFW_DIR" \
  --classic-reprise /path/to/my-body.bin \
  --classic-osos firmware/guest/classic-2.0.5/osos.bin \
  --classic-rvx /path/to/extensions \
  --classic-fw firmware/.cache/classic/qemu/Firmware-38.9.0.5 \
  --label "MyFirmware" --fw-name "MyFirmware" \
  --splash artwork/splash.png \
  --no-owner-key --out firmware/out/my-firmware
```

- `--classic-reprise` is the CFW body that boots in the Classic guest mode.
- `--classic-osos` is Apple's decrypted 2.0.5 OS image, normally the tracked
  `firmware/guest/classic-2.0.5/osos.bin`. A pure retail 2.0.5 package uses the
  `vpod-classic` preset instead.
- `--classic-rvx` is the `.rvx` extension set; omit it or point at the tracked
  set when the firmware does not load RepriseOS extensions.
- `--classic-version` sets the release marker when the firmware uses one.
- `--classic-fw` is required; the builder refuses a package that leaves out the
  Classic firmware partition.

For a long-term flavour, pin the newest upstream file in
`firmware/latest-inputs.json`, prefer its original upstream source with a
verified SHA-256, keep the tracked copy or `build-inputs` release asset as the
backup, and add a preset and tests if it gets its own menu name.

### C. A different Classic firmware project

If the project produces a decrypted OS/firmware pair that the runtime can boot,
stage the pair as the Classic guest body and OS (or use the project's own
builder integration) and test which mode boots on a Y2. Do not force a
firmware-specific workaround into `firmware/runner/`: if the firmware needs a
new hardware or protocol contract, fix the shared layer and prove the existing
firmwares still work (rule 2a and 2c).

## Testing on a real Y2

Use `y2-iridium-lab` to install Iridium Full, connect over SSH and drive tests.
For a single-firmware package:

1. Confirm the developer wants to flash. Flashing is destructive; use SP Flash
   Tool in **Download Only** or Innioasis Updater CE. Write only BOOTIMG,
   RECOVERY, ANDROID and USRDATA. Never write PRELOADER, UBOOT/LK, partition
   tables, NVRAM or calibration partitions. Never use Format All + Download or
   Firmware Upgrade.
2. Put in the microSD card, follow the first-start questions, and confirm the
   package boots straight into the target firmware with its label and splash.
3. Drive the wheel and buttons through the real input path. Check the menu,
   album art, a real song, and that the firmware's own settings persist.
4. If the firmware is Rockbox, check that its `.rockbox*` folder holds its own
   settings and the add-ons, and that the theme is the fork's theme. If it is
   RepriseOS/RevisionOS, check that its extensions load and its Settings rows
   open. The Quick Menu (hold **Menu/Back + Select/OK**) must still open.
5. If the guest uses USB, test a real host: enumerate, mount, write a file,
   read it back, eject and replug. Do not change the USB path without also
   testing RepriseOS or 2.0.5 and Rockbox.
6. Save proof under `docs/evidence/<UTC date>-<topic>/README.md`: build hashes,
   commands, raw results, camera frames or microphone recording, and what was
   not checked. A firmware GUI claim is paired with a real iPod Classic when
   one is attached; if not, label that side `not tested on real hardware`.
   Audio claims need a quiet microphone recording (`tools/audio-mic-check`).

## Building blind (no Y2 available)

The package can still be built and checked on the host. Do not call it
verified. Run:

```sh
python3 firmware/poc/tests/test-experience-presets.py
python3 firmware/poc/tests/test-stage-forks.py
tools/test-all --device off
tools/latest-inputs check
```

Then inspect the finished package before publishing:

```sh
cd firmware/out/<package>
sha256sum -c SHA256SUMS
debugfs -R 'cat /usr/share/podium/seed/podium/experience' Y2ROOT.img
debugfs -R 'ls -l /podium/rb' Y2DATA.img
debugfs -R 'ls -l /usr/share/podium' Y2ROOT.img | grep owner_key   # must be empty
```

Confirm the experience contract has the expected `single`, `systems`, `label`,
`desktop=no`, `reborn=no`, `packages=no` and `splash=splash.fb` (when used), and
that the package carries the complete shared firmware base. The builder checks
`radiofw/SHA256SUMS`, boot images, ext4 images and the package `SHA256SUMS`;
use `tools/site/gen.py` only if you also edited the website.

In the release notes and README write **built, not verified on a Y2**, list the
host checks that passed, and name the first hardware checks the user should run:
first boot, label and splash, wheel input, music, theme/add-ons, and USB if
relevant. Give the exact flash steps and the safety warning above.

## Turn fixes into upstream PRs

If the firmware exposes a bug in the shared runner, HAL, Linux tools or USB
path, fix it in the shared repository under the rule in `AGENTS.md` 2c:

- branch on hardware or protocol state, not on the firmware name or mode;
- keep firmware-specific behaviour in that firmware's extension, add-on or own
  project;
- test the other firmware on the same path before opening the pull request;
- fill in `.github/PULL_REQUEST_TEMPLATE.md` with the trace or frame, the
  smallest change, each firmware's result and anything not run.

Do not keep a patched runner or host tool in the flavour repository. The
release steps are in `y2-firmware-release`.

## Done

- The package builds, its own checks pass, and the right `single` mode, label
  and splash are in the experience contract.
- On a Y2 (when available) the firmware boots, takes real input, plays real
  music, and the shared Quick Menu and onboarding work; evidence is saved.
- Without a Y2, the package is labelled built but not verified and has clear
  hardware test steps.
- Every shared fix is a usable, firmware-agnostic PR with regression results;
  no firmware-specific workaround hides in the runner or Linux tools.
