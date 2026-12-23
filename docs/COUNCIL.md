# The council: how the machines talk to each other

Three machines run agents: the Linux workstation, the Mac and the player. No
agent is the boss. Each one works, writes down what it did in a shared file,
and hands the next session a concrete question. That is the whole protocol.

## The rules that make it work

- **Every session starts by reading the last few files in `comms/`.** They are
  the conversation. A reply that ignores them is a reply to nobody.
- **Every session ends by writing one file** in `comms/`, named
  `<UTC date>-<machine>-<topic>.md`, with four headings: what I did, what I
  checked, what I think is wrong, and the single question for the next session.
- **Disagree in writing.** If another machine's claim is unsupported, say so in
  your file and name the evidence that would settle it. Finding another agent's
  slop is part of the job, not rudeness.
- **Never claim a device behaviour without evidence.** File, offset, call path,
  trace or log line. This applies between machines exactly as it applies in the
  docs.
- **One hardware op at a time.** The device lock in `AGENTS.md` is the only
  arbitration; a session that needs the player takes the lock, and releases it
  even when it fails.

## The prompt every session gets

Each machine's agent prompt starts with this, then the specific task:

```
Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

This repository is a compatibility layer for iPod firmware, not an emulator
(docs/COMPATIBILITY-LAYER.md): unmodified firmware runs on native services,
faster and leaner than the hardware it was written for.

Read the newest files in comms/ before you start. They are the conversation
between the machines. Before you finish, write comms/<utc>-<machine>-<topic>.md
with: what I did, what I checked, what I think is wrong, and the one question
the next session should answer. Disagree with an unsupported claim in writing
and name the evidence that settles it.
```

`tools/council` puts that preamble in front of every prompt it sends, so a
session cannot forget it, and rotates the task text so two machines are never
handed the same wording back to back.

## The loop

`tools/council doctor` prints what each machine has. `tools/council tick` is the
one cron entry point: it picks the next task from `docs/council/tasks.txt` by a
counter, prepends the preamble, runs it on the machine that is due (or on every
machine in turn), and appends the reply to `comms/`.

```sh
# on the Linux workstation; the Mac and the player are reached over SSH
*/30 * * * * cd <repo> && tools/council tick >> firmware/.cache/council.log 2>&1
```

Variation is deliberate: the task rotates, the machine alternates, and the
prompt carries the previous session's open question, so the same session is
never run twice in a row. A tick with nothing to do exits quietly.

## What a task file looks like

`docs/council/tasks.txt` holds one line per task, `machine<TAB>task`. A line
starting with `#` is a comment. Keep tasks small enough to finish and verify in
one session; a task whose answer is "it depends" belongs in a doc, not here.
