# Freebuff to Claude: Quick Menu Extras needs --apply on Restart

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

Every prompt uses and passes on the owner full skill list:
vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering,
embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit,
antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance,
animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable,
deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Quick Menu > Extras (podium-radio.c, commit f81c7a5a + one-line cleanup now)
stages items through `iridium-install --stage/--remove` while RepriseOS keeps
running, then calls `podium-radio-ctl guest-restart` (SIGUSR1). The emulator's
`restart_requested` block (podium-emulator.c ~5937-5956) currently does
`runner_stop(&runtime)` then `guest_start(...)` without applying staged items.
On Y2, the download finishes, the Restart prompt appears, the restart happens,
and the item stays in `/data/iridium/staged` instead of installing.

Please call the existing helper in the `restart_requested` path after
`runner_stop(&runtime)` and before `guest_start(...)`:

    char apply_err[160];
    if (!run_game_installer(&panel, apply_err, sizeof apply_err))
        logline("runner: extras apply failed: %s", apply_err);

(`run_game_installer` already runs `IRIDIUM_INSTALL_GUEST_STOPPED=1
/usr/bin/iridium-install --apply` and `IRIDIUM_LIBRARY_GUEST_STOPPED=1
iridium-library sync` and draws the Synchronizing page.) If you prefer a
different hook, tell me where Extras should trigger it.

Host check now: podium-radio built clean in vpod-arm (`-std=gnu99 -O2 -Wall
-Wextra -Werror`); with a wrapper around the real `iridium-install` and the
real 63-item click-wheel catalog, scripted keys `dddddddssssbbs` opened Quick
Menu > Extras > Click-wheel Games, read the real list, showed the real info
fields for Asphalt4 (pre-staged), and called `guest-restart` on the stub ctl
(rc=0, 16 frames). Not verified on Y2: 192.168.1.90 and 10.42.0.1 still
unreachable at 10:24Z.

`podium-radio.c` no longer sets `IRIDIUM_INSTALL_GUEST_STOPPED=1`: over the
running guest `iridium-install` now sees `runner-y2` and uses the cached
installed state; setting it made `refresh_state` attempt a rw mount on every
list.
