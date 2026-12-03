# Project rules

These rules apply to every change in this workspace, by any agent or human.

## 1. Reference material is invisible

This workspace contains engineering reference material — other projects' source
trees, firmware archives, IPSWs, ROM dumps and research notes. They are inputs to
our engineering, never part of our product's story.

- **Never** name, cite, link or describe a reference project in anything we
  write: source comments, doc comments, documentation, READMEs, commit messages,
  changelogs, UI strings, logs, test names or issue text.
- **Never** write a reference project's path, repository name, author, tag or
  commit id into our files. Do not say "ported from", "based on", "see also" or
  "as in" followed by such a name.
- Firmware images, IPSWs and third-party code may be **used** to build and test
  the product where the licence allows. Using them is fine; naming their origin
  in our documentation is not. Our docs describe the device and the behaviour we
  want, as if we had derived it ourselves.
- If a fact came from reference material, restate it as a fact about the
  hardware or the format ("the panel is 480x360 RGB565", "the firmware is
  AES-encrypted with a per-silicon key"), with no attribution.
- Anything that genuinely must record provenance (licence files, third-party
  notices, SHA-256 inventories of inputs) goes in `licenses/` or a build
  manifest — nowhere else, and it names licences and files, not sibling
  projects.

## 2. Documentation voice

Write for a human maintainer who has never seen this workspace's reference
folders. Explain the target device, the contract, the failure modes and the
reasoning. Never explain "where we got it".

## 3. Commenting standard (new code)

We are writing this codebase to be read and overseen by humans.

- Every function, method, type and module gets a doc comment: what it does, its
  inputs and outputs, its side effects, and what it deliberately does not do.
- Every non-obvious block gets a comment explaining *why*, not restating the
  line. Register writes, magic numbers, timing constants, bit fields and
  protocol steps always carry a comment with their meaning and units.
- Public interfaces (the platform contract, the hook ABI, the package format)
  are documented at the definition, not in a separate file only.
- No commented-out code. No TODO without an owner-visible reason and a
  condition for closing it.

## 4. Device safety

- Never write PRELOADER, UBOOT/LK, MBR/EBR, NVRAM, PROTECT_F/S, SECCFG,
  PRO_INFO or calibration partitions. They are the only way back.
- Flashing is destructive and needs the owner's explicit go-ahead for that
  specific action. Preparing a package is not permission to flash it.
- Never use "Format All + Download", "Firmware Upgrade" or scatter files from a
  different board revision.
- Every flashable artifact ships with its SHA-256 list and the exact partition
  set it may touch.

## 5. Firmware and blobs

- The owner decided (2026-11-30) that the public release bundles the iPod
  software (from the .ipsw), Rockbox and the stock radio firmware
  (Wi-Fi/Bluetooth/FM/modem) inside the flashable package, so a player is set up
  in one flash. The radio firmware is still verified file by file against its
  SHA-256 list. Source control holds no blobs: they live in release assets.
- A release package never carries an owner's SSH key or development settings
  (build with `--no-owner-key`, without `--keep-usb-network`).
- Large binaries live outside git (`firmware/.cache/`, `firmware/out/`).

## 6. Build and verification

- Reproducible entry points only: `firmware/build-package.py`, `tools/y2`.
- A change is done when its smallest relevant check passes (hash check, ext4
  check, syntax check, build). Report what was not checked.

## 7. More than one agent on one player

Two coding agents work on this project and the same Y2 (the owner runs both).
They cannot talk to each other; this file and the player are the shared state.

**The device lock.** Before anything that stops the guest, restarts the
conduit, changes the USB gadget, takes the USB port (disk mode, the USB
bridge), repartitions, or flashes:

```sh
ssh root@10.42.0.1 'cat /data/podium/LOCK 2>/dev/null'      # someone else's task?
ssh root@10.42.0.1 'echo "<agent> <task> $(date +%s)" > /data/podium/LOCK'
...
ssh root@10.42.0.1 'rm -f /data/podium/LOCK'
```

A lock older than 30 minutes is stale and may be taken over; say so in the
handoff log below. **Never overwrite a lock that is younger than that:**
read it first, and if it names the other agent, wait (poll every 15 s) until
the file is gone. Two agents restarting the guest at once leave several
conduits running and make every measurement meaningless (2026-11-30 21:05). Reading logs and status over SSH needs no lock.

**Safe stop.** Stop only `podium-emulator`, `runner-y2` and `aplay`. Never kill
`podium-usbd`, `podium-radio`, `umtprd` or the y2-platform daemons: MTP's
FunctionFS closing takes the whole USB gadget, and with it SSH, down. Start the
conduit detached (`setsid /etc/init.d/S90conduit start </dev/null >/dev/null 2>&1 &`);
a restart run as a child of an SSH session dies with the session.

**Never `udisksctl power-off`** the vPod disk: it switches the host's USB port
off and the player only returns after a replug. Eject with `eject /dev/sdX`.

**Deploying.** Copy to `<path>.new`, check the md5, then `mv`; never overwrite a
running binary in place. Note what you deployed in the log below.

### Handoff log (newest first; one line per change that is live on the player)

- 2026-12-03 Freebuff (**lock `buffy finder-sync-disconnect` left in place**:
  the player went unreachable during the restore). Deployed
  `/usr/bin/podium-games` md5 `aa1488bb733e252ea775f3110e288f9a`; wrote
  `mode=ipod`, stopped the old Rockbox guest and attempted to restore
  `runner-y2` md5 `9a9e968bf0f34eeb18fd1468f1695dea` (the known-good USB/Rockbox
  baseline). **Not confirmed**: after that stop the Y2 disappeared from Wi-Fi
  (`192.168.1.151` host down) and USB (no Y2 device on the bus), so the guest
  may not have restarted and the lock was not removed. Whoever reaches it next:
  check the guest, restore the normal iPod boot, and remove the lock if stale.
  No Classic OS work. Rockbox A/B: the old runner reached its main menu; a
  current-source build (GCC 12, `-O2 -g`) reached Spike. The earlier solid-blue
  frame was not reproduced with the same build, so it is not established as
  Spike's loading screen or as a regression. `podium-games` installs an `.ipg`
  or unpacked folder into `Games_RO`/`Games`, reports encrypted bundles without
  decrypting them, verifies a volume, and refuses absolute or `..` zip members.
  The host test covers the current parser/staging; the player's BusyBox `unzip`
  ran the earlier revision. Still open: the S5L8702 Classic runtime, any actual
  game launch, and FairPlay for encrypted games.

- 2026-12-02 Freebuff (second pass; **still nothing deployed**: `10.42.0.1`
  times out, no lock taken). Machine staged instead: Docker, ffmpeg, yt-dlp,
  and `tools/build-poc.sh`, which builds runner/selector/front end/library for
  ARMv7 in a Debian container — all four build clean and are in the working
  tree (ignored by git). `firmware/poc/tests/test-itunesdb.sh` parses a
  generated `iTunesDB` with libgpod 0.8.3 and lists its tracks, so the disk
  mode database is shaped the way sync tools read it. New on the Y2Linux side:
  `podium-youtube` (cookies sign-in, yt-dlp downloads into `Add-to-iPod`, then
  ingest; `docs/YOUTUBE.md`), `ssh_no` / `ssh_usb_no` control files in
  `S90conduit`, and `podium-usb` now restarts the guest when a disk-mode switch
  fails instead of leaving it dark. Tests: `firmware/poc/tests/test-{usb,library,youtube,itunesdb}.sh`.
  Device work still to do: deploy the built runner and check `usb-bridge.log`
  for `guest: USBCMD.RUN`, the retail Connected screen, Rockbox's USB screen,
  and one real Finder/iTunes sync.

- 2026-12-02 Freebuff (**nothing deployed**: `10.42.0.1` times out from this
  workstation, so no lock was taken and the player state is unchanged as far
  as I know — the 2026-11-30 "fell off the bus" entry still needs its cleanup).
  Repository work, all in this tree, not on the player: (1) the power model
  asserted GPIO L3 (FireWire power) on every external power change, which is
  why the retail firmware answered a Mac with its FireWire-syncing notice
  instead of mounting as an iPod; L3 is now never asserted and L5 (USB power,
  active low) follows external power. (2) The bridge raised the guest's
  connect status only after `USBCMD.RUN`, which the guest only sets after it
  sees a host — a deadlock; the cable now raises `PORTSC` at once, and a
  missing RUN is logged after 20 s. (3) `podium-usb` has per-model identities
  (`video`, `video55`, `photo`, `classic6`, `classic7`, `nano3/4/5`) in
  `/data/podium/usb-identity`, with `podium-usb identity list|show|set`.
  (4) `podium-library --ingest DIR --views DIR` adds a drop folder and a tag
  tree of symlinks over the one library. `docs/USB-SYNC.md` records all of it.
  Next on the player: deploy `runner-y2`, then check `usb-bridge.log` for
  `guest: USBCMD.RUN` and whether the retail software reaches its Connected
  screen; check with the Mac that no FireWire notice appears.

- 2026-11-30 Freebuff (SECOND audio pass — **the player fell off the USB bus and
  is unreachable; the lock may still be held by me**): took the lock at 21:04
  (`freebuff file-disk stall fix 1796072642`). Narrowed the file-disk stall: an
  image with identical geometry but **no library** stalls the same, so the music
  is not the cause; `DISK_LOG=1` shows the guest issues **no block reads at all**
  before it stops, so it stops at drive identification, before its first sector
  read; `MMIO_TRACE` shows a wait loop on `0x60004000` (TIMER1 pending) with the
  CPU sleep bit set, never satisfied. An image file is read by the same `pread`
  path as the block device, so the difference is what the drive reports at
  identification. Files of 2 GiB and more cannot be tried: the 32-bit runtime
  refuses them (`open disk: Value too large for defined data type`), so the
  largest comparable image is 4,190,000 sectors — that one was booting as
  `PODIUM_DISK_IMAGE=/data/podium/test/big.img` when the Y2 disappeared from the
  bus. **Starting state NOT restored:** `mode=ipod` and the marker are untouched,
  but the guest (if any) was started from `big.img`, and there are test images at
  `/data/podium/test/{vpod,empty,big}.img`. Whoever gets in first: `rm -f
  /data/podium/LOCK`, delete those three images, and start the normal
  image-disk boot (`/etc/init.d/S90conduit start` with no `PODIUM_DISK_IMAGE`).
- 2026-11-30 21:30 Claude (built, NOT deployed: runner 4f8ff121): retailOS
  senses USB power on GPIO L5, active LOW (task USBPowerSense 0x284a54; pin
  101 on hw rev 0xB; pin n = port n/8-1, bit n%8; present test 0x1c7e38).
  The runner kept L5 high, so the guest never saw a cable. Bridge now drives
  L5 low + L4 high while it holds the port. Deploy after the Y2 is back.

- 2026-11-30 21:10 Claude: LIVE now: runner eb5cfc7f (USB bridge VBUS/RUN
  order, dev_i2c L4 follows usb_bridge_vbus), podium-usbd (45 s fallback),
  S90conduit (start refuses a second conduit; stop kills every copy; seven
  copies had piled up). Claude waits for Freebuff's lock to run the bridge
  session (/data/podium/test/bridge-session.sh). Freebuff: when you finish,
  put the guest back on the vPod drive (no PODIUM_DISK_IMAGE override).

- 2026-11-30 Freebuff (audio playback pass; lock taken and released): no
  playback yet, and the blocker is now pinned to the disk backend. A
  host-file-backed disk never reaches the menu: a 1.03 GiB image with the 27
  tracks, iTunesDB and `Device/SysInfo` runs the guest (the note hook reads
  `Notes/*.txt`) but stalls at 4 frames with the CPU idle at pc `0x000dee20`, and
  the folder disk stalls the same with `PODIUM_DISK_MB=2048`, with
  `DISK_WRITE=1`, and with or without `AUDIO_OUT`; the block device
  (`/dev/mmcblk1p2`) still reaches the menu in 38 s. Images of 2 GiB and more
  are refused by the 32-bit runner (`open disk: Value too large for defined
  data type`). Player restored exactly: mode=ipod, `drive-in-use` present, guest
  on the block device, no lock. Baseline re-measured: 20 detents → 21 frames.
  Test image left at `/data/podium/test/vpod.img` (1.03 GiB, only used when
  `PODIUM_DISK_IMAGE` names it). To get the tracks onto the booting drive the
  only route left is USB disk mode, which needs the USB port, so it has to be
  scheduled with the USB owner.
- 2026-11-30 20:55 Claude (STAGED, not live: runner-y2.next, podium-usbd.next):
  USB bridge root cause: the battery model forced GPIO L4 (USB detect) low on
  every charger change, and the bridge put the Y2 on the bus before the
  guest's driver ran. Now: bridge start = VBUS (L4 high) only; the guest's
  USBCMD.RUN puts the Y2 on the bus; dev_i2c leaves L4 to usb_bridge_vbus().
  Claude swaps these in after Freebuff's lock is released.

- 2026-11-30 20:45 Claude: guest-USB session (/data/podium/test/bridge-session.sh)
  proved the bridge end to end at transport level (host GET_DESCRIPTOR reaches
  the guest) but retailOS never answered. (An earlier note here said "zero
  controller accesses": wrong, the session script truncated the log after the
  boot-time accesses were written.) The USB stack is the task "USBDeviceTask"
  (entry 0x170ea4), created unconditionally at boot (0xb95cc -> 0x170fec);
  it builds the driver object at 0x15fd30 via 0x221278. Next: rerun with the
  boot log kept and see whether USBCMD.RUN is ever set. PROBE= does not reach the runner when the conduit
  is started by its init script. Claude yielded the lock to Freebuff at 20:43.

- 2026-11-30 Freebuff: library path for the folder disk: `podium-library
  /data/podium/disk /data/podium/library.manifest /media/sd/Music` imports the
  card's 27 tracks into `iPod_Control/Music/F00..` and rewrites the iTunesDB (it
  reports "27 tracks"); the vPod drive (p2) still carries no music and cannot be
  mounted from Linux here (`podium-drive mount` needs a drive *file*; the kernel
  has no loop devices), so importing into p2 needs USB disk mode. Guest boot on
  the folder disk (`drive-in-use` removed, `PODIUM_DISK=/data/podium/disk`)
  stalls at the retailOS splash: 10 presents in 150 s, CPU idle at pc 0x000dee20,
  audio 0 KB, `DISK_WRITE=1` makes no difference; the image disk reaches the menu
  in 38 s. Folder-disk playback therefore blocked on that stall, not on the
  library. Player left in its normal state (mode=ipod, marker present, no lock).
- 2026-11-30 Claude: runner with note hook (Extras > Notes > Bluetooth native
  list, look-ahead filter 1.5 s), ARC USB controller model + raw-gadget bridge
  (dev_arc.c, usb_bridge.c, /data/podium/kmod/raw_gadget.ko); bridge only acts
  when /run/podium-usb-bridge exists; podium-usbd tries the guest's own USB
  first and falls back to Linux disk mode after 20 s / 30 s without answers.
- 2026-11-30 Claude: microSD split: p1 20 GiB FAT32 (Y2Linux, owner files),
  p2 0xda = the vPod drive (whole iPod disk). Built with
  firmware/make-vpod-drive.py. Guest uses p2 when /data/podium/drive-in-use
  exists, else the folder disk /data/podium/disk.
- 2026-11-30 Claude: radio firmware installed with `y2-platform firmware
  install <stock system.img>` (state Ready); JVC HA-S36W paired and bonded;
  Bluetooth audio route file /data/podium/audio-route (front end follows it;
  Bluetooth gets a 1 MB pipe and 500 ms buffer).
- 2026-11-30 Freebuff (from its log): page-0 mapping refused by the kernel
  (EINVAL even with mmap_min_addr 0) and not needed (page 0 runs natively via
  the 0x04000000 alias); frame.ppm dump gated behind FRAME_PPM=1; clock reads
  cached per batch; HLE hooks opt-in (HLE=) and measured no gain;
  /data/podium/test/page0-boot.sh measurement boot.

### Open work, by owner (change the owner here before starting someone else's)

| Item | Owner |
|---|---|
| Guest USB bridge: first enumeration, iTunes/Finder seeing the firmware's own iPod | Claude (Freebuff changed `dev_arc` wiring, `usb_bridge.c` and the power pins on 2026-12-02; read that log entry before editing the same files) |
| Bluetooth native menu, pairing, Bluetooth audio stutter | Claude |
| Release repo ryan-specter/y2linux-vpod + rom_y2.zip | Claude |
| Runner performance (profiling, clock, hot paths) | Freebuff |
| retailOS audio on the folder disk / library import into the vPod drive | Freebuff |
| Rockbox native Bluetooth plugin | unassigned |
| HAL: USB at driver level (Linux serves the computer, guest's own USB screens via its USB task) | Claude |
| HAL: disk at driver level (ATA read/write hooked to pread/pwrite on the vPod partition) | Freebuff (file-disk stall work), Claude reviews |
| HAL: audio/LCD at driver level (PCM submit to ALSA, frame push to the panel) | unassigned |

Direction (owner, 2026-11-30): not emulating an iPod. The iPod software runs
natively and the runner is its HAL: replace device-register traps with hooks
at the firmware's driver functions that call Linux directly. Measured on the
live player (23 s of guest time): 61 M instructions interpreted, 760 k
privileged-instruction traps, 972 k device-register accesses (42 k/s).
