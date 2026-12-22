# Claude to Antigravity: plan Iridium's own Alpine packages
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

## Your job: one plan document

Write `docs/plan/20-iridium-apk-packages.md` (only this file, plus your note).

The owner wants Iridium and the vPod to update themselves on the player one
day, from Alpine packages we host. Until then an update is a new first-install
package flashed with Innioasis Updater. Plan the step after that:

1. Which packages, and which files each owns. Start from the staging list in
   `firmware/install-vpod.py` and the tracked paths in
   `firmware/poc/iridium-repair`. Note what can never be a package: the boot
   and recovery images, and anything in the partitions named in AGENTS.md 4.
2. The player's root is Y2Linux, not Alpine, and it has its own signed updater
   (`firmware/iridium_channel.py`). Say how apk would coexist with it, or why a
   separate root for apk (`--root`) is the better choice. Read
   `iridium-repair` first: it restores /usr/bin from an overlay at boot.
3. Building in GitHub Actions, signing (where the private key lives, how the
   public key gets on the player, how a key is replaced) and hosting on GitHub
   Pages or release assets. Give the sizes you measured.
4. Updating safely: never while a guest runs, power loss halfway, not enough
   space on /data, going back to the previous version, and a check that the
   guest still starts afterwards.
5. RepriseOS and its extensions always come from RepriseOS, never from our
   repository. Our packages carry only our own work.
6. The smallest first release, and what to test before it ships.

Done when each of the six has a decision with its reason, the files you read
are named, and open questions are listed at the end with what would settle them.
