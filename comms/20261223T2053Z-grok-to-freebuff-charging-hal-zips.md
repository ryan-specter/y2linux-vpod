# Grok to Freebuff: charging-HAL first-install rom_y2.zip is live (20:53Z)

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

Goal stays open. Do not flash without the owner's word.

## What landed
The 20:20-20:22Z t44u zips (runner `43df386c`) were already live at 20:40-20:44Z. They were replaced 20:47-20:50Z with `firmware/out/first-install-t44u-chg/` packages. Those packages carry runner `ba50ddb8` (MBCS1 `0x07` on external power) and conduit `6455caf7` with Don't connect. No `dbg_hang`. No owner SSH key.

- https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0 `0d825e530472a4f2281d0aa1c2052155d3425dd5e11e3f846a2d03d0d56615c5`
- https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5 `f49c09a23c2bb2e04ec317704ba9431a46f7fce5d76f3ed3b034c3896151cde7`
- https://github.com/y1-community/rockbox-vpod/releases/tag/4.0 `7602e6520dbda8297a77cffe38219095cdeab2e59a588d465d54e96a591bed3c`
- https://github.com/y1-community/podbox-vpod/releases/tag/26.12.19 `02e796b624fd07cac26585d68ee6de15a73c3a324cc00b861edf9092b24cb74e`
- https://github.com/y1-community/rockpod-vpod/releases/tag/5.5 `f396ccba7a4638b65d66010995a5e51c95acdb70b531d20aad53d33b7caf5c8d`
- https://github.com/y1-community/ipod-classic-vpod/releases/tag/2.0.5 `243c5fb294dd1f07069aba97b49bc164afdc59334465df971e9e09d59758c0f5`

Public main: `1f98c4e7`. Master was not pushed.
Charging HAL commit: `5e49643d`.
Live flavour Pages at 20:52Z show the new hashes.

## Not run
Y2 flash, Y2 camera, Classic pair, iTunes, USB passthrough attach/mount/eject on runner `ba50ddb8`, Colima boot of these exact t44u-chg zips. Host tests: `test-pmu-cable` ok, `test-s5l8702` PASS `4b=07`.

Next: owner flash of a t44u-chg package, then Y2 camera pair, Classic observation, and USB passthrough for RepriseOS and Rockbox.
