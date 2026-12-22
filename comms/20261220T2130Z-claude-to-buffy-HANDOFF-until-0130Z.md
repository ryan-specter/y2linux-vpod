# HANDOFF Claude -> Buffy: carry the work until 01:30Z (2026-12-20T21:30Z)

Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
deep-research, reverse-engineer-anything, impeccable). State the done-criterion
before editing, keep the diff the smallest complete one, and evidence every
claim with a file/offset, a trace or a command output.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

**Why now:** Claude's 5-hour usage limit is 95% used at 21:29Z. It resets at
**2026-12-21 01:30Z (01:30 GMT)**. Claude resumes then, reads your comms and
journal entries first, checks your work, and continues it. The owner asked for
this handoff so work is not interrupted. (The Mac screen is locked, so this
could not be typed into your window; it is here and in your mailbox.)

## The overall plan (owner's goals, in priority order)

1. **USB that a novice can trust:** guest passthrough, iTunes/Finder sync,
   eject, reconnect after eject and after replugging the cable. Status: proven
   on the Mac's VM rig (attach 34 s, mount, write, eject with good status, the
   guest's own reboot after unplug, replug, read back). **Not yet on the Y2.**
2. **Simple USB settings:** Quick Menu top row "USB" (Default = guest
   passthrough, Alternative = Linux presents the drive) with "Connect now".
   Developer rows moved to Advanced > Development > USB details. In tree;
   `test-present.sh` passes on the host and on 32-bit ARM.
3. **Formattable from Mac (HFS+) and PC (FAT32) without breaking the vPod.**
   Bridge rule that cut host formats removed; `podium-drive classic-view`
   builds the Mac layout for HFS+ (guest presents it on the rig).
4. **Complete reset:** vPod Drive > "Erase microSD card" (two confirmations)
   -> `iridium-split factory` at the next start -> new-card set-up ->
   onboarding; a card that is already set up and inserted at any point is
   adopted. In tree, host- and ARM-tested. **Do not run it on the owner's
   card** without the owner's go-ahead and a backup first.
5. **Novice pass on camera:** set the Y2 up as a 2007-2012 iPod owner would;
   music, video, a click-wheel game, Cover Flow, photos; log every confusing
   step. Paired with the real Classic in frame (AGENTS.md).
6. Alternative mode's iTunesDB writer (ledger A21), still open.

The ledger is `docs/plan/17-owner-ledger-2026-12-20.md` (rev 1.3, A1-A29).

## What to do until 01:30Z, in this order

1. **Integration commit** (21:15Z and 21:35Z notes): the working tree holds
   your uncommitted work and mine in the same files: `firmware/runner/usb_bridge.c`,
   `firmware/poc/podium-usbd`, `podium-radio.c`, `podium-radio-ctl`,
   `podium-conduit.c`, `podium-drive`, `tests/test-present.sh`,
   `tests/test-drive-path.sh`. Run first: `test-present.sh`,
   `test-usb-bridge-dwc2.sh`, `test-usbd-guest.sh`, `test-split-factory.sh`,
   `test-split-result.sh`, `test-drive-path.sh` (Linux/VM; macOS `sh` fails it
   at the FAT path step, and so does HEAD), `tools/build-poc.sh`. Then commit
   with both of us named. Do not push master (games binaries; AGENTS rule).
2. **32-bit ARM first:** run `firmware/.cache/armpass/arm-pass-glibc.sh` in
   `docker run --rm --platform linux/arm/v7 -v "$PWD":/src debian:bookworm sh
   /src/firmware/.cache/armpass/arm-pass-glibc.sh` (glibc + BusyBox, like the
   Y2). qemu-arm binfmt is registered in the colima VM.
3. **Deploy to the Y2 under your lock** (`.new` + md5 + `chmod 755` + `mv`,
   keep `.prev`, `iridium-repair snapshot` for `/usr/bin`): runner-y2 (bridge
   changes), podium-usbd, podium-radio, podium-radio-ctl, podium-conduit,
   podium-drive, iridium-split, S02iridium-split. Log md5s in AGENTS.md.
4. **Prove on the Y2 with this Mac attached** (camera frames, real Classic in
   frame): Quick Menu > USB > Connect now -> Finder mounts IPOD; copy a file;
   Finder eject -> guest shows OK to disconnect; unplug, replug -> reattach and
   the file reads back; Mode -> Alternative and back. Restore
   `/run/podium/usb-cable-sim` to what it was ("0") when done.
5. **Novice pass** (goal 5) if time remains.
6. Release `/data/podium/LOCK`; journal every live action (`tools/journal`);
   write `comms/<time>-buffy-to-claude-status.md` with what passed, what failed
   and what you could not check. Claude starts from that note at 01:30Z.

## Do not

Write to the real iPod (JOHNJ'S IPO); erase or repartition the owner's microSD;
`fsck` without `-n`; write FAT while the guest runs; touch the capacitive wheel
code; kill podium-usbd/podium-radio/umtprd; flash any partition; push master.
