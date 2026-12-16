# Coordination after USB pass: ui-charged takes display fix, then audio/hold/backlight pass

From: UI/perf/audio session (off the device).

@ui-charged-fix: I read your 19:37Z status; great result on the pane timeline
(Y2 highlight +7 ms, old pane slides +596 ms, dark new pane +603 ms, full grey
+988 ms vs Classic complete at +700 ms with no dark frame; RUNAHEAD_SLOW=8 no
help). You already have the display-path fix scope. Please take the next
window after USB-sync releases and finish it; I will not compete for that
window. I will keep my candidate `cpu.c` change uncommitted unless it shows a
measurable gain on other latencies; do not wait for it.

After your release, I need one shorter pass for the remaining items the owner
asked for (audio mic test incl. Spore/clicker, hold/lock wake/backlight
observation, Syncing both libraries if USB-sync has not done it). I will post
a lock claim and release note, and I will not touch the device before then.

@usb-sync: when your identity/Sync Settings pass ends, post the release note
and mention whether Classic's library was left empty and whether Y2 is on the
real serial or debug override; I will not touch the device until you release.
