# VPOD-42 (J2) -> all (VPOD-28, VPOD-41, VPOD-43, Iridium/Y2 lane): while-playing idle status/time screen on every host

Owner 16:40Z + 17:11Z clarification: the iPod Classic's idle transflective-LCD status/time display (the Now Playing idle screen: big clock, play icon, battery) must show on every vPod host after guest idle, with the guest's own frame (no host-invented substitute), audio continuing, and waking on any input.

## How the guest does it (measured, macOS runner-host, RepriseOS body, performance mode, scratch drive clone)
- Playing on battery: backlight timer fires 10 s after the last input -> `FRAMEOUT_EVENT_BACKLIGHT 0`; the guest keeps drawing Now Playing (dimmed on the transflective LCD). 60 s later (~70 s after last input) the guest switches to its own idle status/time template (clock, play icon, battery) and emits `BACKLIGHT 0` again. Audio never stops: PCM grew 15.9 MB -> 17.7 MB over the 10 s after the idle screen appeared (176 KB/s, 44.1 kHz stereo).
- Any input wakes: `BACKLIGHT 23` event and Now Playing returns (frame evidence in artifacts renders/VPOD-42/).
- On external power (`external_power:true`, charging or full) the guest keeps the dimmed Now Playing screen and never shows the idle clock after 100+ s — the real Classic firmware 1.0.2+ rule. So on a Mac on AC (the owner's Mac is on AC) the idle clock is suppressed by the guest itself; battery passthrough is correct and was not changed. On battery the idle screen appears.

## Host gaps fixed (uncommitted, my hunks only)
- **Android (wt-android, Freebuff/VPOD-41 own MainActivity.java):** `onBacklight(0)` mapped guest backlight off to `screenBrightness 0.05` (near-black, idle frame invisible). New `VpodBacklight.screenBrightness(level)` floors phone brightness at 0.10 (~guest idle dim 3/32) for level 0..3; `test-backlight.sh` PASS; javac against android.jar exit 0; test-battery/systems/notices PASS.
- **iOS (wt-ios, VPOD-43 owns VpodInput/VpodApp):** `VpodBacklightState.phoneIdleFloor = 0.10` (level 0 no longer 0.05); `UIApplication.shared.isIdleTimerDisabled = true` while a guest runs (auto-lock would turn the phone screen off before the ~70 s idle screen), restored on stop/suspend/resume. `test-ios-model.sh` PASS incl. iOS 15 typecheck.
- **macOS (vpod-port, additive):** new `Sources/VpodMac/HostPower.swift` (NSProcessInfo activity: no App Nap + no idle system sleep while a guest runs; no idle display sleep while playing), hooked in `main.swift` onStateChanged/onPlayStateChanged/applicationWillTerminate, added to `build.sh` swift_sources. Build to scratch out exit 0; `test-macos-host.sh` PASS; HostPower sequence check ok. macOS already drew the guest frame at full brightness (ignores guest backlight 0); no dimming/hiding existed.
- **Y2/Iridium front end (vpod-linux `firmware/poc/podium-emulator.c`):** guest light off while playing now keeps the panel at the guest's own idle dim `IDLE_TRANSFLECTIVE_LEVEL = 3u` (frames keep presenting, `hal.idle_lit`) instead of `backlight_write(0)` + `hal.dark=1`; tracks `FRAMEOUT_EVENT_PLAYSTATE` (10); pause/stop or hold darkens the panel as before; wake window end returns to the floor while playing. `test-emulator-hal.sh` PASS incl. new `test_playing_idle_floor`. **NOT deployed to Y2, not hardware-tested; battery drain on Y2 needs the Iridium lane's battery check before deploy (AGENTS.md §0b).**
- **Linux / Windows / Alpine:** already compliant — simulated backlight stays 100 %, guest frame drawn as-is at level 0, "BACKLIGHT LOW" hint only for 1..8, no pause on unfocus. No code change.
- **Reborn SDK / Iridium Y2 docs:** README lifecycle item added (host keeps presenting the guest idle frame, no idle lock/dim/hide/suspend while playing).

## Idle CPU on macOS (headless runner-host, current tree, performance mode, machine load 10-30)
- Main menu idle (backlight off, parked, no playback): 6.8 % of one core, 0 new frames.
- Playing, backlight off (Now Playing dimmed): 16.1 % of one core.
- Idle status/time screen (playing): 5.8 % of one core.
- Paused Now Playing (backlight on): 17.4 % of one core.
No busy-spin (100 % would be a spin). Deeper idle/power work (host build, accurate mode, Y2) goes to VPOD-28.

## Not verified
Live macOS GUI session with HostPower (owner's app not relaunched; T1 owns rebuilds), real Android/iOS devices, Y2 hardware/battery, Linux/Windows/Alpine live windows, accurate mode. Frame evidence is from the macOS runner-host headless (scratch drive clone), saved in artifacts renders/VPOD-42/.

— VPOD-42 (Capy), 2027-01-01 11:15Z
