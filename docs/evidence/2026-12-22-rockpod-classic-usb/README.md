# RockPod for the iPod Classic: USB storage and HID through the bridge

Terminal only: USB rig (Colima VM, `dummy_hcd` + `raw_gadget`, the computer
is the VM's own Linux USB host). Nothing here ran on the Y2 or with a Mac.

## The build

RockPod is a Rockbox fork, and its own source builds the Classic
(`ipod6g`) by default. The copies held in `firmware/.cache/rockbox/forks/` are
iPod Video builds, which is why earlier notes called it Video-only.
`docs/plan/03-rockbox-internals.md` §10 records the source and commit.

- **Built:** in a throwaway `debian:bookworm` container, with the source mounted
  read-only. The compiler is Debian's `gcc-arm-none-eabi`, linked under the
  `arm-elf-eabi-` names that Rockbox's `configure` expects. The commands were
  `tools/configure --target=ipod6g --type=n`, `make`, `make zip`.
- **Compiler caveat:** this is GCC 12.2.1, and `configure` warns that 9.5.0
  is the recommended version (`rig/rockpod-configure.log`). It ran on the rig.
  A release build should use the recommended toolchain.
- **Output:** `rockpod-ipod6g.zip` md5 `b8da8d2786e09e9dc40559e3e1db981a`. Its
  `.rockbox/rockbox.ipod` carries the Classic `ip6g` header. The boot body
  (`rockbox.ipod` minus its 8-byte header, as for stock 6G) is md5
  `44459f50c2195f6705b4a1470b5dc563`. All of it is in
  `firmware/.cache/rockbox/forks/rockpod-6g/`, outside git.

## What it presents (`rig/rockpod-cycle-run-excerpt.txt`, `rig/rockpod-kernel-view.txt`)

Stock Rockbox 6G presents one configuration. RockPod presents two:

- **Configuration 1:** mass storage (`08/06/50`, bulk `81`/`01`) and HID
  (`03/01/01`, interrupt `82`).
- **Configuration 2:** USB Audio (`01/01/00`, `01/02/00` with an isochronous
  IN endpoint, maxp 192) and a HID interface (`03/00/00`). This is its
  digital-audio feature.

The Linux host chose configuration 1. Other identity details:

- **Strings:** device descriptor `05ac:1261`, bcd `0x0310`, with no
  manufacturer or product string. The serial is
  `F0000000000000000000000000000000000000000`.
- **SCSI identity:** INQUIRY reports `APPLE HD` / `D HTS541612J9SA0`, the
  drive's own ATA identity, where stock Rockbox reports `Apple`.

The bridge presented all of this as the guest gave it (rule 2a).

## Results, on runner `d937991a` (the 9d5a046 bridge)

The view is a 512 MiB FAT32 volume of 4 KiB sectors.

- **Storage (`rig/rockpod-cycle.txt`):** attach `sda` in 4 s, mount, write,
  unmount, eject, cable out, cable in. It attached again in 3 s, mounted, and
  read the write back ("Tue Dec 22 00:41:44 GMT 2026"). 0 faults.
- **HID (`rig/rockpod-hid.txt`):** five 0.1 s taps (Play, Play, Next, Previous,
  Menu) reached the computer as `02 cd`, `02 cd`, `02 b5`, `02 b6`, `02 b7`,
  each followed by its release `02 00 …`. That is Play/Pause twice, Next,
  Previous and Stop, the same as stock Rockbox 6G. 0 faults.

## A defect in the rig, fixed before these runs

The first run reported "attach: dev= after 240s" twice, although the guest had
enumerated and answered INQUIRY, READ CAPACITY and READ(10). The cycle waited
for a disk whose `lsblk` vendor was exactly `Apple`, and RockPod's vendor is
`APPLE HD`. `rig/rb-view-cycle.sh` now waits for any disk on the USB transport.
That is firmware-neutral and still excludes the VM's own virtio disks. The
same first run also started its HID probe while the cycle's device was still
attached. `rig/rp-all.sh` now stops the runner between the two steps.

## Not verified

- Nothing ran on the Y2, or with a Mac. Finder may show an unnamed device,
  because RockPod sends no product string.
- No menu frame was captured, so row R4.2 (boot to menu) stays open.
- Configuration 2 (USB Audio) was not selected or tested.
- RockPod is not in any first-install package.
