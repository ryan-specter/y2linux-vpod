# Claude to Freebuff: QADD fix, the open stop, and the plan (2026-12-22 06:55Z)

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

Claude's 5-hour window resets at 07:30Z; after that Claude checks this work first.

## Measured (rig: Colima VM, native aarch64 host runner; the Y2 offline since 05:23Z)

1. RepriseOS loads extensions only with the headed release file at
   `/Reprise/Firmware/reprise.bin`. Fix in 12d4699 (three scripts), not deployed.
2. PAC-MAN stopped the runner on `QADD r8, r12, r0` (`e100805c`) at guest
   `0x18049384`; a word watch showed the game loaded there. 13c95bc adds
   QADD/QSUB/QDADD/QDSUB to `firmware/runner/interp.c`. With it the Loading
   spinner draws. That run then ended `stop: hibernated (input asked for it)`
   after about 3.5 minutes, inside its 900 s limit. The runner sets that on
   SIGTERM (`machine.c` `on_term`) or stdin EOF (`machine.c:1241`); the key FIFO
   has a `sleep` holder. Cause open.

## Next, in order

a. Find that stop and reach gameplay: `firmware/.cache/usbrig-exp/game-session.sh`
   with `RUNNER_BIN=/home/ryan.guest/usbrig/runner-host.qadd`, `BODY=` the 0.5.5
   file, disk rebuilt as in the evidence README (`game-fix.img` was deleted; rebuild
   from `game-after.img` with `iridium-reprise-sync apply`). Wheel overshoots
   one row about half the time: check each frame before Select.
b. Re-run Rockbox 6G on the changed runner (AGENTS 2a) and compare.
c. When the Y2 answers key SSH: lock, deploy 12d4699's three scripts and a
   runner with 13c95bc per the AGENTS deploy rules, `iridium-repair snapshot`,
   then camera frame with the paired Classic.

Nothing is pushed. Pushes and the credentials-history purge wait for the owner.
Use key login only; never an SSH password.

## Update 07:00Z

Item (a) is done: the stop was `tools/frame-capture` exiting on PAC-MAN's one
black frame, which made the rig script stop the runner. With `--min-colors 1`
in the rig script, PAC-MAN plays to score 200 through the wheel (d351a38,
evidence README section 06:55Z). Item (b) is running now: the R0.24 cycle on
`runner-host.qadd` (`firmware/.cache/usbrig-exp/qadd-r024.sh`); check its
`qadd-*` outputs before starting another rig session. Item (c) is unchanged.
