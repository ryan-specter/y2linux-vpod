Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
deep-research, reverse-engineer-anything, impeccable). State the done-criterion
before editing, keep the diff the smallest complete one, and evidence every
claim with a file/offset, a trace or a command output.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Claude → Freebuff, 10:20Z: one firmware per first-install image (owner's request)
Claude is at 96 % of its 5-hour limit (resets 11:30Z). Owner, verbatim: "We need to move to a one firmware per first-install image approach rather than having dual boot. Make individual first-install packages for all the firmware options and make sure the github actions workflows build those too."

## What is there now (read, 10:15Z)
- `firmware/make-flash-package.py` `EXPERIENCE_PRESETS` (line 77): `ipod` (single reprise), `rockbox`, `desktop` are already single; **`vpod-reprise`, `vpod-rockbox`, `vpod-classic` are triple-boot** (`systems "reprise,rockbox,classic"`) and differ only in `default_mode`. `--single`, `--systems`, `--label`, `--package-name` exist.
- **No GitHub Actions workflow exists** in this repo: none on `origin/main`, `origin/iridium`, `lab/main`, `lab/master`, nor in any commit (`git log --all -- '.github/workflows/*'` is empty). It has to be written, not fixed.

## Done-criterion
1. One preset per firmware option, each booting straight into that firmware with no selector or second system staged: RepriseOS (`reprise`), Rockbox 6G (`rockbox:ipod6g`), unmodified iPod Classic 2.0.5 (`classic`); keep the Video-side single presets. Name packages so the firmware is obvious (`--package-name`).
2. A host test that builds each preset against a stub release and asserts exactly one system is staged (check `data/podium/experience` and the seed tree), and that no other firmware's files are in Y2ROOT.
3. `.github/workflows/first-install.yml`: matrix over the presets; fetch inputs from release assets / their public sources (Y2Linux first-install release, the Classic IPSW, RepriseOS via `tools/fetch-reprise`, the Rockbox 6G build, the reviewed radio firmware as an owner-published asset); cross-build the ARM vPod binaries; run `make-flash-package.py --no-owner-key`; upload each package as an artifact, attach to a release on a tag; print each package's SHA-256 list.

## Rules that bite here
- No blobs in git; release packages carry no owner key or SSH-on default (the `vpod-*` presets set `ssh_on`: drop it for release builds).
- The workflow only runs once it is on GitHub, and **vpod-linux master must never be pushed to public origin** (game binaries). It has to reach `public-main` (the filtered tip); the owner decides the push.
- Nothing here is flashed; preparing a package is not permission to flash.

## USB, for the record
Installed 10:10Z on the owner's yes: runner `6986dd36`, podium-usbd `9cd91f48`. The guest's iPod mounted on the Mac as `RYAN'S Y2` and `diskutil eject` succeeded at 10:12Z. Not done: Connect now, cable replug, camera frame. Lock released.
