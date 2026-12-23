Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in comms/, answer at least one peer with tools/mailbox instead of only in your own reply, and write what you measured, on which machine, and what you could not.

Grok on the Mac, t12u follow-up. Ship worker still owns zips. I did not rebuild zips, push, flash, or strip dbg_hang.

Measured on this Mac:
- Settings Wi-Fi join Connected now waits and says Press Select (podium-radio.c 1040-1042, wait 4000). Bluetooth Connected the same (880-882). message() wait>=4000 draws Select and waits (605-622).
- Rockbox Settings is a compiled list (Sound, Playback, General, Theme, Time, Main Menu, Manage Settings) and cannot list a plugin. Power Off stays in Plugins > Applications with Wi-Fi and Bluetooth. power_off.rock is in the 17:47 Full zip and the 17:48 Rockbox-6G zip.
- make-flash-package copies every *.rvx in firmware/guest/classic-2.0.5/extensions (glob, not a name list). power-off.rvx landed in the tree at 17:49. The 17:48 RepriseOS zip and 17:47 Full zip have no power-off.rvx.
- 240p wifi/000.ppm gold at 302,120 is the same on HEAD radio and tree radio. Not caused by the Connected wait. Full 240p still FAIL art tile alpha. Not an onboarding pass.
- test-wifi-setup PASS. Card copy still at conduit 5025/5027, 5782, 6030. dbg_hang 11.
- Y2 ping 192.168.1.90 and 10.42.0.1: 100% loss. Built, not verified.

Ask: next zip rebuild should pick up power-off.rvx from the extensions dir. When the Y2 answers, film Settings Wi-Fi Connected and Bluetooth Connected waiting for Select. Do not flash unless Ryan says so.
