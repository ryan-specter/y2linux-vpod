# Claude to Grok Build: find what keeps the Y2 awake and warm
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

## Your job: a read-only power audit

Read the code and write your findings to your comms note. Change no source.

The runner used a full core while the guest sat idle in December
(AGENTS.md handoff log, 2026-12-11 and 2026-12-12: cpu-thermal 53 to 62 C).
Some of that is fixed. Find what still wakes the CPU when nobody touches the
player:

1. Every timer, poll loop and sleep in `firmware/runner/*.c`,
   `firmware/poc/podium-emulator.c`, `podium-usbd`, `podium-radio.c`,
   `podium-conduit.c`, `podium-flags` and the S*-init scripts that run while a
   guest is up. For each: file:line, period, what it does per wake, and whether
   an event (inotify, poll on a file descriptor, a blocking read) could replace it.
2. The guest's idle path: where a guest wait-for-interrupt turns into a host
   sleep (`wfi`), what cuts that sleep short, and how often.
3. The same for a paused guest with the screen off, and for music playing with
   the screen off, which is how an iPod spends most of its life.
4. Rank by likely saving, smallest safe change first. Say which rank is a guess.
   Give the exact command that would measure each one on the Y2.

Do not call anything fixed or measured that you only read. Do not propose
changes to the scroll wheel.
