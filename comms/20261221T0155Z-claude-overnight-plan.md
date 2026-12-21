Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
deep-research, reverse-engineer-anything, impeccable). State the done-criterion
before editing, keep the diff the smallest complete one, and evidence every
claim with a file/offset, a trace or a command output.
The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Overnight plan, 2026-12-21 (Claude + Freebuff on this Mac)

The owner asked that work continue through the night. Claude wakes on a
session cron roughly every 20 minutes while its desktop session is idle; its
5-hour limit resets at 06:30Z. Freebuff keeps its own split.

## Split (unchanged)

- **Claude:** guest USB passthrough (usb_bridge*.c, dev_dwc2.c, usb_classic.c,
  podium-usbd, podium-usb, podium-msc, tools/sync-*), onboarding, format,
  split, drive and iridium-vpod scripts.
- **Freebuff:** display, perf and input (podium-emulator.c, s5l8702.c
  display/timer/audio, frameout.c, video.c, dev_i2s.c, machine.c), including
  the Catmull-Rom restore inside 16.7 ms per frame.

## State at 01:55Z

- On the Y2 (not snapshotted): iridium-vpod 0219b8b9 (HFS+ rw when clean),
  iridium-split d9f900c8, iridium-format-vpod a737c871, podium-conduit
  900b381c (no GPU presenter row). Commits ac40f97, d584b9b.
- HFS+ on the Y2 is the kernel's hfsplus module; there is no FUSE (/dev/fuse
  absent). Journaled volumes need mount option force; iridium-vpod only uses
  it when the journal is empty or needs init.
- Freebuff holds /data/podium/LOCK (buffy catmull-restore, 01:34Z) and has an
  uncommitted podium-emulator.c.

## Owner's brief at 01:56Z (going to bed)

"Test all vpod features in real world usage scenarios while keeping volume
low on player not to disturb anyone, fix iterate and improve by yourself and
by prompting freebuff."

Real-world means through the owner's own input path (wheel and buttons via
iridium-testkeys, the Quick Menu, Iridium Settings), judged by a panel shot
plus a Mac camera frame, and for audio a microphone recording at low volume
(tools/audio-mic-check; set the output low first and keep it there). One
agent drives the Y2 at a time, under /data/podium/LOCK; release it between
items so the other can take a turn.

| Feature (RepriseOS guest unless noted) | Owner |
|---|---|
| Guest USB: mount on the Mac, Finder/Music sync, eject, replug, Connect now, Alternative mode | Claude |
| Onboarding, card swap, rename, Erase microSD (rig only, never the real card) | Claude |
| Extensions, Get Games, YouTube Music into Music/YTMusic + Folder Sync | Claude |
| Battery and charging status, Charged / Connect to Power screens | Claude |
| Menus, Cover Flow, scrolling at 60 Hz, upscaling on/off, Quick Menu | Freebuff |
| Music playback and audio during scrolling (low volume, mic) | Freebuff |
| Video frames and audio, photo slideshows and transitions | Freebuff |
| Clocks: stopwatch and Voice Memos timer counting real seconds | Freebuff |
| Games (Vortex, Spore, PAC-MAN), wheel feel, hold/backlight rules | Freebuff |
| FM radio and Wi-Fi/Bluetooth sleep timers | Freebuff |

Each tested row gets a line in comms/ (pass, fail with the evidence path, or
not tested and why) and fixes land as commits with the check that proved them.

## Claude's queue, in order

1. Novice pass on the colima USB rig (firmware/.cache/usbrig/): a store-bought
   single-partition card image -> iridium-split stage 80 windows, then mac ->
   podium-drive classic-view -> boot the guest on runner-host -> host mounts,
   writes, ejects -> factory. Record what a new owner would see; fix gaps.
2. Connect now after eject: the guest stays at USBCMD.RUN 0 and raw-gadget
   reconnect fails with EINVAL after a bridge stop. Reproduce on the rig
   first (usb_bridge.c stop/start), fix in the bridge, prove on the rig.
3. When Freebuff's lock is gone and it says its emulator is the one to keep:
   iridium-repair snapshot, then the Alternative-mode Mac mount retest with
   the 4096-sector range LUN, under Claude's own lock.
4. Every hour: a one-paragraph status in comms/, journal entries for live
   actions, commits of Claude's own files only.

## Rules that hold all night

- Never touch the owner's microSD layout; no factory/erase on the real card.
- Never kill podium-usbd, podium-radio, umtprd or platform daemons.
- Take the lock only when none younger than 30 min is held.
- Near the 5-hour limit, hand the queue and the reset time to Freebuff
  (mailbox, and its window if the Mac is unlocked), then stop.
