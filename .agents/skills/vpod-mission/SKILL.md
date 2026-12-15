---
name: vpod-mission
description: "Use for every task in this repository, before the first tool call and before every reply or delegation prompt. Enforces the mandatory skill chain (mission, goal, ponytail, deep-research, reverse-engineer-anything, impeccable), the preamble that must be prefixed to every prompt between agents and developers, the evidence rules for claims about the shipped device, and the definition of done. Applies to humans, AI CLIs and subagents equally, recursively."
metadata:
  version: "1"
---

# vPod mission protocol

This repository has one mission: make Iridium run the iPod software on the Y2
well enough to ship, with modular extensions for modern wireless features and
USB/iTunes sync that a Mac and a Linux host both accept without argument.

Every task inside it is worked through six skills. None of them is optional and
none is a one-off: the chain is applied to each prompt an agent receives, each
prompt an agent sends to another agent, and each handoff between developers.

## The chain, in order

Work top to bottom. When two skills disagree, the higher one wins.

| # | Skill | What it forces here |
|---|---|---|
| 1 | **mission** | Name which mission workstream the task serves and what it unblocks. A task that serves none is declined in one line, not done. |
| 2 | **goal** | Write the done-criterion before touching code: the exact behaviour, the check that shows it, and what stays unverified. No code before the criterion exists. |
| 3 | **ponytail** | The smallest complete change: reuse what exists, no new abstraction or option nobody asked for, finish the callers and tests it breaks, report what was skipped and the risk. |
| 4 | **deep-research** | Any external fact (a protocol, a firmware format, a host's behaviour, a library) is established from sources or from the device itself, with the source named and the date noted. No recalled claim about behaviour ships as fact. |
| 5 | **reverse-engineer-anything** | Any claim about a shipped binary, firmware image, IPSW or host agent is evidence-backed: file, offset, call path or trace. Static evidence never gets described as observed execution. |
| 6 | **impeccable** | Anything a person sees or touches — panel UI, menus, settings, the guest's own screens, this project's docs — meets the interface floor: real hierarchy, no placeholder craft, checked in the rendered result. |

`ponytail` has levels (`lite`, `full`, `ultra`); this repository runs `full`
unless a task says otherwise, because the Y2 is a live device with a real owner.

## Firmware neutrality (non-negotiable)

The layer models the device, not a preferred firmware. Branch on hardware and
protocol state — endpoint halts, CSW tags, OTGSC bits, descriptor bytes, timing
windows — not on a firmware name or `mode` string, except where the front end
chooses which guest image to boot. A workaround must repair the contract the
firmware relies on (a stall handshake, a packet boundary, a timing window), so
every firmware relying on that contract benefits; name the contract and cite
the trace. Firmware-specific identity and capability (Apple's checkpoint record,
Rockbox's INQUIRY strings, HID versus iAP) belongs to that firmware's own
presentation and must describe what it declares, never disguise one firmware as
another to satisfy a host. A fix proven for only one guest is not done: add a
synthetic-host or second-firmware case that exercises the same path.

## The preamble: every prompt, both directions

Every prompt to an agent — a subagent, another AI CLI on another machine, or a
developer picking up the work — starts with these two lines verbatim:

```
Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
deep-research, reverse-engineer-anything, impeccable). State the done-criterion
before editing, keep the diff the smallest complete one, and evidence every
claim with a file/offset, a trace or a command output.
```

An agent that receives a prompt without it applies the protocol anyway and says
which part the prompt was missing. That is what makes the application recursive:
the rule does not depend on the sender remembering it.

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

## Proof emails (every agent, every milestone)

**Every GUI test is a paired test on the real iPod Classic (hard rule).**
Every prompt and every agent must test, automate and observe any vPod GUI
behaviour on the real iPod Classic at the same time. Capture both units in one
Mac camera frame or video (`tools/cam-shot`, `tools/capture-camera.sh`,
`tools/dual-ui-bench`), and compare the Classic frames with the vPod frames.
A vPod-only GUI check is not evidence of parity. If the Classic is not on USB
debug or cannot be automated, film both together, record what it showed, and
label that side `not tested on real hardware`. Never report a vPod GUI fix as
verified without the simultaneous Classic observation.

**Pair terminal and sensor evidence 1:1.** Every terminal observation of the
player (an SSH result, a log line, a counter, a framebuffer capture) is paired
with one camera frame of the same moment, showing the device as the owner sees
it; every audio claim is paired with one microphone recording. A panel or
framebuffer capture is not a camera frame. If the sensor cannot capture, the
claim says `terminal only: <reason>`. Use `tools/cam-shot out.png`. When both
units are in the camera frame, the frame satisfies the paired-Classic rule.

A milestone the owner can see or hear is not delivered until the proof reaches
him. Send it with `tools/proof-mail` to `itsryanspecter@gmail.com`, subject
`[vPod] <area>: <claim> (<date>)`, with the proof **attached**: a panel frame,
a camera video, a microphone recording, or the host's own output. A path in a
README is not an attachment.

- **Time:** Iridium's `date -u` next to this Mac's `date -u`, then the guest's
  own clock in one frame.
- **Clickwheel games:** a video of play through the wheel, not a menu frame.
- **Music:** the Now Playing frame plus a mic recording at low volume.
- **FM radio:** the guest's Radio screen plus a mic recording of the station,
  and the frequency change.

The body states the build hashes, the commands, what was observed, what was
**not** observed, and one `Next:` line. Never claim an email the tool did not
print `sent:` for; when it prints `not sent:`, name the `.eml` it wrote and the
missing credential. `docs/PROOF-EMAILS.md` carries the commands.

## Done

A task is done when all of these hold, and the reply says which ones were not
reached:

- the done-criterion from step 2 is met and its check was actually run;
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

The repository carries this protocol and the ponytail set under
`.agents/skills/` (mirrored in `.claude/skills/` for Claude Code). The large
skills are installed per user, not vendored: `~/.agents/skills/` holds
`ponytail`, `impeccable`, `reverse-engineer-anything`, `find-skills`,
`mobile-app-ui-design` and `oil-ui` on the Linux workstation. An agent that
finds a skill missing reports the gap and continues with the protocol's rules
rather than silently dropping the step. `find-skills` is the tool for
installing another one; the owner has authorised installing what a task needs.
