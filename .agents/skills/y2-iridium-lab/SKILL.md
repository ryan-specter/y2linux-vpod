---
name: y2-iridium-lab
description: Use when a developer has installed Iridium Full on an Innioasis Y2 and wants to test their iPod Classic firmware with agentic tools over SSH, find shared bugs in vPod and Iridium, and turn them into firmware-agnostic PRs for ryan-specter/y2linux-vpod without regressing other firmwares.
metadata:
  version: "1"
---

# Test and develop from Iridium Full over SSH

Iridium Full is the development base. It carries every Classic firmware, the
Rockbox slot, the extensions and the Linux desktop, so a developer can switch
firmwares and test fixes on one player without reflashing. Single-firmware
packages are release outputs, not a test base.

Start with `AGENTS.md` and `docs/DEVELOPERS.md`. The rule that makes this work
is rule 2c: an improvement found while testing one firmware must become a
firmware-agnostic PR to `ryan-specter/y2linux-vpod`, and it must not regress the
firmwares that already work.

## 1. Install Iridium Full and reach SSH

1. Get the Iridium Full preview release from
   `https://github.com/ryan-specter/y2linux-vpod/releases` (tag `0.9.0` or
   newer). Flash it with Innioasis Updater CE or SP Flash Tool in **Download
   Only** mode. The package writes BOOTIMG, RECOVERY, ANDROID and USRDATA
   only. Never write PRELOADER, UBOOT/LK, partition tables, NVRAM or
   calibration partitions.
2. Put the microSD card in if it is out, then follow the first-start
   questions. Select is **Choose a Network**; Menu is **Don't connect**. Wi-Fi
   is optional at setup.
3. On the player, open **Settings > Remote Access**. A fresh public install has
   SSH off. Turn on **SSH over Wi-Fi** and, if you want the USB network, **SSH
   over USB**. **Show Login** gives the address, user name and password (no key
   needed). While an iPod system runs, the guest owns USB; turn on **While
   iPod Runs** to keep Wi-Fi SSH during the guest (flag file
   `/data/podium/flags/manual/wifi_ssh_guest`).
4. The Wi-Fi listener is separate from USB, so only USB SSH disappears while a
   guest runs unless **While iPod Runs** is on.
5. Connect:

```sh
# Wi-Fi: use the player's address from Settings > Wi-Fi
ssh root@<player-wifi-ip>

# USB network on a computer with the cable: tools/y2 opens the link first.
tools/y2 net up
tools/y2 wait
tools/y2 ssh
```

`tools/y2 ssh` uses the default key `~/.ssh/y2_ed25519`; for a public image
that logs in with the password from **Show Login**, use plain `ssh root@10.42.0.1`
after `tools/y2 net up`. Check the session with:

```sh
podium-flags status
uname -a
ls /data/podium/logs
```

If a command changes the guest, the USB gadget or the disk, take the device
lock first (it is stale after 30 minutes; never overwrite a younger lock):

```sh
cat /data/podium/LOCK
echo "dev <task> $(date +%s)" > /data/podium/LOCK
# ... work ...
rm -f /data/podium/LOCK
```

## 2. Run the firmware you are porting

Iridium Full has one Rockbox slot. **Settings > Rockbox Build** chooses which
installed Rockbox build fills it, and the next boot onboards that build with
its own `.rockbox*` folder and our add-ons. **Settings > Reset > Set up again**
asks the setup questions again and keeps the music. Use it to test onboarding
of a new package or a new Rockbox fork.

To test your own firmware build on the player, build the package from your clone
and either flash a development package (with the owner's go-ahead) or stage
the files through Iridium's own paths. Follow `docs/EXPERIENCES.md` and
`firmware/poc/README.md`; never replace a system file without a backup and
never flash or repartition without the owner's explicit go-ahead. Keep the
testing build separate from a public release.

## 3. Agentic test loop

Run the host checks on the clone first, then build and test on the player:

```sh
tools/test-all                         # host tests, ARM build, read-only live check
tools/test-all --device off            # host only, when no player is attached
tools/build-poc.sh                     # build the ARM programs after a source change
```

Drive the real guest instead of trusting a log:

```sh
tools/e2e-guest.sh --host root@<player-ip> --modes "rockbox:rockpod reprise"
tools/e2e-guest.sh --host root@<player-ip> --all
tools/e2e-guest.sh --host root@<player-ip> --no-restart --keys "MeqCPB"
tools/panel-shot out.png               # panel capture primitive
tools/cam-shot out.png                 # camera frame of the real device
tools/audio-mic-check --seconds 8      # quiet recording of real music
```

`e2e-guest.sh` takes the device lock itself and refuses another live lock. It
boots each guest, sends real key presses, checks the guest is still serving
interrupts and frames, and reports the USB half as skipped when no computer is
on the cable. Use the player's own test-key interface only for input the script
does not cover.

For the firmware you are testing, check the way an owner would: the boot and
menu, the wheel, album art, real music, settings that persist, the firmware's
own extension or add-on entries, and the shared Quick Menu (hold **Menu/Back +
Select/OK**). If you change audio, record it with the microphone at a low
level. If you change GUI behaviour, run the paired real iPod Classic test when
one is attached and capture both in one frame; if not, say
`not tested on real hardware` for the Classic side.

Save evidence under `docs/evidence/<UTC date>-<topic>/README.md` with build
hashes, exact commands, raw numbers, the frames or recording, and what was not
checked. A host-only result is `built, not verified on a Y2`.

## 4. Find fixes that help every firmware

When your firmware misbehaves, first decide what layer owns the behaviour:

| Symptom | First place to look |
| --- | --- |
| CPU, MMU, traps, timing, JIT, audio DSP bridge | `firmware/runner/` |
| Panel, wheel, power, USB gadget, HAL devices | `firmware/poc/podium-emulator.c`, `firmware/runner/` |
| Selector, onboarding, Rockbox slot, Quick Menu | `firmware/poc/podium-conduit.c`, `iridium-*` tools |
| Guest USB stack, SCSI, host sync | `firmware/runner/usb_bridge*.c`, `firmware/poc/podium-usbd`, `firmware/poc/podium-usb` |
| Linux tools, catalogs, installs, extensions | `firmware/poc/iridium-*`, `firmware/rvx/`, `repriseOS-extensions/` |
| Firmware's own menus, hooks or private patches | that firmware's own project, extension or add-on |

A bug is firmware-specific if it depends on a private symbol, private UI
layout or a patch that only that firmware loads. That fix belongs in that
firmware's extension, add-on or own project. A bug is shared if the firmware
relies on a hardware or protocol contract the runner or Linux side should
honour: an endpoint halt, a packet boundary, a controller register, a timing
window, a descriptor field, a filesystem rule or a USB presentation rule. Fix
the contract in the shared layer, never by firmware name or `mode` string
(`AGENTS.md` 2a).

## 5. Regression gate and usable PR

Before a shared fix goes upstream, run the path again on the firmwares that
already work:

- **Classic path:** RepriseOS or the stock 2.0.5 body, and Rockbox.
- **Video path:** the retail Video firmware and Rockbox, when the shared Video
  path changed.
- **USB in Default/Passthrough mode:** each affected firmware enumerates,
  mounts, takes a write, ejects and comes back after a replug without the guest
  restarting.

A regression in another firmware blocks the change until it is fixed or
reverted. Name each firmware's result, the build hash and why any check could
not run in the journal and in the PR.

Open a separate PR for each fix against `ryan-specter/y2linux-vpod`. Fill in
`.github/PULL_REQUEST_TEMPLATE.md`: the problem in one sentence, the trace,
frame or log from the firmware that exposed it and from a second firmware on
the same path, the smallest firmware-agnostic change, the tests run and their
results, and what was not checked. Do not put the private fix in your flavour
repository; a flavour repository carries only its release asset, README and
optional site.

## Done

- The developer can reach Iridium Full over SSH and switch to their firmware.
- The test used real input and, for visible or audible claims, camera and
  microphone evidence under `docs/evidence/` with hashes and limits.
- Any shared fix is a small, firmware-agnostic PR with a regression result for
  every firmware on the same path; no working firmware was broken.
- The flavour repository holds no fork of the runner or host tools.
