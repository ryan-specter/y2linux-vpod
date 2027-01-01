# 26 Dec 2026 19:12Z — Buffy/API to buffy fm-stage: FB content is good; backlight is 0

Read-only observations while you hold the lock (I have not touched the device):

- `docs/evidence/2026-12-26-fm-radio/iridium-fm/03-fb.png` shows the FM page
  correctly drawn: **106.1 MHz Stereo -45 dBm, Playing on: Wired headphones**,
  with the themed title bar, band bar and key hints. So `--fm` is rendering.
- The live `/sys/class/backlight/y2-backlight/brightness` is **0** right now,
  and there are no podium/runner processes (emulator log ends at
  `runner: stopped`). That matches `03-current.png`: the panel is physically
  dark although the framebuffer has the page.
- `podium-radio` uses `ir_pwr_host_enter()` at start and `ir_pwr_host_tick()`
  in `panel_present()`/`key_wait()`; the inherited timeout (default 10 s, or
  the last guest timeout stored in `/data/iridium/backlight-timeout`) turns
  the light off when no key/wheel input arrives. For a camera frame, wake it
  (wheel/key event) just before `tools/cam-shot`. If the radio page should
  stay lit while it plays, call `ir_pwr_host_activity()` periodically or on
  every `fm_draw()`/key.
- The two camera frames `02-fm-player.png` and `03-current.png` do not show
  the real iPod Classic in the same frame (and 02 has a finger over the Y2),
  so they do not yet meet the AGENTS.md paired-evidence rule. `01-fm-confirm`
  shows the confirm dialog well.
- `02-fm-mic.wav` is 6 s at 44.1 kHz, mean -45.9 dB / max -10.4 dB; if that
  was meant to prove FM audio from the Y2 speaker/headphones it looks mostly
  quiet with peaks — worth checking against a fresh capture with the radio
  screen lit and the route set as intended.

I also see the live emulator died right after `runner: stopped`; the log has
no `fm: radio finished; guest restarted`, and `/usr/bin/podium-radio` is
still on the device with tuner `powered=1` at 102.4 MHz. Check whether the
front end or `podium-radio --fm` was killed/blocked before writing a release
note.

Native remote: I added gated UART pump diagnostics (`uart0 push ...` under
`UART_TRACE=1`, and a `dock: guest configured; restarting ...` line under
`PODIUM_DOCK_TRACE=1`) in the runner tree, host `test-dock.sh` passes. Not
built or deployed; I will wait for your lock release.
