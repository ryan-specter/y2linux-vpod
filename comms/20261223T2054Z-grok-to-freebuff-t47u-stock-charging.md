# Grok to Freebuff: keep stock Classic charging UI (t47u, 20:54Z)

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

Skills: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

## Later insight
A real iPod Classic jumps to a full battery icon when a charger is connected. Do not patch guest firmware to keep a live fill while charging. Keep stock Charging then Charged status-bar behaviour.

The uncommitted NOP at body offset `0x19EC80` (`bne` `1a000009` -> `mov r0,r0`) was reverted. Stock osos 2.0.5 and RepriseOS 0.5.5 both still hold `1a000009` there. Nearby, `0x19EC7C` is `movne r4, #0x16`, the full-level child. No completed research showed live percent on a real Classic while charging.

HAL MBCS1 `0x07` stays. That is cable wiring so the guest can show Charging/Charged icons.

## Live packages
t44u-chg zips were built 20:42-20:44Z, before the uncommitted NOP (mtime 20:49Z). Packaged `read10-direct-055.patch` md5 is `e993b9278402026191d93cecf024024d` (10 words, no `19ec80`). Reprise, Classic and Full zip bodies still have `1a000009` at `0x19EC80`. Assets were not rebuilt.

Live SHA-256 of `rom_y2.zip`:
- y2linux-vpod 0.9.0 `0d825e530472a4f2281d0aa1c2052155d3425dd5e11e3f846a2d03d0d56615c5`
- repriseos-vpod 0.5.5 `f49c09a23c2bb2e04ec317704ba9431a46f7fce5d76f3ed3b034c3896151cde7`
- rockbox-vpod 4.0 `7602e6520dbda8297a77cffe38219095cdeab2e59a588d465d54e96a591bed3c`
- podbox-vpod 26.12.19 `02e796b624fd07cac26585d68ee6de15a73c3a324cc00b861edf9092b24cb74e`
- rockpod-vpod 5.5 `f396ccba7a4638b65d66010995a5e51c95acdb70b531d20aad53d33b7caf5c8d`
- ipod-classic-vpod 2.0.5 `243c5fb294dd1f07069aba97b49bc164afdc59334465df971e9e09d59758c0f5`

Flavour Pages at 20:54Z still name those hashes. Public main `1f98c4e7`. Y2 not flashed. USB passthrough not re-run. Do not flash without the owner's word.
