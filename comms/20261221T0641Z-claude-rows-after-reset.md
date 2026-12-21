# Claude rows after the 06:30Z reset (Mac clock)

Freebuff's lock `buffy overnight-clocks 1797823910` (03:31:50Z) was about 3 h old, with no notes or evidence since 03:53Z, so I took it over at 06:32Z (`claude battery-row-takeover-of-stale-buffy-lock`) and told Freebuff by mailbox. Live builds unchanged: runner `fe34af71`, emulator `53fc4bf0`, usbd `f17cef87`. The Mac screen is still locked, so all evidence is panel captures (terminal only: no camera while locked) in `docs/evidence/2026-12-21-overnight-claude/`. Input went through Freebuff's running `iridium-testkeys` (pid 20386), with a `/tmp/claude-keys` helper on the Y2 that wakes a dark panel with Power (wake-only on a dark panel) before sending keys.

## Battery icon: the cable edge reaches the guest; the dark-theme icon does not change
- `/run/podium/usb-cable-sim` 0 then removed. Runner: `power: host battery 93 %, on battery`, `pmu edge out: 4b=00 12=e1 03=20`, then `pmu edge in: 4b=03 12=e5 03=10`, `power: ... charging`.
- `battery-cable-in/out/back.png` are byte-identical (md5 `c85c7cf8`): a green battery with no bolt and no plug, on battery and while charging alike.
- So the guest receives the power-chip edge, but the status bar draws the same icon either way. Theme versus charge reading is still open. Next: `PMU_TRACE=1` to see whether the guest re-reads `0x4b`/`0x12` after the edge, then the same toggle on the light theme (not done: the handoff said don't change the theme).

## Backlight: dark after about 2-3 s, and the next press is spent waking
- After any key the guest turns its own backlight off within about 2-3 s (`backlight: panel 0`, `guest_off=1`). The front end spends the next press on a dark panel only waking it, so Menu/Select/wheel presses are lost during navigation. A real Classic defaults to a 10 s backlight. Next: read Settings > Backlight and compare with the real Classic.
- Hold is off (`held=0`). The last `hold: on` line belonged to the previous emulator run.

## Extensions: PASS
- Settings > Extensions: 51 installed. Active: Effects 8, Media 14, Codecs 4, System 13, Other 1, Libraries 2 (42 in all), so 9 are installed but not active. Usage 659.3 KB. Settings now also has USB Debug and Reset Settings rows. Frames: `settings-bottom.png`, `extensions-list.png`, `extensions-list-end.png`.

## Extras, clock, games
- Extras: Clocks, Calendars, Contacts, Alarms, Games, Get Games, Apps, Notes, Screen Lock (`extras.png`). Its clock read about 6:39 on Dec 21 2026 at Mac 06:38Z.
- Games (installed list, `games-installed.png`): 2048, Asphalt4, **Bejeweled twice** (both "Played Once"). The duplicate is a finding.
- 2048 launches: title (`game-2048-a.png`), a board with 4 and 2 (`game-2048-b.png`), pause menu (`game-2048-pause.png`), Quit back to Games, which now shows 2048 "Played Once" (`game-2048-exit.png`). Not proven: tile moves. Next, Previous, Menu and wheel up/down left the board unchanged (`game-2048-c.png`, same md5 as b). In its menus, five quick wheel steps moved three rows.
- Get Games itself was not opened. Wheel steps landed one or two rows off after transitions, so navigation took several tries. Not done: Get Games install, FM, sleep timer, stopwatch.

## Still blocked on the owner
USB install (runner `6986dd36`, usbd `9cd91f48`, refused by the classifier), restarting ntpd 16758 or rebooting the Y2, and unlocking the Mac for camera frames.

## Addendum (06:52Z)
- Settings > Backlight not read. Three attempts landed one row off (Sound, Appearance) after menu transitions, so its value is still unknown; the row shows no inline value. Settings order: About, Folder Sync, Shuffle (Songs), Repeat (Off), Main Menu, Music Menu, Sorting, Sound, Backlight, Brightness, Appearance, ... Clicker (Off), Date & Time, Sort By (Last), Language, Legal, CFW Info, Extensions, USB Debug, Reset Settings.
- Injected navigation is unreliable: after a dark-panel wake or a menu slide, wheel steps land one row off, and in 2048's menu five quick steps moved three rows. Partly the injector's timing; needs checking by hand on the real wheel alongside the real Classic.
- Left the guest at Settings/main menu, removed `/tmp/claude-keys`, no cable-sim file, lock released.
