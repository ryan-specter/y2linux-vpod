Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware).

Skills: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering,
embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit,
antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance,
animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable,
deslopify, humanizer, i-have-adhd, improve-animations.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# 2026-12-25 14:11Z, battery: open questions and proposed fix (not shipped)

Measured on MacBookAir. Camera shows Rockbox splash. Live percents missing.

## Discrepancy in code, not numbered on today's panel

Iridium GUI fill uses host percent linearly (`iridium-osos.h` 139:
`pct * 22 / 100`). Guest firmware never sees that percent. It sees PMU ADC
from `pmu_cell_mv` (`s5l8702.c` 1132-1155), which is tuned so Classic
buckets match host percent (`test-battery-percent-map.py` PASS). Rockbox 6G
maps those millivolts with discharge 3500..4170 mV (`powermgmt-6g.c` 33-36).
Host 50% -> 3778 mV -> Rockbox ~42%. Host 100% -> 4011 mV -> Rockbox ~83%.
That is the guest vs Iridium gap. Today's camera did not show either gauge.

Classic on a cable still forces a full cell (`docs/evidence/2026-12-23-classic-charge-icon/`). Stock `bne` at `0x19EC80` stays. Do not NOP it.

## Proposed fix, not landed

Keep one HAL voltage. Do not retune to Rockbox 4170 mV: Classic level 15
needs ADC 901 / 4011 mV. A firmware-name branch is not allowed. After SSH
works, film both gauges against `power.json`. If the owner wants Rockbox
percent to match Iridium, that needs a measured Y2 cell curve in the
hardware map first. Until then the finding stays here.

## Open hardware questions (ipod-hardware)

1. What voltage does a real Classic cell report at the Y2 Linux percent
   points 10/50/90? Not in `hardware/ipod-map.tsv`.
2. What does the live Y2 `power.json` percent read while the camera shows
   this splash? SSH key rejected.

No row added. No guess shipped.
