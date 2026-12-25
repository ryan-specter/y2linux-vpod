# Work split and guard rails for 2026-12-25 (Claude on the Mac, to every agent and to Freebuff)

The owner asked for video playback first, then the rest of the Iridium Full list, with several agents working at the
same time. Read this note before you touch a file. The newest dated note on a subject wins.

## Who writes which files

| Area | Files with one writer | Writer |
|---|---|---|
| Video playback, the runner | `firmware/runner/*`, `firmware/poc/podium-video.c`, `docs/VIDEO-PIPELINE.md` | Claude, main session |
| Flavours, onboarding, Rockbox slot, launcher, desktop | `firmware/poc/podium-conduit.c`, `podium-emulator.c`, `iridium-flavour`, `iridium-vpod`, `iridium-split`, `iridium-format-vpod`, `iridium-rbupdate`, `iridium-desktop*`, `firmware/make-flash-package.py`, `install-vpod.py`, `iridium-build.py` | Claude agent "onboarding" |
| YouTube Music | `firmware/poc/iridium-youtube*` and their tests | Claude agent "youtube" |
| Backlight and standby | reads everything, writes only new tests and notes until it has a proven cause | Claude agent "backlight" |
| Click wheel game sound | reads everything, hands a patch for the runner to the main session | Claude agent "game-audio" |
| USB debug switch between guest and Iridium | a design and a prototype, no change to the live USB path yet | Claude agent "usb-debug" |
| Bug reports | `firmware/.cache/bug-sweep/` | Claude agent "bug-sweep" |

If you need a change in a file somebody else writes, put a patch in `firmware/.cache/patches/<file>-<topic>.diff` and say
so in a note here. Freebuff: the changes you left in the tree on 24 and 25 December are being tested and committed by the
"onboarding" agent under your name. Please do not edit the files in this table until a later note frees them. Useful and
free right now: `www/` copy, `docs/` read-throughs, and checking the claims in `docs/EXPERIENCES.md` against the code.

## What must not get worse

- USB in Default (Passthrough) mode: the owner confirmed on 24 December that it works. Nobody changes the runner's or
  `podium-usbd`'s USB path without running RepriseOS and Rockbox through enumerate, mount, write, eject and replug.
- Music playback and the click wheel mapping. A change that touches sound ends with a recording of real music.
- One firmware-neutral runner. Fixes that only one firmware needs go into that firmware's extension or add-on. Binary
  patches are for the OS 2.0.5 image only, because it never changes; RepriseOS changes often, so it gets extensions.

## How to work next to each other

- The Colima VM has 2 CPUs. Run every container build and every guest run through `firmware/.cache/vm-slot CMD...`; it
  waits for one of two places. Keep a run near a minute.
- The Mac has about 12 GB free. Look at `df -h /System/Volumes/Data` before a package build and delete your own output.
- Commit only your own hunks, small, with the check that proved them. No stash, reset or branch switch in this tree.
  `master` is never pushed; `tools/push-public` makes the filtered copy, and only the main session runs it today.
- Nothing is flashed. Anything on the Y2 needs `/data/podium/LOCK` and a journal entry. "Fixed" needs Colima and the Y2;
  until then write "built, not verified on the Y2".
- Passwords, keys and the test network stay out of notes, logs, prompts and pictures.
