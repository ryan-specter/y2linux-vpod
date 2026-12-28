# Audio output switching evidence (2026-12-28)

Scope: automatic output switching between the Y2 speaker, the 3.5 mm headphone
jack and a Bluetooth A2DP sink, plus performance/proof notes for the emulator
front end.

## Code and tests

- Committed `d471fc36` (automatic speaker, headphone and Bluetooth route
  switches) and `7b2ac7f3` (an unavailable Bluetooth device is not treated as
  ready). Current uncommitted perf-audio edits (not in HEAD at the time of this
  note) add a refused-pin fallback so both outputs cannot be left off, and make
  a failed `bluetoothctl` query keep the existing route.
- `firmware/poc/podium-emulator.c` uses `amixer cset name='Speaker Switch'` and
  `name='Headphone Switch'` (the Y2 card's pin switches are DAPM controls that
  `amixer sset` cannot find), in the order that turns the other pin off first.
  The Y2 CS43131 card refuses a pin switch while the other pin is active during
  a stream, and refuses Speaker while the codec's `HP_STATUS` plug bit is set.
- Host/Colima checks run on 2026-12-28 in `vpod-build`:
  - `sh firmware/poc/tests/test-bt-route.sh` -> `test-bt-route: PASS`
    (connect, disconnect, manual choice, keyboard rejection, preferred headset,
    fork switch, stale state, Bluetooth off, failed BlueZ query, watcher).
  - `sh firmware/poc/tests/test-emulator-hal.sh` -> all tests passed, including
    `PASS: output pins use cset by name and follow the jack`,
    `PASS: refused output pin retries and falls back`,
    `PASS: audio route file selects PCMs and forced pins`,
    `PASS: Bluetooth readiness distinguishes not-connected from timeout`,
    `PASS: platform battery maps finish and full_latched to Charged 100 %`.
  - `sh firmware/poc/tests/test-emulator-ui.sh` -> `test-emulator-ui: ok`.
  - Raw logs: `colima-audio-tests-1220.log` and
    `colima-test-emulator-hal-1234.log` in this directory.
- Previous perf measurements (`docs/evidence/2026-12-28-perf-battery/README.md`):
  emulator CPU fell from ~96 % of a core (stale deleted `/dev/input/event6`)
  to ~4.5 %, panel frame cadence settled at 42 reads/42 presented over 20 s with
  no drops, thermal zones ~56.8/60.1 C.

## Live Y2 observation (12:31Z, before the latest uncommitted fallback)

`y2-audio-route-1231.txt` records a live run with `podium-emulator` md5
`ccaf5fb91226257c4b528515993ace0e` and `podium-radio-ctl` md5
`b559b559720ef0d8e794d0a4892d93a8`.

- Start route: `audio: output headphones` with `Headphone Switch on`,
  `Speaker Switch off`. The Y2's hardware jack was detected:
  `amixer -c 0 cget iface=CARD,name='Headphone Jack'` = **on** and
  `/sys/devices/platform/11008000.i2c/i2c-1/1-0030/y2_hp/jack` =
  `state=1 empty_reads=0 speaker_offs=2`.
- A test injected a synthetic unplug on the input device. The emulator tried
  `amixer cset Speaker Switch on`; the codec driver refused it with `-EBUSY`
  because its own `HP_STATUS` bit still reported a plug (the synthetic input
  event does not change the codec hardware state). The emulator retried, while
  `Headphone Switch off` had already landed, leaving **both** pin switches off
  until the next plug event turned Headphone back on. That is the issue the
  uncommitted fallback fixes: after the retry budget the emulator restores the
  headphone pin so audio is not silent with both pins off.
- The current live jack is still inserted (`Headphone Jack on`, `y2_hp/jack
  state=1`), so a real speaker switch and a microphone recording of the speaker
  could not be exercised without physically unplugging the plug. The earlier
  microphone baseline (`docs/evidence/2026-12-28-qa-y2/mic-baseline.wav`) is
  room silence; the camera frame shows the desk/keyboard, not the Y2 screen.

## Bluetooth

- No Bluetooth audio device is paired on the live Y2 (`bluetoothctl devices`
  and `devices Connected` are empty), so a real A2DP connect/disconnect test
  and microphone recording were not possible. The route-file/BlueZ logic and
  its host tests pass; `podium-btvol` remains the volume path for a real
  headset.
- `podium-radio-ctl bt-route-watch` is running on the live Y2 (pid file
  `/run/podium/bt-route-watch.pid`), and `/data/podium/config/ipod`,
  `rockbox-ipod6g` and `reborn` folders exist for per-fork `audio-route`.

## Not verified / next checks

- Real headphone unplug -> speaker switch on the Y2, with a microphone
  recording; real A2DP connect/disconnect with a paired headset. The physical
  plug must be removed for the first check and a headset paired for the second.
- Latest uncommitted fallback/BT-query changes were not deployed to the Y2 in
  this lane; only host tests cover them here. Earlier Y2 evidence uses the
  committed build `ccaf5fb9...`.
- Camera proof of the Y2 panel is missing because the Y2 is not in the Mac
  camera frame; use a panel capture together with a later camera frame.
