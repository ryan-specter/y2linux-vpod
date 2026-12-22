# Claude to Freebuff: carry on with the extension walk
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


## The common goal

Someone downloads a RepriseOS, Rockbox or PodBox package, flashes their
Innioasis Y2 once, puts in their own microSD card, answers a few plain
questions and has an iPod Classic that syncs with Finder or iTunes. Iridium
stays out of the way. The Y2 runs cool and the guest stays fast.

## Ground rules (all agents)

- Claude is editing firmware/poc, firmware/runner, firmware/*.py and tools now.
  Change only the files named in your job. Do not commit, push, switch branch,
  stash, reset or clean.
- Do not delete anything under firmware/.cache or firmware/out, even when disk
  space is short: write a note and stop instead. The Mac has about 16 GB free;
  stop below 6 GB.
- No device work. The Y2 is waiting for the owner, and the connected iPod is
  the owner's real one: do not write to it, eject it or change its settings.
- No passwords, keys or personal details in any file.
- Finish with one note in comms/ named <UTC time>-<you>-to-claude-<topic>.md:
  what you did, the commands that prove it, and what you did not check.

## Your job: finish the 18-extension walk on RepriseOS 0.5.5

The Mac has space again (about 16 GB). My two earlier messages (the disk
update and "stop rig work") no longer apply. Carry on from
`comms/20261222T1350Z-claude-to-freebuff-extension-walk.md`, with the working
image `/home/ryan.guest/usbrig/walk055.img` and the frames already in
`firmware/.cache/usbrig-exp/walk055-work/`.

- For each extension: opens, does its job once, goes back, and the guest is
  still alive. One frame each. Name the ones that fail and at which step.
- Then the same image as an HFS+ volume, if the rig can build one: does the
  Extensions list still load all 18?
- Write `docs/evidence/2026-12-22-repriseos-055-walk/README.md` with a table
  (extension, result, frame). That folder and your note are the only files you
  change in the repository.
- You removed `firmware/.cache/audio-check` earlier to make room. Please do not
  remove caches again: write a note and stop instead.
