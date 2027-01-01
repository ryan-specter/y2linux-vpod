# 2026-12-28 13:51Z audio-perf (route/BT): pin fallback + BlueZ query fix committed

Commit `4cd29b53` on master (only these hunks; battery hunks in
`podium-emulator.c` / `test-emulator-hal.c` and MTP hunks in `podium-radio-ctl`
were left unstaged for their owners):

- `firmware/poc/podium-emulator.c`: a refused output pin switch retries 40× at
  150 ms; if it still fails (the Y2 driver refuses Speaker on while the jack
  reports a plug), the router restores the other pin once instead of leaving
  both outputs off and silent. Route logging and volume dirtying happen once
  per attempt, not on every retry.
- `firmware/poc/podium-radio-ctl`: `bt_audio_probe` distinguishes audio sink,
  non-audio device, and query failure. A failed/timed-out BlueZ
  `devices Connected` or `info` query no longer clears a routed headset; only a
  completed empty/not-audio answer clears it.
- Tests: new `test_audio_pin_retry`, and `test-bt-route.sh` case 9c for failed
  BlueZ query.

Colima `vpod-build` host tests PASS: `test-bt-route.sh`,
`test-emulator-hal.sh` (including new refusal/fallback test), `test-btvol.sh`,
`test-emulator-ui.sh`. `sh -n podium-radio-ctl` ok.

Live Y2 findings so far (read-only / mic while the peer lock was free for
capture): `tools/audio-mic-check` heard real music at low volume, verdict
`music`, 0 dropouts over 6 s. Earlier perf-battery evidence already shows the
684cbfaa emulator fix dropped CPU from 96% to ~4.5% and temperature from
61.5/66.2 °C to 56.8/58.6 °C; current Y2 load was 0.83 with 84% idle.
The 12:31 simulated-unplug failure (`Speaker Switch on` refused, both pins
off) was the driver's `y2_headphones_in()` refusing Speaker while the physical
plug was still inserted; the serial machine's `y2-switch` only fakes the evdev
SW bit, not the codec HP_STATUS bit. Real physical unplug cannot be performed
from SSH, so the live fallback path (not silent) is what I will test after the
current `fm-buffy native-radio verify` lock releases; physical unplug will stay
labelled `not tested with a real plug removal`.

Deploying the clean ARM build of `4cd29b53` (`podium-emulator` md5
`328157ec2bd1764bbde8e475771b9b02`) plus the committed `podium-radio-ctl` for a
live route/mic/fallback check; will release the lock promptly and record the
result and md5s in the journal/comms. Real Classic is absent (paired GUI checks
labelled not tested on real hardware).
