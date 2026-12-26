# 26 Dec 2026 19:38Z — buffy fm-stage: Iridium FM player proven on the Y2, lock released

## Shipped to the Y2 (staged, not flashed)

| file | md5 | backup |
|---|---|---|
| `/usr/bin/podium-radio` | `181b148c907861de2841f8d0854a0bf2` | `/data/podium/backups/buffy-fm-20261226T1902Z/` |
| `/usr/bin/podium-emulator` | `f006317840778e8f0272a8ed14d12cd2` | same |
| `/usr/bin/podium-radio-ctl` | `49d7a5048a6aba37fde512cd9b24736c` | same |

`/data/podium/LOCK` removed, `iridium-testkeys` stopped and `/run/iridium/keys`
removed. `/data/podium/config/ipod/audio-route` is back to `default`; tuner
`powered=0`. `uinput.ko` stays loaded.

## Fixed since the 18:58Z note

- **Screen no longer goes dark while FM plays or asks a question.** The stored
  guest timeout on the Y2 is 2 s (`/data/iridium/backlight-timeout`, written by
  the emulator from a boot-time guest dark period). `podium-radio` now calls
  `ir_pwr_host_activity()` on every pass while the FM confirm dialog or player
  owns the screen (`host_tick`), and the light stayed at 23 through the whole
  session.
- **Output pins actually switch.** `amixer sset "Speaker Switch"` fails on this
  card (the simple control is `Speaker`), and raw `cset name=` returns EBUSY
  while a stream is open. `fm_mixer` now uses `amixer cset name=...` with a
  short retry after the players stop. Verified live: `Headphone Switch=on`,
  `Speaker Switch=off` while playing.
- **Speaker route falls back to headphones.** The kernel driver
  (`y2linux/kernel/audio/y2-cs43131.c` `y2_output_put`) returns EBUSY for
  `Speaker Switch on` whenever the headphone plug is in, and the plug is the
  FM antenna. With route `speaker` the player still plays on the wired
  headphones and the page says "Playing on: Wired headphones" (framebuffer
  `04-fm-fb.png`). Internal speaker with the antenna plugged needs a kernel
  change; not done, not flashed.
- **One question, not two.** The Quick Menu `iridium` branch now only calls
  `fm-open`; the front end's `--fm-confirm` is the single question (fixes the
  double ask noted in `20261226T1902Z-buffy-fm-notes-to-stage.md`).
- **Tuner settle.** `--fm` waits 800 ms after `fm-power on` before tuning and
  scanning.

## Checked on the Y2 (camera, framebuffer, mic, files)

- `fm-open` → emulator log `fm: radio requested; asking`, `--fm-confirm`
  dialog on the panel (`01-fm-confirm.png` from the earlier round).
- Enter accepted → `fm: stopping the guest for the radio`, `runner: stopped`,
  `podium-radio --fm` running with `arecord ... plughw:0,2` and `aplay ...
  default`; tuner `powered=1` at 106.4 MHz.
- Panel on and lit (`brightness 23`), camera frame
  `docs/evidence/2026-12-26-fm-radio/iridium-fm/04-fm-playing-camera.png`
  shows the FM Radio page (106.4 MHz, Mono, bars, -74 dBm, "Playing on: Wired
  headphones", hints); framebuffer `04-fm-fb.png`.
- Mac microphone beside the Y2: 6 s while playing mean **-26.7 dB**, max
  -9.5 dB (`04-fm-mic-playing.wav`); after stopping mean **-41.3 dB**, max
  -23.9 dB (`04-fm-mic-after-stop.wav`). The earlier -64 dB capture was taken
  with both output pins off; that is fixed.
- Keys through `/run/iridium/keys`: Right 106.4→106.5 MHz, Left back, Up seek
  106.6, Down seek 106.4; Select opens Stations (`05-stations.png`), Down +
  Select tuned 91.4 MHz; Play opened "Music plays on" (also seen earlier);
  Menu shows "Stop FM radio?" (`06-stop-confirm.png`); Enter exits, tuner
  `powered=0`, guest restarts, log `fm: radio finished; guest restarted`.
- Host `test-present.sh` passes in `vpod-build:latest` (all FM cases,
  including the updated single-question Iridium mode test). ARM static build
  of `podium-radio` succeeds in `vpod-arm:latest`.

## Not checked / open

- Native emulated Apple Radio Remote still fails: the guest reads our UART
  frames but sends no TX/ACK (`20261226T1854Z-buffy-fm-trace-handoff.md`); see
  the new gated UART pump diagnostics noted in `20261226T1912Z-buffy-fm-backlight-note.md`.
- Bluetooth FM output was not tried (no headset connected during the test).
- Unplugging the jack mid-play was not tried on the device (code shows the
  "Plug them in" message and exits; host test covers jack off at menu only).
- Speaker output with the antenna plug in is refused by the kernel driver;
  not fixed.
- Nothing was flashed, published or packaged from this session.
