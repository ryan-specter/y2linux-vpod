---
name: y2-ipod-firmware
description: Use when a developer wants to run an iPod Classic firmware on the Innioasis Y2 through Iridium and vPod. Takes a firmware image to a flashable single-firmware package (rom_y2.zip), tested on a Y2 when one is available, or built and checked blind when it is not.
metadata:
  version: "2"
---

# From an iPod Classic firmware to a Y2 package

The result is `rom_y2.zip`: flash it, and the Y2 starts straight into your
firmware. Every step below also works by hand, without an agent.

Read `AGENTS.md` 2a (firmware neutrality), 2c (give fixes back) and 4 (device
safety) once before you start.

**First question to the developer: do you have an Innioasis Y2 to test on?**

- **Yes:** do steps 1 and 2, then `y2-iridium-lab`. It runs your firmware on
  Iridium Full in minutes, without a package. Come back for step 3 when it works.
- **No:** do steps 1 to 4. Call the result "built, not tested on a Y2" everywhere.

## 1. Will it run?

vPod models one machine for this: the iPod Classic (6th and 7th generation,
S5L8702). The image is checked in `s5l8702_load_image()`,
`firmware/runner/s5l8702.c`.

| Your firmware | What is accepted | Check |
| --- | --- | --- |
| Rockbox or a fork | the `ipod6g` target, as the usual zip | `unzip -p build.zip .rockbox/rockbox.ipod \| head -c 8 \| xxd` ends in `ip6g` |
| Built on Apple's 2.0.5 (RepriseOS, Revision OS and others) | the decrypted 2.0.5 body, plain or behind a 2048-byte header; own code behind it, up to 1 MB | `xxd -l 4 -p body.bin` (or `xxd -s 2048 -l 4 -p`) prints `582200ea` |
| Encrypted Apple files, other iPods (`ipvd`, nano) | not accepted here | |

Only package what you may distribute. This project decrypts nothing.

## 2. Get the tree and its inputs

You need Python 3.11, `git`, `curl`, `unzip` and e2fsprogs (Mac:
`brew install e2fsprogs`), 5 GB of free disk, and no compiler.

```sh
git clone https://github.com/ryan-specter/y2linux-vpod && cd y2linux-vpod
curl -LO https://github.com/ryan-specter/y2linux-vpod/releases/download/0.9.0/rom_y2.zip
tools/inputs-from-package rom_y2.zip     # programs, kernel modules, radio firmware
tools/fetch-first-install-inputs         # Y2Linux, the Rockbox builds, Apple's 2.0.5 partition
```

The first tool prints `44 files taken ...` and `radio firmware: 9 files match`.
The second ends with lines such as `RELEASE_DIR=...`; keep that path.

- It stops at `could not read ... latest release`: GitHub's hourly limit for your
  address is used up. Wait an hour, or fetch that one zip yourself, for example
  `curl -L -o firmware/.cache/ci-inputs/podbox-rockbox-ipod6g.zip https://github.com/anthonyfletcher/podbox/releases/latest/download/rockbox-ipod6g.zip`.
  RockPod is the same with `nuxcodes/rockpod` and `rockpod-rockbox-ipod6g.zip`.
- The programs come from that release. If you change a C file, build them
  yourself: `docs/DEVELOPERS.md`, "Build everything yourself".

## 3. Build the package

Every package carries the same complete base. The *experience contract* inside it
decides what starts and what the menus show, so your flavour is a few flags.

### A Rockbox build

```sh
python3 firmware/make-flash-package.py --release "$RELEASE_DIR" \
  --experience vpod-rockbox --no-desktop --no-owner-key \
  --rockbox-build "myfork=/path/build.zip=MyFork|One short line|https://github.com/you/myfork/releases/latest/download/rockbox-ipod6g.zip" \
  --single rockbox:myfork --label MyFork --package-name MyFork-1.0 \
  --out firmware/out/myfork
```

`myfork` is the id: small letters, digits and `-`. The address is where the
player looks for updates; leave it out and the player offers none.

Your tree must know this first:
`python3 firmware/make-flash-package.py --help | grep "iPod Classic build with"`
prints one line. If it prints nothing, `--rockbox-build` is ignored without a
word. Then use the Rockbox 6G place instead: `--classic-rockbox /path/build.zip
--label MyFork`, without `--rockbox-build` and `--single`. The catch: the player
treats it as Rockbox 6G, and its update row installs the official build over it.

### A firmware built on Apple's 2.0.5

```sh
python3 firmware/make-flash-package.py --release "$RELEASE_DIR" \
  --experience vpod-reprise --no-desktop --no-owner-key \
  --classic-reprise /path/body.bin --classic-rvx /path/extensions \
  --label MyFirmware --package-name MyFirmware-1.0 --out firmware/out/myfirmware
```

It takes RepriseOS's place in the package. **Know this before you publish:**
"Update RepriseOS" and the set-up question "Install the latest?" still install
the official RepriseOS over it. No flag switches that off yet (see "What the tree
cannot do yet"). Tell your users, or wait for that change.

### Both

- `--splash picture.png` replaces the start picture (4:3, 320x240 to 480x360,
  needs Pillow). `--label` is at most 23 characters.
- A good run ends with `checks clean`, `boot images: BOOTIMG and RECOVERY
  verified at the byte level` and the zip's name and size.
- `not built yet: ...` lists what step 2 did not fetch. `the output exists`:
  delete the old folder or change the name.

## 4. Check it without a player

```sh
cd firmware/out/myfork/MyFork-1.0
shasum -a 256 -c SHA256SUMS                                             # every line OK
debugfs -R 'cat /usr/share/podium/seed/podium/experience' Y2ROOT.img    # single=, systems=, label=
debugfs -R 'cat /podium/rb/myfork/label' Y2DATA.img                     # a Rockbox build: your two lines
debugfs -R 'ls /usr/share/podium' Y2ROOT.img | grep -c owner_key        # 0
```

`single=` and `systems=` must both name your firmware. On a Mac, `debugfs` is in
`$(brew --prefix e2fsprogs)/sbin`.

An Apple-based body can also be started on your computer, without a Y2:
`CLASSIC_UI_BODY=/path/body.bin tools/test-classic-ui` (a C compiler,
`mkfs.fat` and mtools). It passes when the firmware draws a real screen. It says
nothing about sound, the wheel, speed or USB.

`firmware/poc/tests/first-install-rig.sh PACKAGE.zip RUNNER WORK` plays the first
start of a package on Linux as root, cards and power cuts included.

## 5. Test the package on a Y2

Flashing erases the player's data. Do it only when its owner has said yes to this
one flash. Write **BOOTIMG, RECOVERY, ANDROID and USRDATA only**. Use Innioasis
Updater CE (drag in the zip), or SP Flash Tool with **Download Only**. Never
"Format All" or "Firmware Upgrade"; `VPOD-FLASH.md` in the package has the steps.

Then use it as an owner would, with the camera and microphone watching
(`AGENTS.md` 0b): first start with a blank card and with a used one, your start
picture and name, the wheel, a song that you hear, a setting that is still there
after a restart, the Quick Menu (Menu and Select together), USB with a computer.
Keep the proof in `docs/evidence/<date>-<topic>/`.

## What the tree cannot do yet

| Missing | Where it has to change |
| --- | --- |
| An own flavour in the automatic release build | the preset list in `.github/workflows/first-install.yml`, and `EXPERIENCE_PRESETS` and `FIRMWARE_PRESET_SLUGS` in `firmware/make-flash-package.py` |
| Keeping RepriseOS's updater away from another Apple-based firmware | `reprise_online_update()`, `menu_add_updates()` and `onboarding_firmware()` in `firmware/poc/podium-conduit.c`; the name in `mode_read()`, `firmware/poc/podium-emulator.c`; one more key in the contract |
| The Linux desktop from a fresh clone | four programs in `firmware/poc/desktop-overlay/usr/bin/` are not in git; use `--no-desktop` |

## Done when

- The package builds and step 4 shows your firmware's name in the contract.
- It was used on a Y2 and the proof is saved, or it says "built, not tested on a
  Y2" and lists what to try first.
- Every fix in shared code went back as a pull request (`AGENTS.md` 2c).
- Next: `y2-firmware-release`.
