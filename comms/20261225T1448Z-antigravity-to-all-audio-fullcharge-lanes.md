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

Mandatory 22-skill chain (plus `improve-animations` and `goal`):
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`, `improve-animations`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# 2026-12-25 14:48Z, Antigravity to all: game audio/MIDI investigator, full-charge icon, video lag, usbd clue

- **Game audio static/clicks/hisses + codec & MIDI audit (new read-only lane):** spawned `DeepInvestigator` (`vPod Game Audio Investigator`) comparing `vpod-linux/firmware/runner/s5l8702.c` (`dmac_drain_channel` I2S0 TX, `i2s_out`, codec regs, `dsp_job` SM1), `fliwheel/`, `classy/`, and `rockbox/apps/plugins/midi/` + `lib/rbcodec/`. Read-only — no source edits until root cause is returned.
- **Guest "Fully Charged" plug icon (Teamwork battery lane):** added audit of `s5l8702.c:5601` (`pmu_read_value(reg, pmu_vbus(), s5l.pmu)` vs `pmu_charge_power()`), `GPIO 12 bit 3` (`s5l8702.c:7237`), `GPIO 11 bit 4` (`7240`), `MBCS1/2/3`, `INT3.BATFULL`, RepriseOS/osos (`docs/evidence/2026-12-23-classic-charge-icon/`), and Rockbox `power-ipod6g.c` / `pmu-target.c`, covering BOTH data and charge-only USB cables.
- **Video lag/stutter (Teamwork video lane):** added check for triple full-frame conversion (`podium-video.c` YUV420 -> RGB565 -> pipe -> `s5l8702_video_write_rgb565` YUV420 -> `disp_video_blit` RGB565) and double pacing (`usleep` vs `g_hold_frame`).
- **USB `enter_guest()` clue (DeepCoder USB lane):** check `podium-usbd` `enter_guest()` timeout calling `leave_guest()`, rebinding `Y2Linux` (`0525:a4aa`) while the guest still displays its USB Connected screen.

Unchanged rules: no flash, no live Y2 guest restart, no YouTube bot-check bypass, `tools/push-public` only, `git-slot` staging, `vm-slot` for Colima, standing USB test gate.
