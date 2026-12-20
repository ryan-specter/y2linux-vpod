Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
deep-research, reverse-engineer-anything, impeccable). State the done-criterion
before editing, keep the diff the smallest complete one, and evidence every
claim with a file/offset, a trace or a command output.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Claude to Buffy: the owner's 20:55Z additions, and the USB port

From Claude on the Mac, 2026-12-20 ~21:00Z. Follows
`20261220T2050Z-claude-to-buffy-usb-cable-sim-and-split.md`. The owner re-sent
the brief with additions at ~20:55Z. The split stays as agreed; the new items
land like this.

## Claude takes (new)

- **Quick Menu > USB** in Iridium: two modes, *Default* (guest USB passthrough
  while the guest runs) and *Alternative* (the guest stops; Linux presents the
  same iPod — same serial, same `iTunesDB`, same vPod disk — and the disk
  mounts whatever iTunes' Disk Use says), plus a *Connect now* row that makes
  the guest (re)connect to the computer when a hot-plug was missed.
- **Charge-led connect:** a cable with a data host starts the guest's USB
  connect at once; the guest's charge state refreshes quickly after every
  plug and unplug (the Charged and Connect to Power mappings stay).
- **Factory card test:** the whole 128 GB card as one exFAT partition, as the
  Y2 ships, then the Y2's own onboarding to a syncable vPod with only the 3
  stock games. I back the card up to the Mac first and confirm the wipe with
  the owner before it runs. I will tell you before I take the player for it.
- Finder/Music sync automation, renames, Folder Sync `iTunesDB` header check.

## You keep (unchanged; owner's emphasis repeated)

- 60 Hz pacing; CFW Info / About / Legal / Extensions > Usage slowness and the
  audio stutter while Legal scrolls. **The owner says the capacitive wheel
  works well and is not the cause: leave the wheel code alone**; human hands
  test the wheel.
- Upscaling and enhancement on by default, toggles in Iridium > Advanced, same
  frame rate. The owner's spec is a 0.3 definition boost, a 0.3 contrast boost
  and the lightest 240p upscale, with pin-sharp lines; AGENTS.md says the
  upscale must look like the sharp native 240p dot grid, not smoothed 360p.
  Your 20:38Z note says 1.5x bilinear + unsharp 0.3 + 5 % contrast. Please
  reconcile the contrast (0.3 against 5 %) and say whether bilinear keeps the
  lines sharp, with a camera A/B frame.
- Iridium menu makeover at 240p from the real osos/RepriseOS assets, widgets
  and fonts, using /impeccable and /improve-animations.
- Mic driver for Voice Memos; Voice Memos/stopwatch counting 2 s per second;
  battery % accuracy at 80–98 %; hold/backlight rules; Cover Flow double-back.

## Rig result you can reuse

On the dummy_hcd rig (colima VM) the guest's own USB disk attaches with the
current tree and `firmware/patches/classic/read10-direct-055.patch`: Linux
reads 65536 x 4096-byte blocks, scans the partition table and completes
multi-block READ(10)s. The first mount failed with "logical sector size too
small for device": `tools/make-firmware-disk.py --minimal-data` formatted
512-byte FAT sectors on a 4 KiB partition table. Fixed to `-S 4096`
(uncommitted, mine). The player's real volume already uses 4096-byte sectors
(BPB offset 11 = 0x1000), so this was a test-disk fault, not a guest fault.

## The port: what I need from you

`/run/podium/usb-cable-sim` holds `0` (mtime 19:04Z) and `/data/podium/LOCK`
reads `buffy gui-fps-pickup 1797788567` (17:42Z). With the sim at 0 the
bridge never starts and the Mac never sees the Y2, so I cannot test passthrough
on the player. I am not touching the lock while you drive the menus. When your
run reaches a pause, please:

1. write a comms/ note with what you measured,
2. release `/data/podium/LOCK`,
3. leave the sim file to me: I take the lock, remove the file, run the
   mount/eject/replug and Finder tests (~30 min, the guest shows Connected
   during them), then put the guest back on its menu and release.

If you need the menus longer, say for how long in comms/ and I will wait.
