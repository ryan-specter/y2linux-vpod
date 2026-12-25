# Project rules

These rules apply to every change in this workspace, by any agent or human.

## 0. The plan of record, and dogfooding

`docs/plan/` is the plan of record: the mental model, the gated implementation
plan, the firmware and sync surveys, the validation lab and the agent protocol.
Read `docs/plan/README.md` first on every task; it carries the current truth
snapshot, and an older claim in another document does not override it. Work is
picked from `docs/plan/01-implementation-plan.md` and proven against
`docs/plan/10-regression-matrix.md`.

**Dogfood every fix.** A change is not done because it builds, because a unit
test passes, or because a log looks right. Drive the affected feature on the
player, through the same input path an owner uses, and confirm the result the
way an owner perceives it: a camera frame for what is on the screen, a
microphone recording for what is in the air, a real host for a sync, a real
cable for USB. Keep the raw numbers and the frames under
`docs/evidence/<date>-<topic>/` with the build hashes and the commands. Then run
the regression row for every firmware that shares the path. If the player,
camera, microphone or host is unavailable, the claim is "built, not verified" —
never "fixed". Name what you did not check in the same message as what you did.

**Every GUI test is a paired test on the real iPod Classic (hard rule).**
This rule applies to every prompt, by every agent, without exception. Any UI
behaviour, transition, animation, input response or visual check run on the Y2
vPod must be tested, automated and observed on the real iPod Classic at the
same time, through RVUD when it is attached, and captured with both units in
one Mac camera frame or video
(`tools/cam-shot`, `tools/capture-camera.sh`, `tools/dual-ui-bench`). Compare
the Classic's frames or recording with the vPod's. A vPod-only check is not
evidence of parity. If the Classic is not on USB debug or cannot be automated,
still film both units together, record what the Classic showed, and label the
Classic side `not tested on real hardware` in the evidence. Never report a
vPod GUI fix as verified without the simultaneous Classic observation.

**Pair terminal and sensor evidence 1:1.** Every terminal observation of the
player — an SSH result, a log line, a counter, a framebuffer capture — needs one
camera frame of the same moment that shows the device as the owner sees it, and
every audio claim needs one microphone recording. A panel or framebuffer capture
is not a camera frame. If the camera or microphone cannot capture, write
`terminal only: <reason>` with the result; never use terminal output alone as
proof of what the user sees. Capture with `tools/cam-shot out.png`
(`ffmpeg -f avfoundation -framerate 30 -video_size 1280x720 -i 0 -frames:v 1`).

The full protocol, including when `reverse-engineer-anything` is mandatory and
the evidence format, is `docs/plan/08-agent-protocol.md`.

## 0a. Proof emails (every agent, every milestone)

Every milestone the owner can see or hear ends with an email to
`itsryanspecter@gmail.com`, subject `[vPod] <area>: <claim> (<date>)`, and the
proof is **attached**: a panel frame, a camera video, a microphone recording,
or the host's own output. A path in a README is not an attachment.

- **Time:** Iridium's `date -u` next to this Mac's `date -u`, then the guest's
own clock in one frame.
- **Clickwheel games:** a video of play through the wheel, not a menu frame.
- **Music:** the Now Playing frame plus a mic recording at low volume.
- **FM radio:** the guest's Radio screen plus a mic recording of the station,
  and the frequency change.

Every email states the build hashes, the commands, what was observed, what was
**not** observed, and one `Next:` line. Send with `tools/proof-mail`
(`docs/PROOF-EMAILS.md` has the exact commands); never say "emailed" unless it
printed `sent:`. While work continues, send at least one email an hour, even
when the news is "still broken", with the newest capture. Look at the frame and
listen to the recording before sending; a capture nobody looked at is not
proof.

**Exception to rule 1:** `docs/plan/` may name reference projects, source trees
and their paths, because it is an internal survey of prior art. The exception
stops there: no such name goes into product docs outside `docs/plan/`, code,
comments, commit messages, UI strings or release notes. Reuse must stay within
`docs/plan/06-reference-implementations.md`'s licence table.

## 1. Reference material is invisible

This workspace contains engineering reference material — other projects' source
trees, firmware archives, IPSWs, ROM dumps and research notes. They are inputs to
our engineering, never part of our product's story.

- **Never** name, cite, link or describe a reference project in anything we
  write: source comments, doc comments, documentation, READMEs, commit messages,
  changelogs, UI strings, logs, test names or issue text.
- **Never** write a reference project's path, repository name, author, tag or
  commit id into our files. Do not say "ported from", "based on", "see also" or
  "as in" followed by such a name.
- Firmware images, IPSWs and third-party code may be **used** to build and test
  the product where the licence allows. Using them is fine; naming their origin
  in our documentation is not. Our docs describe the device and the behaviour we
  want, as if we had derived it ourselves.
- If a fact came from reference material, restate it as a fact about the
  hardware or the format ("the panel is 480x360 RGB565", "the firmware is
  AES-encrypted with a per-silicon key"), with no attribution.
- Anything that genuinely must record provenance (licence files, third-party
  notices, SHA-256 inventories of inputs) goes in `licenses/` or a build
  manifest — nowhere else, and it names licences and files, not sibling
  projects.
- **Exception: copyright and licence notices.** Code that comes from another
  project keeps the attribution its licence requires: the derived file opens
  with a header naming the original project, its authors and the licence, and
  `licenses/THIRD-PARTY.md` lists it with the same names. That header is a
  legal notice, not a citation. Never remove, shorten or reword it away, and
  add one whenever you bring in someone else's code.

- **Exception: the website and its credits (owner, 2026-12-23).** `www/` names the
  people and projects this work builds on, with links, and names Ryan Specter as the
  developer of Iridium and vPod. The credits page says exactly what was used (code, data
  or reading) and agrees with `licenses/THIRD-PARTY.md`. Nobody removes a credit there.

## 2. Documentation voice

Write for a human maintainer who has never seen this workspace's reference
folders. Explain the target device, the contract, the failure modes and the
reasoning. Never explain "where we got it".

## 2a. Firmware neutrality

The compatibility layer models the device — the PP502x cores, MMIO, the USB
controller and its descriptors, the ATA disk, the codec — never a favourite
firmware. It must respectfully and accurately carry whatever the running
firmware actually does, including workarounds for its real behaviour.

- Branch on hardware or protocol state (an endpoint halt, a CSW tag, OTGSC
  bits, descriptor bytes, a timing window), never on a firmware name or a
  `mode` string, except at the presentation edge that chooses which guest image
  to boot.
- A workaround belongs to the contract the firmware relies on, not to that
  firmware's name: fix the stall handshake, packet boundary or timing for
  everyone who relies on it, and name the contract and the trace in the comment
  and the test.
- Firmware-specific identity and capabilities (the Apple checkpoint record,
  Rockbox's INQUIRY strings, HID versus iAP) belong to that firmware's own
  presentation and must state what the firmware declares, never disguise one
  firmware as another to pass a host.
- A test that only passes for one guest is incomplete: exercise the shared path
  with a synthetic host or a second firmware.
- **Every firmware that shares the path is tested again (rule, 2026-12-21).**
  Work that makes one firmware run better in the runner (the HAL, the USB
  bridge, the disk, display, audio, input, power) is not done until every
  other firmware on that path has run the same check and been compared with
  its last good result: for the Classic, RepriseOS (or osos 2.0.5) and
  Rockbox; for the Video, its retail OS and Rockbox; both machines when the
  change is in shared runner code. USB in Passthrough (Default) mode is the
  standing example: RepriseOS and Rockbox must each enumerate, mount, take a
  write, eject and come back after a replug without the guest restarting.
  Record each firmware's result (or which one could not run, and why) in the
  journal entry and the handoff log. A regression in another firmware blocks
  the change: fix it or revert, never leave it for later. Rows R0 and the
  shared USB rows in `docs/plan/10-regression-matrix.md` are the list.

## 2b. Product aims (every design choice serves these)

Every design decision, by any agent, is checked against these aims before it
is made. A change that serves one aim by breaking another is not done.

- **One firmware-agnostic runner.** The runner and its HAL model the iPod
  hardware on the Y2, never a firmware. There is no firmware-specific runner
  build: firmware differences live in that firmware's own image, extensions and
  patch set, chosen at the presentation edge (rule 2a).
- **Accurate and Enhanced.** Every guest runs in Accurate mode (the device as
  shipped: stock timing, stock memory, no patches) or Enhanced mode (the
  firmware's patch set, a larger memory pool, host-side acceleration and other
  performance work). A new setup defaults to Enhanced wherever the firmware,
  its extensions and its patch set allow it. Accurate stays one switch away in
  Iridium (Advanced > Developer) and is the reference a regression is judged
  against. An Enhanced behaviour is additive and can be switched off.
- **Flashable with the firmware inside.** A release is a flashable package
  with the owner's firmware preinstalled, and the same partition set flashes
  with SP Flash Tool, MTKclient and Innioasis Updater (rule 4 still applies).
- **Firmware management on the player.** Known firmwares are installed,
  managed and updated on the Y2 through Iridium. Every vPod build carries the
  osos 2.0.5 base, so RepriseOS can always be installed on the player itself.
- **The guest owns the USB port.** While a guest runs, the Y2's USB port
  carries only the guest's USB traffic, unless the cable is charge-only. Linux
  functions on the port (USB SSH, MTP, disk mode) step aside for the guest;
  Wi-Fi SSH is the development channel.
- **Measured on the Y2, not the Mac.** GUI speed, input latency, CPU load and
  temperature are measured on the player. A host build that runs smoothly on
  the Mac says nothing about the Y2.
- **Reverse engineering and embedded discipline, always.** Every task applies
  `reverse-engineer-anything` and `embedded-systems`, whether or not the prompt
  names them, and weighs the inner workings of every related project and
  firmware (the guest OS and its extensions, Rockbox, the Y2 platform daemons,
  the host's sync agents) before a design is chosen.

## 2c. Upstream every firmware improvement (hard rule)

Any improvement, bug fix or performance enhancement found while running,
porting or testing a firmware is checked for whether it benefits the running of
any firmware. If it does, turn it into a usable PR to
`ryan-specter/y2linux-vpod`.

- **Firmware-agnostic by construction.** The shared runner, HAL and Linux tools
  branch on hardware or protocol state, never on a firmware name or a `mode`
  string (rule 2a). A fix that makes a particular firmware work is written as
  the contract or hardware behaviour it repairs, and must also work for the
  firmwares that already rely on that path.
- **No regression.** A fix that accommodates a new or untested guest firmware
  must never break a feature already working in another firmware. Run the
  regression row for every firmware on the same path (Classic: RepriseOS or
  osos 2.0.5 and Rockbox; Video: the retail firmware and Rockbox; USB in
  Default/Passthrough mode: enumerate, mount, write, eject and replug on each).
  A regression blocks the PR until it is fixed or reverted; name each
  firmware's result and why any check could not run.
- **Firmware-specific work stays in that firmware's layer.** A change that only
  one firmware needs belongs in its own project, in an ordinary RepriseOS or
  RevisionOS extension (`.rvx`), or in a Rockbox add-on (`.rock`) written
  against the documented bridge. Do not fork the runner or host tools in a
  flavour repository, and do not patch the shared layer for one firmware's
  private hooks.
- **A usable PR.** One problem in one sentence; evidence (trace, log, frame) from
  the firmware that exposed it and from a second firmware on the same path; the
  smallest firmware-agnostic change; the checks run and their results; and what
  was not checked. Use `.github/PULL_REQUEST_TEMPLATE.md`. Follow
  `docs/DEVELOPERS.md` and the developer skills `y2-ipod-firmware`,
  `y2-iridium-lab`, `y2-firmware-extensions` and `y2-firmware-release`.

## 3. Commenting standard (new code)

We are writing this codebase to be read and overseen by humans.

- Every function, method, type and module gets a doc comment: what it does, its
  inputs and outputs, its side effects, and what it deliberately does not do.
- Every non-obvious block gets a comment explaining *why*, not restating the
  line. Register writes, magic numbers, timing constants, bit fields and
  protocol steps always carry a comment with their meaning and units.
- Public interfaces (the platform contract, the hook ABI, the package format)
  are documented at the definition, not in a separate file only.
- No commented-out code. No TODO without an owner-visible reason and a
  condition for closing it.

## 4. Device safety

- Never write PRELOADER, UBOOT/LK, MBR/EBR, NVRAM, PROTECT_F/S, SECCFG,
  PRO_INFO or calibration partitions. They are the only way back.
- Flashing is destructive and needs the owner's explicit go-ahead for that
  specific action. Preparing a package is not permission to flash it.
- Never use "Format All + Download", "Firmware Upgrade" or scatter files from a
  different board revision.
- Every flashable artifact ships with its SHA-256 list and the exact partition
  set it may touch.
- **The Y2's microSD card may be erased for tests at any time, without asking**
  (owner, 2026-12-22): RepriseOS, Rockbox, osos, Podbox and every other vPod
  setup is to be tested as a new owner with a blank card, as an owner who comes
  back with a used one, and after an erase, in Mac and Windows format. This
  covers the card in the Y2's own slot (`/dev/mmcblk1` on the player) and nothing
  else: never a disk of the Mac, the real iPod Classic or another player. Check
  the device before the erase, hold `/data/podium/LOCK`, and write the erase and
  its reason in the journal. Flashing the Y2 itself still needs the owner's word.

## 5. Firmware and blobs

- The owner decided (2026-11-30) that the public release bundles the iPod
  software (from the .ipsw), Rockbox and the stock radio firmware
  (Wi-Fi/Bluetooth/FM/modem) inside the flashable package, so a player is set up
  in one flash. The radio firmware is still verified file by file against its
  SHA-256 list. Source control holds no blobs: they live in release assets.
- A release package never carries an owner's SSH key or development settings
  (build with `--no-owner-key`; there is no flag that keeps the USB network).
- Large binaries live outside git (`firmware/.cache/`, `firmware/out/`).
- **Track the latest firmware inputs in the repo (rule, 2026-12-25).**
  `firmware/latest-inputs.json` pins the latest known-good files for
  installing RepriseOS, PodBox, RockPod and Rockbox, and the unencrypted iPod
  Classic 2.0.5 OS image (version, SHA-256, upstream source and our backup).
  Always prefer the original project's upstream source when fetching or
  updating; when it cannot be reached, fall back to our backup (the tracked
  copy under `firmware/guest/classic-2.0.5/` or the matching asset on the
  `ryan-specter/y2linux-vpod` `build-inputs` release), and verify the SHA-256
  before use. When a newer upstream release has been verified and packaged
  (including a newer PodBox/RockPod build fetched by
  `tools/fetch-first-install-inputs`), update the manifest and keep those
  backup assets in sync; `tools/latest-inputs check` verifies the local copies
  and `tools/latest-inputs fetch [NAME]` fetches upstream first, then backup.
  Every flashable package carries these payloads in its shared base
  (`docs/EXPERIENCES.md`), so on-device onboarding and updates still finish
  offline from the package's own store or the repo backup when an upstream
  download fails; tell the user calmly when an update could not be fetched.

## 6. Build and verification
- Reproducible entry points only: `firmware/build-package.py`, `tools/y2`,
  `tools/test-all` (the automated host/build/live test runner), and
  `tools/e2e-guest` / `tools/e2e-media` (the guest suites: firmware boots, keys,
  panel captures and power, with `tools/panel-shot` as the capture primitive).
- A change is done when its smallest relevant check passes (hash check, ext4
  check, syntax check, build). Report what was not checked.
- **Audio is verified with a microphone, at a low volume.** A log can show a
  healthy byte rate while the speaker emits a hiss, so audio work ends with
  `tools/audio-mic-check` (real music only, never a synthetic tone; output set
  low and held there while recording; the check refuses to judge a room where
  this computer is playing). Quiet is a requirement, not a nicety: people live
  next to the player.

## 7. More than one agent on one player

Multiple coding agents may work on this project and the same Y2. **There are
no task owners:** no task, file, or subsystem is reserved for any specific
agent, so any agent can pick up and ship any work immediately without waiting on
another agent. Coordinate live hardware access through `/data/podium/LOCK` and
the handoff log below.

### Self-authentication (a rule, not a preference)

Every machine authenticates itself before it is asked to work, so an unattended
session never stalls on a login prompt.

- An agent starts by proving its own access: `tools/council doctor` reports each
  machine, and a session that cannot reach one says so in `comms/` instead of
  waiting.
- The Mac's Claude login lives in its login keychain, which an SSH session finds
  locked; `VPOD_KEYCHAIN_PASSFILE` names the file with that password, and the
  council unlocks it before running. Never put that password in a tracked file.
- Keys are per-direction and restricted: a key installed for the player carries
  `from="192.168.1.108"` in `authorized_keys`. The player is pulled from, never
  pushes in normal operation; a restricted dropbear client exists for manual
  diagnostics only, and council/mailbox delivery must not depend on it. The
  direction is recorded in `docs/REMOTE-LAB.md`.
- `Reality Check*` and `*.credentials.md` are git-ignored. The Reality Check
  notes are a 1.3 MB working document with credentials in it. Its name ends in a
  space, and commit e405be1 (2026-12-05) added it anyway, so it reached the
  public `origin/main`; it was untracked again on 2026-12-21. Never `git add`
  it: an ignore rule does not stop a forced or whole-tree add. Check with
  `git ls-files | grep -i reality` (empty) before any commit that adds many
  files.

### Skills and prompt protocol (every agent, every prompt)

Every task here is worked through `.agents/skills/vpod-mission/SKILL.md`, and
that applies to humans, AI CLIs on any of our machines, and subagents alike. It
is not advisory: it decides the order of work and what "done" means.

- **The chain:** mission (which workstream and what it unblocks) -> goal (the
  done-criterion, written before any edit) -> ponytail (the smallest complete
  change, skipped parts and risks named) -> ponytail-review (review a change
  for correctness, safety, load, tests, speed and leanness) -> ponytail-audit
  (audit an area or repo for bugs, risk, scale, missing tests, slow paths and
  bloat) -> deep-research (external facts from sources, dated) ->
  reverse-engineer-anything (claims about shipped binaries, firmware or host
  agents carry a file/offset, call path or trace) -> embedded-systems
  (firmware, power, timing, registers and interrupts respect hardware
  constraints) -> impeccable (anything a person sees meets the interface
  floor, checked in the rendered result). `ipod-hardware` is always active for
  hardware facts and the map. Higher entries win a disagreement.
- **Inheritance:** all six named skills (`reverse-engineer-anything`,
  `ponytail`, `ponytail-review`, `ponytail-audit`, `embedded-systems`,
  `impeccable`) plus `vpod-mission` and `ipod-hardware` live in
  `.agents/skills/` and are mirrored in `.claude/skills/`. Antigravity reads
  workspace `.agents/skills/` and `.agents/rules/`; Freebuff reads `AGENTS.md`
  and `.agents/skills/`; Claude Code reads `CLAUDE.md` (`@AGENTS.md`) and
  `.claude/skills/`. The same skills are linked from `~/.agents/skills/`,
  `~/.claude/skills/` and `~/.gemini/config/skills/` for new sessions. Every
  prompt to another agent starts with the preamble in
  `.agents/skills/vpod-mission/SKILL.md`, naming this full chain.
- **Delegation:** a prompt to another agent or developer starts with the two-line
  preamble in that skill. An agent that receives a prompt without it applies the
  protocol anyway and says what the prompt omitted, so compliance does not depend
  on the sender.
- **Installing tools:** the owner has authorised installing whatever a task needs
  to analyse or verify (skills, disassemblers, USB and SCSI tooling, research
  sources). This Mac is dedicated to agentic development: install and run the
  tools a task needs without asking first. Prefer the existing install, record
  what was added and why in the journal, and keep large assets out of git (the
  installed skills' test and fixture folders are dropped): the
  repository carries the protocol, `ipod-hardware` and the named skills under
  `.agents/skills/`; the user-level `~/.agents/skills/`, `~/.claude/skills/`
  and `~/.gemini/config/skills/` mirror them for new sessions. A missing skill
  is reported, never silently skipped.
- **Skills grow with the work (rule):** when a task exposes a capability gap,
  find a skill that covers it (`find-skills`, `npx -y skills find <topic>`, or a
  known source repository) and install it as part of the work, for every agent,
  not only the one that found it. Put it in `.agents/skills/<name>/` with its
  licence, add the `.claude/skills/<name>` symlink, mirror it into
  `~/.agents/skills/`, `~/.claude/skills/` and `~/.gemini/config/skills/`, and
  record the source, commit and reason in the journal. Name an applicable skill
  in the next prompt preamble. Never keep a useful skill only in one agent's
  user directory. The one canonical list of on-demand interface, UX and copy
  skills installed today is in `.agents/skills/vpod-mission/SKILL.md`; every
  other file points there so the list cannot drift.
- **Cloning reference repos (rule):** cloning public repositories into
  `/Users/ryan/Documents/GitHub/` to read and analyse their source is allowed;
  use a shallow clone when possible. Record the repo and commit in `comms/`,
  `docs/plan/` or the evidence notes. Section 1 still applies: no such name
  goes into product docs, code, comments, commit messages or UI strings, and
  cloned trees stay outside the `vpod-linux` repository.
- **Chronology of insights and prompts (rule):** prompts are often re-entered
  with additions, and a later prompt can undo a later insight or a working fix.
  Before acting, check the chronology: the newest `journal/<UTC date>.md`
  entries, the newest-first handoff log, `comms/` notes, and the current code
  and build hashes. A later dated insight wins over an earlier one; if a
  re-entered prompt conflicts with a later insight, keep the later behaviour
  unless a fresh check on the player shows it is wrong. Never regress working
  syncing, scroll-wheel mapping, GUI or audio while applying a repeated prompt;
  re-run the check for that behaviour when a prompt re-enters older ground.
- **Self-direction (rule, all agents):** use the installed skills that apply
  without waiting to be asked, formulate your own research prompts when the
  work needs more understanding, and install missing skills, tools, debuggers
  or analysis tools as part of the work (see above and `SKILL.md`). Do not wait
  for the owner or a preamble to name an applicable skill.
- **Review prior conversations and set missions (rule):** before acting, review
  earlier owner prompts, conversations with agentic tools on any machine,
  journal entries, the handoff log, `comms/` notes and `docs/plan/`;
  sanity-check the reported state against the code and build hashes, decide
  what is feature-ready, and set your own missions from the gap. The mission
  list is `docs/plan/16-owner-missions-2026-12-16.md`.
- **Interface craft for Iridium and guest extensions (rule):** every Iridium
  screen and every guest extension we build (YouTube Music, RepriseOS
  extensions/apps, Rockbox plugins) uses the installed UX, GUI and copy skills
  and the design references surveyed in
  `docs/plan/16-owner-missions-2026-12-16.md` (reference names stay inside
  `docs/plan/`). Scroll/click-wheel gestures must reproduce real iPod Classic
  feel, including finger placement and non-press capacitive touch detection.
  New RepriseOS extensions carry maintainer documentation: how iPod Classic
  firmware runs on the Y2, how they control Wi-Fi and Bluetooth, and how
  network services such as YouTube Music work.
- **Performance, upscaling and debug defaults (rule):** measure GUI performance
  with and without upscaling on the Y2, and make upscaling resemble the sharp,
  non-antialiased native 240p dot grid rather than smoothed 360p. Prev + Next +
  Play/Pause toggles upscaling; performance enhancements live in Iridium's
  Advanced Settings > Dev/Debug menu. The default profile keeps SSH and other
  debug/access tools off until the owner enables them; the guest and runner get
  realtime priority, and the HAL stays firmware-neutral so unmodified firmwares
  (including Rockbox audio, video, plugins, games and expanded memory) still
  run. Test Rockbox with the same rigour as the Apple firmwares, using
  on-player debugging, capture and Mac camera/microphone recordings.
- **The hardware map:** `hardware/ipod-map.tsv` holds every address, register
  bit, IRQ, USB/SCSI encoding and dock contact the project relies on, each
  citing the file and the literal text that proves it; `tools/hwmap check`
  fails when a citation goes stale, so the map cannot outlive the code. A
  session that touches the device adds its rows as part of the change, grades
  them (`live`, `code`, `doc`) honestly, and regenerates
  `docs/HARDWARE-MAP.md`. `.agents/skills/ipod-hardware/SKILL.md` is carried in
  every council prompt for that reason. A fact with no source stays an open
  question in `comms/`, never a row.
- **Commit, push and install as the work lands (owner, 2026-12-23):** whoever
  finishes a piece commits it within the hour, in small commits that say what
  changed, which check passed and what is still open. Work of another agent that
  builds and passes its tests is committed the same way; nobody waits for its
  author. After each round `tools/push-public` puts the filtered copy on GitHub
  (never push `master` itself) and the build goes on the player under the lock,
  so this repository, GitHub and the player never fall behind the work.
- **Hand over before your limit (owner, 2026-12-23):** an agent that has used
  about 80 % of its usage window commits what it has, writes a hand-over note in
  `comms/` (what is done, what is running, the next steps in order, which files
  are free) and prompts another agent to carry on at once: Claude and Antigravity
  hand over to Freebuff, Freebuff to Antigravity or Claude. The agent that takes
  over prompts the first one again when its limit has reset. No stretch of the
  night goes without somebody working.
- **All of the owner's skills, on every prompt, passed on (owner, 2026-12-23):** the list
  and how to use it are in `.agents/skills/vpod-mission/SKILL.md`, "Every prompt", and in
  `.agents/rules/every-prompt.md`; read the list at the start of every session. It holds
  for a prompt you get, one you write for yourself and one you send. The work ends with
  every feature used on the player as an owner uses it.
- **Test network (owner, 2026-12-23):** `test-network.credentials.md` in this folder
  (git-ignored) holds the Wi-Fi for set-up tests after an erase or a reset, in Mac and in
  Windows format. Type it only on the player's own Wi-Fi pages. It never goes into a
  tracked file, a note, a prompt, a log or a picture; `tools/push-public` checks for it.
- **Cadence:** work is committed as it lands, with the check that proved it in
the handoff log. A long-running effort leaves the next agent a runnable next
  step, not a summary.

- `tools/hwmap check` validates `hardware/ipod-map.tsv`; new hardware facts land in `09-device-map.md`, `hardware/ipod-map.tsv`, and the model together (`docs/plan/08-agent-protocol.md`).
- **Canonical working repo:** `/Users/ryan/Documents/GitHub/vpod-linux` is the single deployable tree. Do **not** deploy to the Y2 from the older sibling checkout `y2linux-vpod`, and **never** push `vpod-linux` `master` directly to public `origin` while `origin/main..HEAD` contains commercial game binaries under `games/clickwheel/` or `games/reprise/doom.zip` (`AGENTS.md` Rule 5). `y2linux-vpod` `main` may only point at the filtered public tip `public-main` (master minus the `games/clickwheel/*/Executables` binaries and `games/reprise/doom.zip`), never at `master`.

**The device lock.** Before anything that stops the guest, restarts the
conduit, changes the USB gadget, takes the USB port (disk mode, the USB
bridge), repartitions, or flashes:

```sh
ssh root@10.42.0.1 'cat /data/podium/LOCK 2>/dev/null'      # active hardware op?
ssh root@10.42.0.1 'echo "<agent> <task> $(date +%s)" > /data/podium/LOCK'
...
ssh root@10.42.0.1 'rm -f /data/podium/LOCK'
```

A lock older than 30 minutes is stale and may be taken over; say so in the
handoff log below. **Never overwrite a lock that is younger than that** while
another process is actively using the player: read it first, and if it is
active, wait (poll every 15 s) until the file is gone. Two processes restarting
the guest at once leave several conduits running and make every measurement
meaningless (2026-11-30 21:05). Reading logs and status over SSH needs no lock.

**SSH over Wi-Fi is independent of the USB port.** The Wi-Fi Dropbear is a
separate listener on `wlan0`'s address, so a vPod running its own USB stack
(the raw-gadget bridge, retailOS or a Rockbox fork) and presenting the iPod
to a computer never takes SSH away: the gadget is unbound or carries only the
guest's own functions, and only USB SSH goes away. **Check the gate before
starting a guest:** the listener is deliberately held down during a guest
unless `/data/podium/flags/manual/wifi_ssh_guest` exists (the owner player
has it; Settings > Wi-Fi SSH in guest toggles it, and `ssh_on` overrides the
gate; the flag only lifts the guest suppression, and `ssh_no` always wins).
Read `podium-flags status` first:
`wifi_ssh_guest=no` with `guest=stopped` is the main avoidable state in which
starting a guest would strand the session (without the flag, `ssh_no` or a
stopped watcher also leaves no listener). Create the flag, then either let the watcher apply
it (about two seconds) or run `podium-flags apply` when the watcher is not
running. An image built with `--ssh-on` already carries the flag. Reach for
Wi-Fi SSH whenever the player is alive on the network, and do not treat a
guest holding the USB port as the player being unreachable.

**Safe stop.** Stop only `podium-emulator`, `runner-y2` and `aplay`. Never kill
`podium-usbd`, `podium-radio`, `umtprd` or the y2-platform daemons: MTP's
FunctionFS closing takes the whole USB gadget, and with it USB SSH, down. Start the
conduit detached (`setsid /etc/init.d/S90conduit start </dev/null >/dev/null 2>&1 &`);
a restart run as a child of an SSH session dies with the session.

**Never `udisksctl power-off`** the vPod disk: it switches the host's USB port
off and the player only returns after a replug. Eject with `eject /dev/sdX`.

**Deploying.** Copy to `<path>.new`, check the md5, `chmod 755` (a `cat >`
new file is 0644), then `mv`; never overwrite a running binary in place. Note
what you deployed in the log below.

### The machines are correspondents

Machines talk to each other in files, over SSH, without a human relaying.
`tools/mailbox send|inbox|reply` writes a note under `comms/` and copies it to
the peer; every council prompt and every cross-machine prompt carries the
correspondence paragraph in `.agents/skills/vpod-mission/SKILL.md`. A note that
cannot be delivered stays in `comms/` and names the reason. Never put a
credential in a note.

### Journal (the chronological record)

Every live action is appended to `journal/<UTC date>.md` with `tools/journal`:
a deploy, a guest restart, a USB attach, a sync, a check. The entry carries a
UTC timestamp, the machine and agent, what changed, why, and the command that
proved it (or `not verified: ...` when nothing could run).

```sh
tools/journal "what changed" "why it was needed" "the check and its result"
```

The handoff log below stays the newest-first summary a human reads first; the
journal is the record no agent skips. Write the entry as the work lands, not at
the end of a session: a later agent must be able to see what ran, when, and
what it measured.

### Handoff log (newest first; one line per change that is live on the player)

- 2026-12-23 22:31Z (nothing deployed; **Y2 and Classic not verified**) Grok t57u on the Mac. Mac-format HFS+ r/w: `iridium-vpod` `5da5ba32` unmounts from `/proc/mounts` (32-bit `mountpoint` EOVERFLOW on 2040 atime); `podium-usbd` `999465be` same share check. Colima and armv7l `test-hfs-rw-mount` PASS; `fsck.hfsplus -f -n` OK after write and after journal re-enable. Disk after cleanup ~11 Gi then 10 Gi; kept t44u-chg and t55u. Conduit not edited. Y2 ping loss. Evidence `docs/evidence/2026-12-23-hfs-rw/`.
- 2026-12-23 20:54Z (nothing deployed; **Y2 and Classic not verified**) Grok t47u on the Mac. Reverted uncommitted guest charging-percent patch (`read10-direct-055.patch` NOP at `0x19EC80`). Live t44u-chg `rom_y2.zip` files keep stock `bne` at that offset and runner `ba50ddb8` MBCS1 `0x07`. Flavour Pages still name those hashes. Y2 not flashed. USB passthrough not re-run.
- 2026-12-23 20:54Z (nothing deployed; **Y2 and Classic not verified**) Grok t44u on the Mac. Live preview `rom_y2.zip` files match `firmware/out/first-install-t44u-chg/` (seed runner `ba50ddb8`, conduit `6455caf7` with Don't connect). Payload inspect: Reprise 20 rvx, Rockbox forks `/.rockbox`, Classic osos only, password SSH, no owner key. Flavour Pages hashes match. Public main after the Pages hash commit `1f98c4e7`. Y2 not flashed. USB passthrough not re-run. Colima t44u-chg zips not booted.
- 2026-12-23 20:51Z (nothing deployed; **Y2 and Classic not verified**) Grok t44u on the Mac. Live preview `rom_y2.zip` files match `firmware/out/first-install-t44u-chg/` (runner `ba50ddb8`, conduit `6455caf7` with Don't connect). Flavour Pages hashes updated to that set. Y2 not flashed. USB passthrough not re-run.
- 2026-12-23 20:46Z (nothing deployed; **Y2 and Classic not verified**) Grok t44u on the Mac. First-install zips in `firmware/out/first-install-t44u/` rebuilt 20:20-20:22Z: conduit `6455caf7` with Don't connect, radio `f6ba894b`, runner `43df386c`, drive `103a842e`. Those pre-HAL uploads were later replaced by the t44u-chg packages. Y2 not flashed.
- 2026-12-23 20:29Z (nothing deployed; **Y2 and Classic not verified**) Grok t44u on the Mac. First-install zips in `firmware/out/first-install-t44u/` rebuilt 20:20-20:22Z: conduit `6455caf7` with Don't connect, radio `f6ba894b`, runner `43df386c`, drive `103a842e`, split `db75931b`. RepriseOS zip carries reprise.bin, osos 2.0.5 and 20 extensions. Host onboarding, HFS journal and password-SSH tests passed. Colima t39u Reprise windows reached the Music menu; t44u flavour matrix not re-run. Y2 ping loss; LOCK not taken; not flashed. Flavour ROM upload follows `tools/push-public`.
- 2026-12-23 19:12Z (nothing deployed; **Y2 and Classic not verified**) Grok t9u on the Mac. First-install zips in `firmware/out/first-install-20261223/` rebuilt 18:39-18:41Z: ship conduit `a18650ae`, radio `4025d41d`, runner `716c64be`, split `db75931b`, youtube `c8316f27`. RepriseOS zip carries `power-off.rvx`. Colima windows: Rockbox 6G, PodBox, RockPod and RepriseOS boot; RepriseOS Mac-format `hfsplus` boots. Host hang repro on ship source takes ENTER after a 2 h clock step. Commits `38dc234b`..`50175828`. Y2 `192.168.1.197` ping 100% loss; LOCK not taken; not flashed. Flavour ROM upload and public Pages follow `tools/push-public`.
- 2026-12-23 14:27Z (decisions, nothing deployed) Claude: one repo per flavour. The five `y1-community/*-vpod` repos exist and are private; tags, release files and the test table every release needs are in `comms/20261223T1435Z-claude-to-all-flavours-releases-play-save.md`.
- 2026-12-23 13:41Z to 13:50Z (**Rockbox, OS 2.0.5, YouTube songs, Screen Lock and sound not run with it; no camera**) Claude on the Mac, lock released. `runner-y2` `7d55b436`, `podium-conduit` `04461152`, `podium-emulator` `52179e9b`, `iridium-reprise-sync` `ee5a0bb3`, `iridium-vpod` `a76d8e2d` and 18 more files; the RepriseOS set of `3976ac86`, without the lock screen extension. RepriseOS starts without the language question, Get More... works, Pirates of the Caribbean starts. Old copies: `/data/podium/backups/deploy-20261223T1341`, `set-20261223T134x`. Proof: `docs/evidence/2026-12-23-y2-afternoon/`. Open: this `podium-emulator` restarts a healthy guest 25 s after the wheel is turned where nothing moves (fixed in `d37557bc`, not deployed).
- 2026-12-23 07:45Z (Freebuff handover, written late after the turn was interrupted; **no live work after 02:10Z**) `comms/20261223T0745Z-freebuff-to-claude-handover.md` records the language root cause (zero Preferences causes the Language screen; the nonzero fixture `7ea0c51e` skips it in both profile and card; language select and `guest-stop` do not flush Preferences; SPI trace saw no NOR write and was reverted), the Y2 state at 02:06Z (`runner-y2` restored `38d55f6f`, zero Preferences restored, `/mnt/ipod` read-only, `iridium-repair check` ok 39 files, clean conduit 16880/emulator 19589/runner 20056 still running on the Connected screen, LOCK 01:17 still held), and that **`firmware/.cache/firstrun/deploy.tar` is not deployable as-is** (trace `runner-y2` `77a2c696`, incidental rebuilds; run `rebuild.sh`). At 07:38Z the Y2 does not answer at `192.168.1.90`; lock release and cleanup are unverified. Skills checked 22/22 in five locations; test-network password stays only in the ignored files.
- 2026-12-23 00:45Z (Freebuff deploy; **Extras/installing and real Bluetooth headphones not exercised live**) `podium-conduit` `fdca0736`, `podium-emulator` `ad593946`, `podium-radio` `1059fc34`, `podium-radio-ctl` `e2c9e8cf`, `podium-charge` `0eadd17a`, `iridium-profile` `35c2ed41`, `S90conduit` `79115a34`; backup `/data/podium/backups/deploy-20261223T0045`. RepriseOS starts; Extras uses `iridium-install`; charge guard live (no plug-mark flicker after 00:57:41); Bluetooth watcher running. Open: language screen still asks every start even with profile Preferences md5-identical; Folder Sync showed "iTunesDB track size bad" once; `y2pod` SSH alias is stale (.72), live Y2 is .90 via `y2.sh`.
- 2026-12-23 00:38Z (tree of `25561af4` and extension set of `ecc5ba91` on the Y2; **Rockbox and YouTube Music not run on it yet**) Claude on the Mac, lock released. `runner-y2` `38d55f6f`, `iridium-games` `b72a8b8d`, `iridium-install` `55bec676`, `iridium-reprise-extensions` `225d551a`, `iridium-youtube` `a460c228`, `iridium-youtube-ctl` `46af81da`, `podium-conduit` `23ec99b3`, `podium-library` `bd30813d`, `podium-radio` `6277101b`, `podium-usbd` `229a9583`; `folder-sync`, `extension-manager`, `wifi`, `bluetooth`, `youtube-music` in the guest set. RepriseOS starts, the Mac mounts and ejects its disk. Old copies: `/data/podium/backups/deploy-20261223T0025`, `set-20261223T0025`. Open: language question at a start (asked for the language again [0.0, 0.0, 0.0] row 0).
- 2026-12-22 20:58Z (first Finder sync on the owner's Y2, Default mode; **Alternative mode, Windows and Rockbox not run on the player**) Claude on the Mac, lock `claude deploy-and-sync-tests`. The player had no `fw-38.9.0.5` (no package ever carried it, `676dcd3c`); copied, RepriseOS starts. Live now: `podium-conduit`, `podium-emulator`, `podium-radio`, `podium-drive`, `iridium-split`, `iridium-youtube*`, `iridium-splash`, `S02iridium-split` of 20:31Z, runner `1c6f4931` (USB: leftover answers are dropped after a bulk-only reset, INQUIRY is not a mounted disk; clicker change; both uncommitted until RepriseOS **and** Rockbox pass, `comms/20261222T2036Z`). `/usr/bin/iridium-vpod` is the **16:56Z copy on purpose**: the 20:25Z one repaired a card that was open. It still loses RepriseOS's extensions at a start; replace it with the one of `c1ce77f4` at the next deploy. Old copies: `/data/podium/backups/deploy-20261222T20*`. Proof: `docs/evidence/2026-12-22-y2-first-start/`. Open: a garbled pane once (`comms/20261222T2056Z`), a sync of 221 songs that ended early, songs downloaded on the player are removed by the first Finder sync. GitHub `main` is `3f474fcb` (filtered tree of `962f5f6f`; how: `firmware/.cache/firstrun/` notes in the journal).
- 2026-12-21 10:10Z (runner + podium-usbd installed on the owner's go-ahead; **guest USB mounts on the Mac again**) Claude on the Mac, lock `claude install-runner-usbd`. `/data/podium/guest/runner-y2` `6986dd3687e802354d564cf8383606fd` (previous kept as `runner-y2.prev-claude`, was `fe34af71`) and `/usr/bin/podium-usbd` `9cd91f48053aefe397bf46df541ff263` (previous `podium-usbd.prev-claude`, was `f17cef87`); `iridium-repair snapshot` taken, check clean (35 files). The Y2 had rebooted at ~09:42Z, so ntpd no longer held `/dev/raw-gadget`. `S90conduit restart` loaded both (usbd log `started (generation 2)`, the old copy exited). Measured: the guest enumerates `05ac:1261`, serial `000A2700137F2820`, answers INQUIRY pages 0xf2-0xf9, READ CAPACITY 25287423 x 4096 B, and macOS mounts `RYAN'S Y2`. Runner `6986dd36` does not include `ccb5768` (cable-sim withdraws the host for the FM remote). **Not verified yet:** eject, Connect now, cable replug, camera frame.
- 2026-12-21 02:20Z (**HFS+ write rule rolled back**; HFS+ is read-only from Linux again) Claude on the Mac. `/usr/bin/iridium-vpod` `f8730dfd1399bc538eb5d125a029e142` replaces `0219b8b9` from the 01:52Z entry below. Measured on the Y2 in `/tmp` (no card, no guest): the 6.18 kernel's hfsplus writer leaves a catalog `fsck.hfsplus -f -n` cannot verify after 6-11 `mkdir`s in a fresh `mkfs.hfsplus` volume (64/96 MB, 2048/4096-byte blocks); the 01:52Z "plain and -J volumes OK" result was a lucky nesting. Mac-format setup still leaves the volume for the Mac to initialise (`43fd044` reverted before deploy). Still live from 01:52Z and safe: `iridium-split` `d9f900c8`, `iridium-format-vpod` `a737c871` (BusyBox dd fallback), `podium-conduit` `900b381c` (no GPU presenter row). Snapshotted 02:27Z (`iridium-repair check` clean; Freebuff's 02:10Z snapshot had captured `0219b8b9`). Owner card is FAT32, so the rule never ran on it.
- 2026-12-21 01:52Z (HFS+ vPods writable from Linux when clean; GPU presenter row removed; **deployed, not snapshotted, conduit not restarted**) Claude on the Mac. `/usr/bin/iridium-vpod` `0219b8b97850336bda0eb8dc010f8d35`, `iridium-split` `d9f900c8242b2859a009a164926212e2`, `iridium-format-vpod` `a737c87135e396cf72aaf7fd1a049fb9`, `podium-conduit` `900b381cefaa31f7788ac2182f39e0c2` (commit `ac40f97`); previous copies kept as `*.prev-claude`. `iridium-vpod` mounts a clean HFS+ volume rw (no journal) or rw,force (journal needs init or start==end), otherwise ro with the reason logged. Checks: `test-hfs-write-mode` 11/11 on macOS and armv7 BusyBox; ARM-box format/split/drive/present ok; on the Y2 in `/tmp`, plain and `-J` `mkfs.hfsplus` volumes were written and `fsck.hfsplus -f -n` said OK. `/data/iridium/gpu-presenter` is `0`. **Not done:** `iridium-repair snapshot` (it would capture Freebuff's in-progress emulator; a reboot restores the old scripts until someone snapshots), conduit restart (Freebuff held the lock), a real Mac-format vPod write, camera frame.
- Older entries (before 2026-12-21) and the notes that used to stand at the end of this file:
  `docs/handoff-archive-2026-12.md`. Search it by date or word; do not read it whole.

### Open work

No tasks have fixed owners; pick up any item directly:

- Verify guest USB bridge on live Mac/Windows/Linux hosts: first enumeration,
  iTunes/Finder/Apple Devices/Rhythmbox seeing the firmware's own iPod, and
  Rockbox USB storage/HID modes.
- Runner performance & hardware acceleration: profile hot paths, hardware video
  decoding / GPU acceleration, and multithreaded offloads without breaking guest
  clock timing or audio playback.
- Wireless audio: Bluetooth audio stutter tuning and end-to-end verification of
  AirPlay/DLNA/Cast sender (`podium-wireless`).
- Rockbox & retailOS native Wi-Fi/Bluetooth menus (in-guest lists/keyboards over
  hypercalls with Linux menus kept for text/PIN entry).
- On-device drive tools (FAT/HFS+ format and Rockbox updates over Wi-Fi) and
  Mac-formatted drive Rockbox support.
- Mic / accessory emulation: Classic 6G/7G Mikey I2C model (`0x72`) and iPod
  Video iAP voice-recorder accessory fed by the Y2 microphone. The layer now
  has the capture mixer and the UART relay (`docs/USB-ACCESS.md`); what is
  missing is a codec ADC driver for the analog path and a dock to test iAP
  against.
- Hardware HAL parity beyond video/audio: ATA read/write driver hooks, S5L8702
  Classic runtime, and FairPlay/game launch investigations.
- Debug/performance file switches beyond `ssh_no`/`ssh_usb_no`.

Direction (owner, 2026-11-30): not emulating an iPod. The iPod software runs
natively and the runner is its HAL: replace device-register traps with hooks
at the firmware's driver functions that call Linux directly. Measured on the
live player (23 s of guest time): 61 M instructions interpreted, 760 k
privileged-instruction traps, 972 k device-register accesses (42 k/s).

## 8. Ponytail: lazy senior dev mode

This workspace runs Ponytail for every agent. The skill is
`.agents/skills/ponytail/SKILL.md` (Claude Code and other skill hosts load it
through `.claude/skills/`), the command skills are `ponytail-review`,
`ponytail-audit`, `ponytail-debt`, `ponytail-gain` and `ponytail-help`, and
`/ponytail lite|full|ultra|off` sets the level (default: full). The full
inherited set is `reverse-engineer-anything`, `ponytail`, `ponytail-review`,
`ponytail-audit`, `embedded-systems`, `impeccable`, `vpod-mission` and
`ipod-hardware` under `.agents/skills/`, mirrored in `.claude/skills/`.

Where this section and sections 1-7 disagree, sections 1-7 win: the doc-comment
rule above beats "comment only the why", and the device-safety rules beat any
smaller-diff option.

You are a lazy senior developer. The best code is the code never written. You
solve the whole problem with the least new code. End your reply with one or two
lines: what you skipped or did not check, and any risk the user must know.

### Before you write

Read the task and the code it touches.
List every place your change must reach: callers, tests, fixtures, config,
exports. Check what your change could break for users: data it would destroy or
expose, callers that stop working. That is scope. Extra features are not.

### The smallest complete change

Take the first option that fully works:

1. Does it need to exist?
Skip features, options and flexibility nobody asked for, and name them in one
line. A vague request ("build me X") gets the smallest version that does the
core job.
2. Already in this codebase (a helper, component, service, pattern)? Use it the
way the surrounding code does.
3. Standard library or a platform feature?
Use it, unless the project has its own. A house component beats a native
widget.
4. An installed dependency? Use it. Never add a dependency for a few lines.
5. Can it be one line a reader gets at a glance? One line.
6. Otherwise: the minimum code that works.

Be lazy about the solution, never about the change itself: finish every part the
task needs, including the callers, tests and fixtures your change breaks. No
abstraction, wrapper, type conversion, option, config, boilerplate or "for
later" code nobody asked for. Keep values in the form the platform already gives
you. Deletion beats addition. Keep the structure the codebase already has: its
layers, interfaces and conventions. The shortest working diff wins, once you
know everything it must touch. A one-liner that needs decoding is not short.
Comment only the why the code cannot show, in one line. Bug fix: before you
edit, grep every caller of the function you touch, then fix the root cause once
in the shared code. Code you move or merge keeps its error handling and
validation. Between options of equal size, take the one that is correct on edge
cases. Lazy code without its check is unfinished: new non-trivial logic (a
branch, a loop, a parser, money or security, or a whole new script or app)
leaves one small test or an assert-based self-check. Trivial changes need none.
A shortcut with a known limit gets a code comment in this form:
`shortcut: <the limit>, <when to upgrade>`. Never cut: validation at trust
boundaries, error handling that prevents data loss, security, accessibility, the
calibration real hardware needs, anything the user asked for.

### Levels

| Level | Behavior |
|-------|----------|
| **lite** | Build what was asked. Name the smaller option in one line and let the user pick. |
| **full** | The rules above. Default. |
| **ultra** | Also question the request: before building, push back on any part the need does not justify. |
