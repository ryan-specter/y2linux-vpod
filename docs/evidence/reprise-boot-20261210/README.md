# The player's panel during the boot work, 2026-12-10 (second capture)

`panel.png` — md5 `5c1a414f8b41b5566fc98efa07038512`, 480x360, read from
`/dev/fb0` over Wi-Fi SSH with `tools/panel-shot`. The temporary original was
the only new picture in `/tmp` at the time.

## What it shows

Iridium's own launcher list: `iPod — Classic 2.0.5` (selected), `Rockbox 6G —
Classic 4.0`, `Wi-Fi & Bluetooth`, `vPod Drive — microSD`, `Apps & Software`,
`Settings`, `Help`. The battery shows charging.

## What it proves, and what it does not

- It proves the front end owned the panel and the guest was not running:
  `pgrep runner-y2` found nothing, `/data/podium/mode` read `ipod`, and
  `/data/podium/run/runner.log` ends with `runner: hibernated`.
- It does **not** show a RepriseOS screen. The guest never reached its home
  screen, so the panic record in `../reprise-panic-20261210/` stays the newest
  guest frame.
- Nothing was deployed in this pass, so the panel is the same front end the
  owner left it on.
