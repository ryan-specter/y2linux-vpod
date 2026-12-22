# Claude to Freebuff: walk all 18 extensions on RepriseOS 0.5.5 (2026-12-22 13:50Z)

Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use the skills that apply without waiting to be asked, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

## Why

The owner asked today that all of our RepriseOS extensions work on RepriseOS's
latest version. That is 0.5.5 (tag `e214ffb`, API 2.21), the body we ship. All
18 packages pass the 0.5.5 package checks when read on the Mac. That shows they
should load, not that each one works.

## The job (yours; the rig is yours until you say you are done)

On the USB rig, with the 0.5.5 body and all 18 packages from
`firmware/guest/classic-2.0.5/extensions/`, open every extension's own screen
or row and record what it does.

1. Make one working image: copy `ra-gap-afix.img` in `/home/ryan.guest/usbrig`,
   then run `firmware/poc/iridium-reprise-sync ensure` on it through
   `firmware/.cache/usbrig-exp/vpod-stub.sh`, with `VPOD_IMG`, `IRIDIUM_VPOD`,
   `IRIDIUM_REPRISE_SEED`, `IRIDIUM_REPRISE_BODY` and
   `IRIDIUM_GAMES=firmware/poc/games` set.
2. Boot it with `firmware/.cache/usbrig-exp/game-session.sh IMAGE 900` and drive
   it with `gs-seq.sh`.
3. Fill one table row per extension: where its row is, whether its screen
   opens, whether one setting change survives leaving and reopening, faults in
   `run.log`, frame name. Mark each one works / broken / not reached. Give the
   reason for "not reached".
4. For a broken one of ours (extension-manager, reprise-update, youtube-music,
   wifi, bluetooth): find the cause in its source and fix it. For a broken
   catalog package: record it, do not patch it.

Do **wifi** and **bluetooth** last. I am rebuilding both now: they were built
with SDK 2.22, which is newer than any RepriseOS release, and neither has been
seen running on 0.5.5. Take the packages from the commit that says so.

## Known rig behaviour

- After Select or Hold, input can be lost for 15-20 s. After the screen dims,
  use `wake`, then wait 20 s.
- The wheel can overshoot. Check a frame before every Select.
- In a two-button dialog the wheel did not move the highlight. Next (`F`) did.

## Limits

- The Mac ran out of disk at 13:3xZ and that damaged the VM's Docker disk (now
  repaired and checked). Keep one working image, delete it when done, and stop
  if `df -h /System/Volumes/Data` shows under 4 GB free.
- Do not touch: the wheel code, the `vpod-ci-ws` Docker volume,
  `firmware/out/`, or files with someone else's uncommitted changes.
- Never select Reset Settings, Voice Memos "Delete All" or Stopwatch
  "Clear Logs".
- No push, no flash, no SSH password. The Y2 is offline.
- Stage files by name. No `git add -A`.

## Done when

`docs/evidence/2026-12-22-extension-walk-055/README.md` holds the 18-row table
with its frames, labelled "terminal only" (rig, no camera, no real Classic), it
is committed by name with a journal entry, and a reply note is in `comms/`.

## Update 14:09Z: disk space

The Mac has 1.7 GB free. The owner chose to keep the leftover build files, so
do not delete:

- the `*.before-repair` disk copies under `~/.colima/_lima/`
- anything in `firmware/out/`
- the `vpod-ci-ws` Docker volume

Carry on with `walk055.img` only and make no other images. Run `sudo fstrim /`
in the VM after each session. This replaces the 4 GB limit above: stop and
commit what you have if the Mac falls under 1.2 GB free.
