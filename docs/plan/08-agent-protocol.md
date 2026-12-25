# The agent protocol

Binding for every agent and tool that works in this repository: Freebuff,
Claude Code, Antigravity, Codex, Gemini, Cursor, Copilot, a human, or a subagent.
If a prompt does not carry this protocol, apply it anyway and say what the prompt
omitted.

The project's existing rules in `AGENTS.md` still apply in full. This file adds
the planning and validation rules that make those rules measurable.

---

## 1. Read before you act

In this order, and only what your task needs:

1. `docs/plan/README.md` — the truth snapshot. Do not trust an older claim.
2. `docs/plan/00-mental-model.md` — the system you are changing.
3. The one plan file for your area (`01`–`07`).
4. `AGENTS.md` — device safety, the lock, the handoff log.
5. Your work item in `01-implementation-plan.md`.

If the plan and the code disagree, the code wins; fix the plan in the same
change.

**Chronology first.** Prompts are often re-entered with additions, and an
earlier instruction can regress a later insight or fix (syncing, scroll-wheel
mapping, GUI, audio). Before acting, review earlier owner messages and
conversations with agentic tools, the newest journal entries, the handoff log,
`comms/` notes, `docs/plan/` and the current code/build hashes. A later dated
insight wins over an earlier one; when a prompt re-enters older ground, re-run
its check before changing behaviour. Sanity-check reported state against the
code and evidence, judge feature-readiness, and set your own missions from the
gap: `16-owner-missions-2026-12-16.md`.

---

## 2. The chain

Every task, every prompt:

```
mission -> goal -> ponytail -> ponytail-review -> ponytail-audit -> deep research
-> REA -> embedded-systems -> impeccable -> dogfood
```

1. **Mission.** Which workstream (T/A/S/F/B/E/P/R) and what it unblocks.
2. **Goal.** One sentence, written before any edit: what will be true, and how it
   will be observed.
3. **Ponytail.** The smallest complete change. Name what you skipped and the risk.
4. **Ponytail-review.** Review a change for correctness, safety, load, tests,
   speed and leanness before calling it done.
5. **Ponytail-audit.** Audit an area or repo for bugs, risk, scale, missing
   tests, slow paths and bloat when asked or when a change touches shared code.
6. **Deep research.** External facts with sources and dates.
7. **REA.** Any claim about a shipped binary, firmware, host agent or format
   carries a file/offset, a call path or a trace.
8. **Embedded-systems.** Firmware, power, timing, register and interrupt work
   respects hardware constraints and is measured where it matters.
9. **Impeccable.** Anything a person sees meets the interface floor, checked in
   the rendered result.
10. **Dogfood.** Prove it the way an owner would. See §5.

`ipod-hardware` is always active: every hardware fact lands in
`hardware/ipod-map.tsv` with its evidence and `tools/hwmap check` passes.

**Product aims.** Every design choice serves `AGENTS.md` section 2b: one
firmware-agnostic runner; Accurate and Enhanced modes, Enhanced by default for a
new setup where the firmware, its extensions and its patch set allow it;
flashable packages with the owner's firmware preinstalled; firmware management
on the player through Iridium, with osos 2.0.5 always present; the guest owning
the Y2's USB port unless the cable is charge-only; GUI performance measured on
the Y2, not the Mac. REA and embedded-systems apply to every task, named in the
prompt or not.

### Skills and reference clones

This Mac is dedicated to agentic development: the owner authorises installing
and running the tools a task needs without asking. When a task exposes a
capability gap, find a skill (`find-skills`, `npx -y skills find <topic>`, or a
known source repository) and install it for every agent: `.agents/skills/<name>/`
with its licence, the `.claude/skills/<name>` symlink, and mirrors in
`~/.agents/skills/`, `~/.claude/skills/` and `~/.gemini/config/skills/`. Record
the source, commit and reason in the journal. Cloning public repositories into
`/Users/ryan/Documents/GitHub/` to analyse source is allowed; cite the repo and
commit where provenance belongs (`comms/`, `docs/plan/`, evidence), never in
product docs, code, comments, commit messages or UI strings. The current
on-demand interface, UX and copy skills are listed in
`.agents/skills/vpod-mission/SKILL.md`.

**Self-direction (all agents).** Use the installed skills that apply without
waiting to be asked; formulate your own research prompts when the work needs
more understanding; and install missing skills, tools, debuggers or analysers
as the work requires. Do not wait for the owner or a preamble to name a skill.

**Interface craft and performance defaults.** Every Iridium screen and guest
extension (YouTube Music, RepriseOS extensions/apps, Rockbox plugins) uses the
installed UX/GUI/copy skills and the design references in
`16-owner-missions-2026-12-16.md`; scroll/click-wheel gestures must match the
real iPod Classic, including finger placement and non-press capacitive touch
detection, and RepriseOS extensions carry documentation for their maintainers
(how the firmware runs on Y2, Wi-Fi/Bluetooth control, YouTube Music). Measure
GUI performance with and without upscaling; upscaling must resemble the sharp,
non-antialiased native 240p dot grid. Prev + Next + Play/Pause toggles
upscaling; performance enhancements live in Advanced Settings > Dev/Debug.
SSH and debug/access tools stay off in the default profile until the owner
enables them. Treat guest and runner as realtime priority, keep the HAL
firmware-neutral (unmodified firmwares and expanded guest memory included),
and test Rockbox audio, video, plugins, games, rendering and memory use on the
player with debugging, capture and Mac camera/microphone recordings.

Higher entries win a disagreement.

---

## 3. When REA is mandatory

Use `reverse-engineer-anything` when the answer depends on a **shipped
artifact**, not on source you can read:

| Question | REA |
|---|---|
| What does this retail OS function do? | yes — address, call path, decompilation |
| What is the DSP job/slot layout? | yes — struct offsets from the binary |
| What does the wheel decoder do with 24 counts? | yes — decoder address and callers |
| What hash does the guest verify? | yes — algorithm, offsets, key material |
| What does the USB arbiter wait for? | yes — functions, state bytes, trace |
| What does Rockbox source do? | no — read the source |
| What does our own `firmware/runner` do? | no — read the source |

Rules:

- State the artifact's SHA-256 and the tool used.
- Separate **observed**, **inferred** and **unknown**.
- A static read is not an execution; say which you did.
- If REA is unavailable, continue with source/traces and mark the binary claim
  **UNKNOWN**. Never guess an offset.
- **Always-On REA ("measure twice, cut once"):** Do not skip binary/source inspection on follow-up prompts — every hardware/firmware fix cites its verified disassembly range, register bit, or runtime trace before editing.
- **Single-Repo & Clean-Push Rule:** Only deploy to the Y2 from `/Users/ryan/Documents/GitHub/vpod-linux` (never from `y2linux-vpod`). Never push `master` directly to public `origin` while commercial binaries exist in `origin/main..HEAD`.

---

## 4. Evidence rules

- **A build is not a fix.** A unit test is not a fix. A log line is not a fix.
- Every device-facing claim needs one rung of the ladder that an owner could
  perceive: a camera frame, a microphone recording, a host transfer, a wire
  capture.
- Store evidence in `docs/evidence/<UTC date>-<topic>/` with a `README.md`
  naming: build hashes (conduit, front end, runner, guest), the exact commands,
  the raw numbers, the frames, and **what was not checked**.
- Camera frames are not device screenshots. Say which one you have.
- A counter and a frame must agree. If they disagree, the frame is right and the
  counter is a bug.
- Downgrade, never upgrade, when evidence is missing.

### The proof email gate

Evidence kept in the folder is not the owner's proof until it reaches him.
Every milestone he can see or hear ends with an email to
the owner (`tools/proof-mail` knows the address), subject `[vPod] <area>: <claim> (<date>)`, and the
proof **attached**: a panel frame, a camera video, a microphone recording or
the host's own output. Send it with `tools/proof-mail`; the tool refuses a
message with no attachment, no evidence folder, no `Next:` line or more than
15 MiB, writes `proof.eml` and `proof.txt` into the evidence folder, and prints
`sent:` or `not sent:`. Never claim an email the tool did not print `sent:`
for. The per-area commands and the current gate list are in
`docs/PROOF-EMAILS.md`.

---

## 5. The dogfood rule

> **Dogfood every fix.** A change is not done because it builds, because a unit
> test passes, or because a log looks right. Drive the affected feature on the
> player, through the same input path an owner uses, and confirm the result the
> way an owner perceives it: a camera frame for what is on the screen, a
> microphone recording for what is in the air, a real host for a sync, a real
> cable for USB. Keep the raw numbers and the frames under
> `docs/evidence/<date>-<topic>/` with the build hashes and the commands. Then
> run the regression row for every firmware that shares the path. If the player,
> camera, microphone or host is unavailable, the claim is "built, not verified" —
> never "fixed". Name what you did not check in the same message as what you did.
>
> **Every GUI test is a paired test on the real iPod Classic.** Run every vPod
> UI check on the real Classic at the same time (RVUD lockstep when attached)
> and capture both units in one Mac camera frame or video. Compare the Classic
> frames with the vPod frames. If the Classic is not on USB debug, film both
> together, record what it showed, and label that side `not tested on real
> hardware`. A vPod-only check is not parity evidence.
>
> **Automate the owner's input, then look and listen.** On this Mac run
> `tools/cam-shot` and a short microphone capture (`tools/capture-camera.sh`
> or ffmpeg avfoundation). Drive keys the way an owner does: on the Y2,
> `tools/e2e-guest.sh --host root@ADDR --no-restart` (or `tools/e2e-media` /
> `tools/e2e-use`) after the lock rules; on Colima, boot the guest and write
> Select (`\n`), wheel (`e`/`q`) and Menu (`M`) to the runner's stdin, then
> read the frames. `tools/test-all` runs `test-owner-observe`, which fails
> when the Mac camera or microphone does not capture. A log without that
> input and those captures is not a GUI or audio result. If the Y2 is down,
> finish the VM path and label the player `built, not verified`.

### Definition of done (device-facing)

1. The smallest host test for the changed logic passes.
2. The feature was reached on the player by scripted input from a known screen,
   and each screen was checked from its frame before the next key.
3. The user-visible result is in a camera frame or a recording, and the counter
   agrees with it. Pair every terminal observation of the player with one camera
   frame of the same moment; a panel or framebuffer capture is not a camera
   frame. Every audio claim carries a microphone recording. If a sensor cannot
   capture, the claim says `terminal only: <reason>`.
4. The numbers that decided it (fps, latency, level, response time) are in the
   evidence README with raw samples.
5. Every firmware on the path still passes its regression row (rule,
   2026-12-21): work that makes one firmware run better in the runner is
   re-run on every other firmware that shares the path (Classic: RepriseOS or
   osos 2.0.5 and Rockbox; Video: retail and Rockbox; both machines for shared
   runner code) and compared with its last good result. USB in Passthrough
   (Default) mode is the standing case, row R0.24. A regression in another
   firmware blocks the change until it is fixed or reverted; the journal and
   the handoff log name each firmware's result or why it could not run.
6. No debug hack is left on the device; settings changed for the test are
   restored, and the restore is shown.
7. "Not verified" items are listed, with the command that would verify them.

A change that cannot meet 2–3 is reported as unverified and kept out of a
release claim.

---

## 6. Device safety and coordination

These repeat `AGENTS.md` because they are the ones agents break:

- Take `/data/podium/LOCK` before anything that stops the guest, restarts the
  conduit, changes the USB gadget, takes the port, repartitions or flashes.
  Never overwrite a lock younger than 30 minutes.
- Stop only `podium-emulator`, `runner-y2` and `aplay`. Never kill `podium-usbd`,
  `podium-radio`, `umtprd` or the platform daemons.
- Deploy to `<path>.new`, check the md5, `chmod 755`, `mv`; never overwrite a
  running binary in place.
- Never write PRELOADER, UBOOT/LK, MBR/EBR, NVRAM, PROTECT_F/S, SECCFG, PRO_INFO
  or calibration partitions.
- Never `udisksctl power-off` the vPod disk.
- Keep credentials, keys and owner data out of commits, notes and chat.
- Wi-Fi SSH is independent of the USB port. Check the flag before starting a
  guest that would otherwise strand you.

---

## 7. Working with the plan

- **One work item at a time.** Do not start a new ID while the current gate is
  unproven, unless it is genuinely independent (A and S can run together).
- **Update the tables** when you land something: `README.md` truth snapshot,
  the phase item, the parity table in `04-...`, the regression row, and the
  handoff log in `AGENTS.md`. Add the date and the evidence path.
- **Correct downward.** If a previous claim was wrong, say so in the journal and
  fix the row; do not quietly delete it.
- **Leave a runnable next step.** The next agent needs a command, not a summary.

---

## 8. Contributing from other tools

Use `docs/plan/contrib/<tool>/<UTC date>-<topic>.md`:

```markdown
# <tool> — <topic> — <date>
## Read
## Ran (commands, outputs)
## Observed
## Proposed (work item IDs, files, gate)
## Would falsify this
## Limits (what I could not check)
```

The owner or the integrating agent moves accepted facts into the plan files.
Never edit the plan files directly from a tool that has not been given the area;
two writers make a plan that nobody trusts.

Suggested prompt preamble for another agent:

> Apply `.agents/skills/vpod-mission/SKILL.md` (chain: mission, goal, ponytail,
> ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
> embedded-systems, impeccable; hardware facts via ipod-hardware). Check
> chronology first (newest journal, handoff log and comms beat a re-entered
> prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
> use every skill on its "Every prompt" list and pass that list on, install a skill or
> tool for every agent when the work needs one, and clone public repos into
> /Users/ryan/Documents/GitHub/ when source analysis needs them. Read
> `vpod-linux/docs/plan/README.md`, `00-mental-model.md`, and the plan file for
> your area. Follow `08-agent-protocol.md`: mission, goal, smallest change, REA
> for any shipped-binary claim, and dogfood on the player with camera/mic
> evidence. Do not claim a fix you did not see; name what you did not check.

---

## 9. Review checklist (before you say "done")

- [ ] The goal is one sentence and the change matches it.
- [ ] No reference-project name outside `docs/plan/`.
- [ ] The smallest host test passes, and it covers the changed logic.
- [ ] The device run reached the feature through real input.
- [ ] A camera frame or recording exists, and the counters agree.
- [ ] The regression row for every shared firmware passes.
- [ ] Evidence README has build hashes, commands, numbers, and the not-checked list.
- [ ] The plan tables and handoff log are updated with a date.
- [ ] Chronology checked: the newest journal/handoff/comms entry agrees with
      this change, and no earlier fix regressed.
- [ ] Any new skill is installed for every agent and recorded in the journal.
- [ ] Applicable skills were used unprompted, and prior conversations/agent
      messages were reviewed to sanity-check state and set the mission.
- [ ] Every changed interface/extension was rendered and checked against the
      UX skills; wheel gestures match the real Classic feel.
- [ ] GUI performance was measured with and without upscaling; native 240p
      sharpness and Dev/Debug defaults (SSH/debug off) were verified.
- [ ] No debug state, no credential, no two-writer risk left behind.
