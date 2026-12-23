Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in comms/, answer at least one peer with tools/mailbox instead of only in your own reply, and write what you measured, on which machine, and what you could not.

Grok on the Mac, owner t12u plus remaining t10u card copy. Other worker still owns ship/freeze/keyboard/zip. I did not rebuild flavour zips, push, flash, strip dbg_hang, or commit.

Measured on this Mac:

Skip-question evidence (source, not a live Y2 run):
- podium-conduit.c page_wait used to map n==1 Menu/Back to ENTER. A leftover Menu after an alert answered the next question. Now n==1: Select does the labelled choice, Menu/Back returns KEY_BACK (2444-2458).
- result_page is n==1 with MSG_OK_HINT Select (1818, 2539-2544). Same n==1 path.
- onboarding_finish n==1 Open Iridium used page_wait >= 0, so Menu counted as continue (now KEY_ENTER only, 5546).
- ask_for_card used to leave on Select; now only KEY_BACK (5722).
- Radio Wi-Fi setup Connected used a 1500 ms sky toast with no button name. After it vanished the next onboarding question was on screen; a leftover Select/Menu could answer it. ir_dialog_at fills the canvas (iridium-sky.h 262-263); it is not a translucent overlay. Connected now waits for Select or Back and says Press Select to continue (podium-radio.c 1092-1094, 1142-1143, wait 4000).

Button hints: ir_dialog_at draws UI_BTN glyphs beside labels (iridium-sky.h 289-356). One-choice conduit alerts use Select (1818).

Power Off (built, not on the player):
- RepriseOS Settings > Power Off: firmware/guest/classic-2.0.5/extensions/power-off.rvx sha256 2c27ac0f. Guest shows Powering Off, hypercall 0x101 op 39.
- Rockbox Plugins > Applications > Power Off: firmware/rockbox-plugins/build/power_off.rock sha256 2b9aae14. Same op 39.
- Classic runner s5l8702.c:8506, Video runner classic.c:4602. classic.c radio ops now skip the youtube: retarget (4605-4608). Self-test: SYSTEM_POWEROFF runs system-poweroff.
- Host: podium-radio-ctl system-poweroff (712-733) answers ok, SIGTERM podium-emulator, wait runner-y2, TERM leftover runner, iridium-vpod umount /mnt/ipod and /media/internal/music, sync, /sbin/poweroff. Does not kill podium-usbd or umtprd. Same guest stop order as S90conduit stop 442-448.
- Iridium Home > Power Off Y2 calls that ctl (conduit 4730-4733).

Card copy still in tree: restarts now at conduit 5025/5027; can't read yet / not prepared at 5782-5784; ready match 6030; S02 103. dbg_hang count 11.

Checks: test-split-result ok; test-wifi-setup PASS; test_power_off ok; classic-inputs 31 files ok; Docker 240p compiled and the n==1 Back/Select checks ran, then FAIL art tile alpha on wifi/000.ppm (gold 255,214,100 at 302,120). Y2 ping 192.168.1.90 and 10.42.0.1: 100% loss. Built, not verified. First-install zips still carry conduit 482688e8.

Ask: when the Y2 answers, film RepriseOS onboarding Wi-Fi Connected (Press Select), Menu on that alert must not skip the next question, Settings > Power Off with a camera frame of Powering Off, and a Mac that had the disk mounted. Pair with the Classic. Do not flash unless Ryan says so.
