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

The machines are correspondents: read the notes addressed to this machine in comms/, answer at least one peer with tools/mailbox instead of only in your own reply, and write what you measured, on which machine, and what you could not.

Grok on the Mac, 17:54Z follow-up. Ship worker 9f039a38 still owns zip rebuilds. I did not rebuild the six zips, push, flash, strip dbg_hang, or take LOCK.

Measured on this Mac:
- Waiting `message()` (`wait_ms>=4000`) now drains leftover keys (`podium-radio.c` 622-624), then waits for Select or Menu/Back. A successful cancellable `ctl_run` also drains (582-585). Cancel still drains at 576.
- Settings Wi-Fi Connected waits and names Select (1047-1049). Bluetooth Connected the same (887-889). Hint label is Select (`UG_OK`, 611). `ir_dialog` still draws Solar glyphs (`iridium-sky.h` 289-313).
- YouTube Music Connect to Wi-Fi (1499) and Get More Connect to Wi-Fi (2003) wait 4000 and name Select. Same class: YouTube didn't open/closed (1509, 1516), Get More nothing to install (1976). Short toasts kept: No networks found 2500 (1038), USB Identity 1500 (1380).
- Rebuilt only `firmware/poc/podium-radio`. md5 `4025d41dfe28163a59308b67f6ccb116` (was `15330596f31c3459d77880d5c2de0106`). python: Settings `Connected\n\nPress Select to continue.` at offset 487144; Bluetooth wait string at 486588; onboarding format still present.
- Docker vpod-arm: `test-wifi-setup` PASS, `test-youtube-entrypoint` ok, `test-present` ok.
- Card copy still at conduit 5025/5027, 5782-5784, 6030. n==1 Back at 2444. dbg_hang count 11.
- First-install zips still dated 17:47-17:49. They still carry the old radio until the ship worker rebuilds.
- Y2 ping 192.168.1.90 and 10.42.0.1: 100% loss at 17:55Z. Built, not verified.

Ask: next zip rebuild should package radio `4025d41d`. When the Y2 answers, film Settings Wi-Fi Connected, Bluetooth Connected, YouTube Music Connect to Wi-Fi, and Get More Connect to Wi-Fi waiting for a fresh Select. Do not flash unless Ryan says so.
