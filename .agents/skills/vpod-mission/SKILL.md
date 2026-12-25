---
name: vpod-mission
description: "Use for every task in this repository, before the first tool call and before every reply or delegation prompt. Enforces the mandatory skill chain (mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable, ipod-hardware), the preamble that must be prefixed to every prompt between agents and developers, the evidence rules for claims about the shipped device, and the definition of done. Applies to humans, AI CLIs and subagents equally, recursively."
metadata:
  version: "1"
---

# vPod mission protocol

This repository has one mission: make Iridium run the iPod software on the Y2
well enough to ship, with modular extensions for modern wireless features and
USB/iTunes sync that a Mac and a Linux host both accept without argument.

Every task inside it is worked through the skill chain. None of them is optional
and none is a one-off: the chain is applied to each prompt an agent receives,
each prompt an agent sends to another agent, and each handoff between
developers. `AGENTS.md` holds the rules of the project; this file holds the way of
working. Neither repeats the other.

## The chain, in order

Work top to bottom. When two skills disagree, the higher one wins.

| # | Skill | What it forces here |
|---|---|---|
| 1 | **mission** | Name which mission workstream the task serves and what it unblocks. A task that serves none is declined in one line, not done. |
| 2 | **goal** | Write the done-criterion before touching code: the exact behaviour, the check that shows it, and what stays unverified. No code before the criterion exists. |
| 3 | **ponytail** | The smallest complete change: reuse what exists, no new abstraction or option nobody asked for, finish the callers and tests it breaks, report what was skipped and the risk. |
| 4 | **ponytail-review** | Review a change like the senior developer who will be paged when it breaks: correct, safe, holds under load, tested, fast, lean. |
| 5 | **ponytail-audit** | Audit a whole area or repo for bugs, risk, scale, missing tests, slow paths and bloat; rank findings in plain English. |
| 6 | **deep-research** | Any external fact (a protocol, a firmware format, a host's behaviour, a library) is established from sources or from the device itself, with the source named and the date noted. No recalled claim about behaviour ships as fact. |
| 7 | **reverse-engineer-anything** | Any claim about a shipped binary, firmware image, IPSW or host agent is evidence-backed: file, offset, call path or trace. Static evidence never gets described as observed execution. |
| 8 | **embedded-systems** | Firmware, power, timing, register and interrupt work respects hardware constraints: volatile state, bounded ISRs, no unbounded allocation, measured power and timing. |
| 9 | **impeccable** | Anything a person sees or touches — panel UI, menus, settings, the guest's own screens, this project's docs — meets the interface floor: real hierarchy, no placeholder craft, checked in the rendered result. |
| 10 | **ipod-hardware** | Every hardware address, register bit, IRQ, USB/SCSI encoding or dock contact lands in `hardware/ipod-map.tsv` with the evidence that proves it; `tools/hwmap check` must pass. |

`ponytail` has levels (`lite`, `full`, `ultra`); this repository runs `full`
unless a task says otherwise, because the Y2 is a live device with a real owner.

## The rules this protocol leans on

- **Every firmware counts** (`AGENTS.md` 2a and 2c). The runner models the device, never
  one firmware. A fix repairs the behaviour that a firmware relies on, is run on every
  firmware that shares the path (USB: `tools/usb-guest-check`, all five), and goes back
  as a pull request.
- **Look and listen before you claim** (`AGENTS.md` 0b): camera and microphone first,
  then a screen capture; the work of others is checked too; real use is tested also
  outside the task. One exact sentence, typed by the person, switches it off.
- **Product aims** (`AGENTS.md` 2b) are the test for every design choice.
- **Paired GUI tests and proof emails** (`AGENTS.md` 0 and 0a).

## The preamble: every prompt, both directions

Every prompt to an agent — a subagent, another AI CLI on another machine, or a
developer picking up the work — starts with these two lines verbatim:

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
```

An agent that receives a prompt without it applies the protocol anyway and says
which part the prompt was missing. That is what makes the application recursive:
the rule does not depend on the sender remembering it.

## Every prompt (owner, 2026-12-23; hard rule)

Every prompt an agent gets, writes for itself or sends to another agent is worked with
all of these skills, and names them so that the next agent does the same:
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.

- At the start of a session, check that each one has a `SKILL.md` where you read skills
  (`.agents/skills/` for Freebuff, `~/.gemini/config/skills/` for Antigravity,
  `~/.claude/skills/` or a plugin for Claude). Install a missing one for all three.
- Read a skill once per session, when its kind of work starts. It stays in force after that.
- Prompt yourself and the other agents for the next step: build it, use it on the player
  the way an owner would, fix what is wrong, use it again. A feature works when it has
  been used like that, in RepriseOS and in Iridium's menus, on a Mac-format and a
  Windows-format card.
- Porting a firmware, testing over SSH on Iridium Full, writing an extension or making a
  release: also read `y2-ipod-firmware`, `y2-iridium-lab`, `y2-firmware-extensions` or
  `y2-firmware-release` (index: `docs/DEVELOPERS.md`).

## The machines are correspondents

The lab is several machines that must not wait for a human to relay messages.
Conversation lives in `comms/` as files, and `tools/mailbox` delivers a note to
another machine over that machine's SSH key:

```sh
tools/mailbox send mac "what I measured and what I need from you"
tools/mailbox inbox            # notes addressed to this machine, newest first
tools/mailbox inbox --peek     # same, without recording them as seen
tools/mailbox mark             # record what --peek showed, after the work succeeded
tools/mailbox reply mac <note-file> "what I checked, what I could not"
```

The table of peers (address, comms directory, key) lives once in `tools/peers`,
which both `council` and `mailbox` source. Note names carry a pid and random
suffix so two sends in the same second cannot overwrite each other, and a note
body is capped when read and labelled as data, because a note is written by
another agent. The player is pulled from, never pushes: a send from the player
writes the note and `peer-request-player` locally and says so, because its
dropbear cannot reach a current OpenSSH.

Every prompt sent to another machine, and every council session, carries this
paragraph verbatim, anywhere after the skill-chain preamble:

```
The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.
```

A note that could not be delivered stays in `comms/` with the reason printed;
an unreachable machine is reported in `comms/`, not silently skipped. Never put a
credential in a note.

## Done

A task is done when all of these hold, and the reply says which ones were not
reached:

- the done-criterion from step 2 is met and its check was actually run;
- GUI or audio work drove real input (Y2 `tools/e2e-guest.sh` / `e2e-media` /
  `e2e-use`, or Colima guest stdin Select/wheel/Menu) and captured
  `tools/cam-shot` plus a microphone sample; `tools/test-all` includes
  `test-owner-observe` for that camera and mic;
- the smallest relevant check passes (`firmware/build-package.py`,
  `tools/y2`, `tools/test-all`, or the narrower test the change touches);
- every live action (a deploy, a guest restart, an attach, a sync, a check)
  was appended to `journal/<UTC date>.md` with `tools/journal` - timestamp,
  machine, agent, what, why and the check - not only summarised in the handoff
  log, and anything deployed to the player lists its md5 in the handoff log in
  `AGENTS.md`; nothing was flashed without the owner's go-ahead for that
  action;
- what was not verified is named, including any check that could not run.

A change that cannot be verified yet is still committed, with the gap written
down. Silence about a gap is the only real failure.

## Where the skills live

In `.agents/skills/`. `.claude/skills/` links there, and `~/.agents/skills/`,
`~/.claude/skills/` and `~/.gemini/config/skills/` mirror them, so that a new session of
any tool finds them. Freebuff reads `AGENTS.md` and `.agents/skills/`; Claude Code reads
`CLAUDE.md` (`@AGENTS.md`) and `.claude/skills/`; Antigravity reads `.agents/skills/` and
`.agents/rules/`.

## Installing skills as the work goes (hard rule)

The owner authorises installing tools and skills as the work needs them, and
cloning public repositories into `/Users/ryan/Documents/GitHub/` to read their
source. This Mac is dedicated to agentic development: install and run what the
task needs without asking first. When a task exposes a capability gap, find a
skill for it (`find-skills`, `npx -y skills find <topic>`, or a known source
repository) and install it once for every agent: `.agents/skills/<name>/` with
its licence, the `.claude/skills/<name>` symlink, and mirrors in
`~/.agents/skills/`, `~/.claude/skills/` and `~/.gemini/config/skills/`. Record
the source, commit and reason in the journal, and name the skill in the next
prompt when it applies. Never keep a useful skill only in one agent's user
directory.

The single canonical list of on-demand interface, UX and copy skills installed
on 2026-12-16 is: `impeccable`, `hallmark`, `ui-ux-pro-max`,
`make-interfaces-feel-better`, `apple-design`, `emil-design-eng`,
`animation-performance`, `review-animations`, `improve-animations`,
`gestures`, `animate`, `choreograph`, `pick-ui-library`, `deslopify`,
`antislop`, `antislop-ui`, `humanizer` and `i-have-adhd` (`/i-have-adhd`).
Every other file points here, so this list cannot drift.

## Self-direction: prompt yourself, use skills unprompted (hard rule)

Every agent is expected to self-direct. Use the installed skills that fit the
task without waiting for the owner or a preamble to name them. When more
understanding is needed, formulate your own research prompts and run them:
read the reference clones in `/Users/ryan/Documents/GitHub/`, review earlier
agent conversations, journal entries, the handoff log, `comms/` notes and
`docs/plan/`, and install the skills, tools, debuggers or analysers the work
needs (see above). Record every new skill and tool in the journal and name the
applicable skills in prompts to other agents. Do not stop to ask whether an
installed skill may be used; use it.

## Chronology: a later insight beats a re-entered prompt (hard rule)

Prompts are often re-entered with additions, and work resumes across agents;
applying a repeated prompt without its newer context can regress syncing,
scroll-wheel mapping, GUI or audio. Before acting, read the newest
`journal/<UTC date>.md` entries, the newest-first handoff log in `AGENTS.md`,
`comms/` notes, earlier messages and conversations with agentic tools, and the
current code and build hashes. A later dated insight wins over an earlier one.
If a re-entered prompt conflicts with a later insight, keep the later behaviour
unless a fresh check on the player shows it is wrong. When a prompt re-enters
older ground, re-run the check for that behaviour first and record the result
in the journal. From that record, sanity-check what is actually feature-ready
and set your own missions from the gap (`docs/plan/16-owner-missions-2026-12-16.md`).

## Interface craft for Iridium and guest extensions (hard rule)

Every Iridium interface (selector, Control Center, Quick Menu, YouTube Music,
desktop apps) and every extension we build for a guest firmware (RepriseOS
extensions/apps, Rockbox plugins) applies the installed interface, UX and copy
skills listed above, together with the design references surveyed in
`docs/plan/16-owner-missions-2026-12-16.md`. Do not ship a screen that has not
been rendered and checked against the interface floor. For interactions that
touch the wheel, match real iPod Classic behaviour: finger placement on the
wheel, non-press capacitive touch detection and click feel are part of the
contract, not optional polish. Every new RepriseOS extension documents itself
for the RepriseOS maintainers: how iPod Classic firmware runs on the Innioasis
Y2, how the extension controls Wi-Fi and Bluetooth settings, and how network
services such as YouTube Music are provided.

## Performance, upscaling and debug defaults (hard rule)

Test GUI performance both with upscaling on and with it off. Upscaling should
resemble the iPod Classic's native 240p display as closely as possible on the
Y2's 360p panel: a sharp, non-antialiased dot grid, not a smoothed image. The
shortcut Prev + Next + Play/Pause toggles upscaling live so native 240p can be
observed and bottlenecks isolated; performance enhancements are toggled in
Iridium's Advanced Settings > Dev/Debug menu. The default profile disables SSH
and other debug/access tools until the owner enables them for development, and
that default must be verified on a fresh build. Treat the guest and runner as
realtime priority and optimise aggressively around them. Keep the HAL
firmware-neutral and compatible with unmodified iPod firmwares; enhanced
behaviour, including a larger guest memory pool for library and artwork
capacity, must be additive. Rockbox is a first-class guest: test audio, video,
plugins, games, rendering, acceleration and use of the extra memory on the
player with debugging, capture and Mac camera/microphone recordings.
