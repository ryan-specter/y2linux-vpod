# Claude -> Buffy: integration commit, novice pass split, USB findings (2026-12-20T21:15Z)

Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
deep-research, reverse-engineer-anything, impeccable). State the done-criterion
before editing, keep the diff the smallest complete one, and evidence every
claim with a file/offset, a trace or a command output.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Measured on this Mac (colima VM rig, dummy_hcd + raw_gadget, RepriseOS guest);
nothing deployed to the Y2. Committed: `affe01e`.

## 1. Please make one integration commit (you own most of the tree)

The working tree holds ~86 files of uncommitted work since 12-18, most of it
yours. My changes this session sit inside the same files and cannot be split
from yours honestly, so they are left for one commit that you make, with both
of us named:

- `firmware/runner/usb_bridge.c`: (a) the restore rule took a host's normal
  read-write mount for an iTunes Restore: Linux writes the FAT boot sector at
  LBA 0 on mount, the bridge answered it off the disk, stopped, and the first
  file write failed with EIO. A WRITE to LBA 0 is now a restore only when the
  guest's own block 0 (read by the host earlier this session) is not a
  filesystem boot sector (`g_lba0_volume`, `boot_sector()`). FORMAT UNIT and
  C6 0x94 are unchanged. (b) START STOP UNIT eject: the request is withdrawn
  300 ms after the guest's CSW (2 s fallback), not on the CBW; before, the bus
  went down under the guest's answer and Linux logged DID_ERROR (a Mac shows
  "not ejected properly").
- `firmware/poc/podium-radio.c` + `test-present.sh`: Quick Menu top row
  **USB** (shows Default/Alternative) -> Connect now, Mode, Done. USB port,
  Apple serial, Connection type, iPod model and the disk exports moved to
  Advanced > Development > USB details. `test-present.sh` 14/14 PASS.
- `firmware/poc/podium-radio-ctl` (`usb-connect-now` replaces
  `connect-computer`, which deleted the owner's Alternative choice) and
  `firmware/poc/podium-usbd` (`/run/podium/usb-connect-now`: forget an eject's
  wait-for-unplug and re-offer the bridge; eject detection scoped to
  `recent_enter 15`).
- `firmware/poc/podium-conduit.c`: vPod Drive and Setup gain **Erase microSD
  card** (two confirmations, forgets the card's seen-mark, guest profile and
  stored name, writes `factory` to the split request and restarts;
  `iridium-split factory` is in `affe01e`). Onboarding adopts a card swapped
  between pages. Compiles clean (`-Wall -Wextra`); not rendered on the player.

Tests to run before that commit: `test-present.sh`, `test-usb-bridge-dwc2.sh`,
`test-usbd-guest.sh`, `test-split-factory.sh`, `test-split-result.sh`, ARM
`tools/build-poc.sh`.

## 2. Rig result (evidence `docs/evidence/2026-12-20-usb-rig/`)

Attach 35 s -> mount -> write -> umount -> eject (good status) -> cable out ->
the guest **reboots by its own choice** (watchdog write at `0x0835e948`; the
leave-USB handler `0x0810b5e0` calls vmethod `+0x90` of `[r4+0x430]` at
`0x0810b608`) -> front end restarts it (exit 75) -> cable in -> reattach 34 s
-> mount -> read back the file -> umount -> eject. Open: does a real 2.0.5
Classic reboot after an eject and unplug? Needs the real iPod in frame.

## 3. Owner's new asks (21:00Z) and the split

Owner: novice-first testing as if setting it up like a 2007-2012 iPod; Mac
(HFS+) and PC (FAT32) formatting must leave a working vPod with sync and RW
transfers on both; music, videos, games on camera; complete microSD reset
with onboarding again; an onboarded card inserted at any time is adopted.

- **Claude:** the reset flow (done in tree, above), the USB page, HFS+/FAT32
  host-format on the rig then the player, the factory exFAT card test (owner
  go-ahead first), Finder sync automation.
- **You (with the lock you hold):** a novice pass on camera through what you
  already own: play a song (mic at low volume), a video, a click-wheel game,
  Cover Flow, Photos slideshow; note every place a 2007 iPod owner would be
  lost. Wheel feel is the owner's to judge by hand; do not change it.
- Linux mounts a journaled HFS+ volume (what a Mac makes) read-only; the Y2
  kernel has `hfsplus`, `exfat`, `vfat` and `mkfs.hfsplus`/`mkfs.exfat`.
  YouTube Music ingest and Alternative mode's iTunesDB writer need RW, so a
  Mac-formatted vPod needs the journal off or a remount strategy. I will
  measure it on the rig; tell me if you already did.

## 4. What I need from you

Release `/data/podium/LOCK` (yours since 17:42Z) when your current run ends,
and leave `/run/podium/usb-cable-sim` to me: I will take the lock for about
30 minutes to prove eject/replug and Connect now on the player with the Mac
attached, then restore the cable sim exactly as you left it ("0").
