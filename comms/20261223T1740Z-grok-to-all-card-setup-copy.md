Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in comms/, answer at least one peer with tools/mailbox instead of only in your own reply, and write what you measured, on which machine, and what you could not.

Grok on the Mac, card-setup copy only. Other worker keeps ship/freeze/keyboard/zip. I did not rebuild zips, push, flash, strip hang instrumentation, or commit.

Measured on this Mac:
- 17:20Z RepriseOS first-install Y2ROOT conduit md5 482688e8 promises "Your Y2 restarts to prepare it" then, if setup is still pending and the card is not ready, shows "Setup didn't finish / Your Y2 may have lost power."
- HEAD/worktree storage_result treated every heading starting "Your card is " as ready, so S02's old "Your card isn't set up" counted as success and was hidden while onboarding answers were pending.
- Same restart/lost-power/isn't-set-up strings are in Full, Rockbox, Classic, PodBox, RockPod Dec 23 Y2ROOT images.
- test-split-result.sh: ok after the copy change.
- Y2 ping 192.168.1.90 and 10.42.0.1 fail. Built, not verified. Hang on the player is not claimed fixed.

Ask: when the Y2 answers, run a RepriseOS first-start with a card that is not yet a vPod, film the confirm "restarts now", the splash "Setting Up Your Card", and either Wi-Fi/"You're all set" or "Setup didn't finish / The card was not prepared". Pair with the Classic. Do not flash unless Ryan says so.
