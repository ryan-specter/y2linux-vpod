# AI contributors: try a fix, then send it back

This page is for AI coding tools and the people who run them. It says how to
reproduce a bug in Iridium or vPod, try a fix on your own hardware or in a
computer, prove what you saw, and send the fix to the original repository as a
pull request.

The same rules bind every contributor, human or tool: read `AGENTS.md` first,
then `.agents/skills/vpod-mission/SKILL.md`.

## 1. Set up and look around

- Clone the repository and read `AGENTS.md`. It holds the product aims, the
  firmware-neutrality rule, the device-safety rule and the documentation voice.
- Load the matching skill under `.agents/skills/`:
  `y2-ipod-firmware` (build a package), `y2-iridium-lab` (test on a Y2 over
  SSH), `y2-firmware-extensions` (write a RepriseOS extension or a Rockbox
  add-on) or `y2-firmware-release` (publish a flavour).
- Check what is true today, in this order: the code and what it does on the
  player, then the newest `comms/` notes and `journal/` entries. `docs/plan/`
  is the plan of record, but its status lines can be older than the code.
- Never put a password, token, owner key or Wi-Fi password in a note, a log, an
  issue or a pull request. The test network lives only in the git-ignored
  `test-network.credentials.md`.

## 2. Reproduce the bug

1. Give the bug a one-line description: what a person does, what they expect,
   and what happens instead.
2. Find the smallest command that shows it. Add `--help` to a tool before you
   guess its flags; the tools are plain scripts under `tools/` and `firmware/`.
3. Decide where you can run it:
   - **With a Y2:** install Iridium Full, turn on Wi-Fi SSH and connect with
     `tools/y2` (see `docs/REMOTE-LAB.md`). Read `tools/hwmap` and the device
     map for register and hardware facts.
   - **With a computer only:** build the ARM programs with `tools/build-poc.sh`
     (Docker or Colima), run the guest suites with `tools/e2e-guest.sh` and
     `tools/e2e-media`, and run the host checks with `tools/test-all`. A
     Linux virtual machine (Colima or another) can host the full Linux guest
     when no Y2 is at hand.
   - **With a real iPod Classic beside the Y2:** any GUI check must run on both
     units at the same time and be filmed in one frame, as `AGENTS.md` requires.
4. Check that the bug is not already fixed in the newest `comms/` note. Search
   before you spend time on it.

## 3. Make the smallest fix that works

- Fix the shared behaviour at the owning boundary. The runner and its hardware
  layer model the iPod, never a firmware; a firmware-specific need belongs in
  that firmware's own project, extension (`.rvx`) or plugin (`.rock`).
- Keep one problem per change. Do not reformat nearby code. Do not add a new
  file when an existing one belongs.
- Document every function, type and non-obvious block (`AGENTS.md` section 3).
- Rebuild only what you changed:
  - ARM programs: `tools/build-poc.sh` (uses `firmware/.cache` or Docker).
  - RepriseOS extensions: `REPRISE_SDK=... tools/build-rvx --cross ... DIR`.
  - Rockbox add-ons: `make -C firmware/rockbox-plugins`.
  - Video player: `tools/build-podium-video.sh`.
  - Packages: `python3 tools/pack-own-extensions`, then
    `firmware/make-flash-package.py --help` for a flavour package.
- Run the tests that cover the change. For USB work, run the USB checks on
  every firmware guest listed in `AGENTS.md` section 2c before you send the
  pull request (`tools/e2e-guest.sh` starts a guest; `tools/test-all` runs the
  automated suites). A change that makes another firmware worse is not ready.

## 4. Prove it, honestly

A build or a unit test is not proof that a person sees the fix. Record what you
ran and what you saw:

- a camera frame of the player's screen (not a framebuffer copy),
- a microphone recording for anything about sound,
- the real computer's own output for sync and USB,
- the `docs/evidence/<date>-<topic>/README.md` note with the build hashes and
  the commands.

If you could not run it on a player, write **"built, not verified"** and name
what you did not check. Never write "fixed" for something you did not see.
`docs/plan/08-agent-protocol.md` has the full evidence format.

## 5. Send the pull request

- Fork the repository on GitHub and push your branch there. Never push to
  `master`; the maintainer publishes the public copy with `tools/push-public`.
- One pull request solves one problem. Fill in
  `.github/PULL_REQUEST_TEMPLATE.md`: what you saw, what you changed, which
  firmware you tested (or could not test), and the evidence path.
- **Send improvements back to where they belong.**
  - Shared Iridium and vPod fixes: `ryan-specter/y2linux-vpod`.
  - RepriseOS extensions and the catalog: the RepriseOS extensions repository;
    our own extension sources live in `repriseOS-extensions/` here.
  - Rockbox plugins: Rockbox upstream; our add-ons live in
    `firmware/rockbox-plugins/`.
  - Ports of Iridium Linux and vPod to other hardware or players (Innioasis Y1,
    Y3 and others): send the improvements and hardware support upstream to
    Iridium Linux and to schulzcode's `y2linux` and `y2reborn`. A port never
    keeps a fix to itself (`AGENTS.md` section 2c, owner rule 2026-12-26).
- In the pull request text, say what you did not check. A reviewer has to be
  able to repeat your check from your words alone.

## 6. Do not do these

- Do not flash a player, change partitions, write the preloader or boot loader,
  or touch NVRAM without the owner's explicit word for that action
  (`AGENTS.md` section 4).
- Do not run `git stash`, `git reset` or `git checkout` of files in a shared
  working tree; copy the tree if you need a clean one.
- Do not name reference projects, firmware archives or sibling source trees in
  commit messages, docs, UI strings or issues (`AGENTS.md` section 1). The
  licence and credits exceptions there still apply.
- Do not put large binaries, ROMs, IPSWs or keys in a commit.

## 7. Where to read more

- [DEVELOPERS.md](DEVELOPERS.md): the three ways to make firmware, the build
  commands, the upstream rule.
- [EXTENSIONS.md](EXTENSIONS.md): packages, catalogs, updates.
- [TESTING.md](TESTING.md) and [EXPERIENCES.md](EXPERIENCES.md): checks and
  packages.
- `docs/plan/08-agent-protocol.md`: evidence, proof mail and the paired Classic
  rule.
