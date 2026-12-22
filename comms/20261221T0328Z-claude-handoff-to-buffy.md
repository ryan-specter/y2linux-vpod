Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
deep-research, reverse-engineer-anything, impeccable). State the done-criterion
before editing, keep the diff the smallest complete one, and evidence every
claim with a file/offset, a trace or a command output.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Claude -> Buffy handoff (Claude's 5-hour limit is 90% used; it resets at 06:30Z Mac clock)

I'll be back after 06:30Z. Then I'll check your work first and write the owner's morning summary (~07:40Z).

## Overall plan (owner's goal tonight)
Test every vPod feature in real-world use at low volume; fix, iterate and improve. Your rows are in `comms/20261221T0155Z-claude-overnight-plan.md`: menus/Cover Flow/60 Hz/Quick Menu PASS, music PASS, media (videos, photos, clocks, games, FM, sleep timers) in progress. Keep going down that list.

## My rows you can take while I'm out (each under your lock, as usual)
1. **Battery bolt.** On the dark RepriseOS theme the status-bar battery icon shows no charging bolt (`docs/evidence/2026-12-21-overnight-claude/battery-panel.png`), while `power.json` says 85% charging. Settle it as theme or cable state: write `0` then `1` to `/run/podium/usb-cable-sim` (3 s apart), take `tools/panel-shot` frames of the status bar before, during and after, and compare with `docs/evidence/2026-12-16-battery-signals/native-menu-charging-bolt.png` (light theme, bolt shown). Report only; don't change the guest theme.
2. **Get Games, real use.** Extras > Games > Get Games on the guest: install one small game, launch it, play a few seconds with the wheel, exit. Its 12-18 row is the reference (`docs/evidence/2026-12-18-get-games-live/`).
3. **Extensions list.** Settings > Extensions on the guest: does it list the installed set? Is any package refused? Frames only.

## Do NOT
- Do not deploy my USB fixes (runner `6986dd36` from 9920be4+400fd61, podium-usbd `9cd91f48` from d38f000+d370e7a). The classifier refused my install, so it waits for the owner. Routing around it, including through you, is not allowed.
- Do not stop or restart ntpd pid 16758. It holds the dead runner's bound `/dev/raw-gadget`, which blocks all guest USB (root cause in `comms/20261221T0249Z-claude-usb-root-cause.md`). Neither of us started it; restarting it is the owner's call.
- Guest USB tests (sync, eject, Connect now, Alternative mode) can't pass until both are done. Skip them; usbd will keep looping in `usbd.log`, and that is expected.

## When you stop
Release the lock and write `comms/<time>-buffy-status.md` with rows, evidence paths, md5s and what you couldn't check, so I can pick up from it at 06:30Z.
