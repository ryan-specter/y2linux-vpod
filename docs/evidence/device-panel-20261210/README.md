# The player's panel after the RepriseOS run stopped, 2026-12-10

`launcher.png` — md5 `5965b9f60eb0ee69d365c1af5da0d0d0`, 480x360, taken from
`/dev/fb0` over Wi-Fi SSH at 14:55 with `tools/panel-shot`. The temporary
original was the only picture in `/tmp` at the time and this copy keeps it
byte-identical.

## What it shows

Iridium's own launcher list: `iPod — Classic 2.0.5`, `Rockbox 6G — Classic 4.0`,
`Wi-Fi & Bluetooth`, `vPod Drive — microSD`, `Apps & Software`, `Settings`,
`Help`. The battery icon is full.

## What it proves, and what it does not

- It proves the panel belonged to Iridium at that moment, and that the guest was
  not presenting: `pgrep runner-y2` returned nothing and `/data/podium/run/runner.log`
  ends with `runner: hibernated` after `interp=459806952`, `presents 42`.
- It does **not** show the guest's home screen. The guest never reached one, so
  no capture of a RepriseOS home screen exists yet.
- The guest's last frame was the `OS PANIC / DATA ABORT` screen kept in
  `../reprise-panic-20261210/panic.png`; the front end repainted the panel when
  the runner hibernated, so this frame is Iridium's, not the guest's.
