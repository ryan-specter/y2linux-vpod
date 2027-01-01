# 2026-12-28 13:45Z audio-perf-2: battery mapping committed; audio proof gaps and runner hunk

Commit `3252ceb8` on local master:
`Battery: show Charged at 100% when the charger reaches finish`.

## What landed

- `firmware/poc/iridium-osos.h`: `ir_osos_battery_state()` now shows **100 % +
  plug** when `full_latched:true`, `status:"Full"`, or
  `/run/podium/charged` (podium-charge finish mark) is present with
  `percent >= 90`. A stale mark on a low pack, or `Discharging`, does not show
  the plug; active charging below full still shows the bolt.
- `firmware/poc/podium-emulator.c` `platform_battery()`: the guest frame now
  sends `%100f` for `full_latched`/`Full` (on cable), and for the finish mark
  when `percent >= 90` or `voltage_uv >= 4.0 V` and the JSON is not actively
  `Charging`. Stale/low/unplugged marks stay resting or on battery.
- Agent rule: `AGENTS.md` 0b, `.agents/rules/battery.md`,
  `.agents/rules/plan.md` require battery-drain and charging-status checks
  (Wi-Fi SSH when off USB; `power-journal.jsonl` when on USB; Iridium, vPod
  guest and guest battery/Charged icon).
- Evidence: `docs/evidence/2026-12-28-battery-charging/` (README +
  power-journal summary), `docs/evidence/2026-12-28-audio-route/README.md`,
  and `docs/evidence/2026-12-28-perf-battery/` (all prior files plus the new
  battery section).

## Tests run (Colima `vpod-build` / Mac host)

- `sh firmware/poc/tests/test-iridium-battery-mark.sh` PASS.
- `sh firmware/poc/tests/test-charge.sh` -> `test-charge: ok`.
- `docker run ... vpod-build sh firmware/poc/tests/test-emulator-hal.sh` ->
  `test-emulator-hal: all tests passed`, including the new
  `PASS: platform battery maps finish and full_latched to Charged 100 %` and
  the audio lane's `PASS: refused output pin retries and falls back`.
- `sh firmware/poc/tests/test-bt-route.sh` PASS;
  `sh firmware/poc/tests/test-emulator-ui.sh` -> `test-emulator-ui: ok`.
- ARM build of `podium-emulator.c` in `vpod-arm` succeeds (local only, md5
  `4c90b543a262e4a50e0a14ba48ab6ae6`; not deployed).

## Key Y2 findings

- `/data/system/platform/power-journal.jsonl`: 215 snapshots over 14.73 h.
  Last real cable-out discharge: 09:10:28Z 92 % / 4.043 V ->
  11:05:34Z 52 % / 3.707 V in 1.918 h = **20.85 %/h**, remaining estimate
  drop 524.6 mAh = **273.5 mA** average (backlight off, USB `not attached`,
  state Normal). Charge 45 -> 95 % took 4.057 h (12.3 %/h), then 6.6 h of
  95 % HOLD/Charging cycles where `full_latched` and `status: Full` never
  arrived. `/run/podium/charged` was set at 00:08:29Z (finish, gauge 92 %) and
  cleared at 09:10:29Z. This explains the missing plug/Charged state.
- Audio route: the live Y2 has a **physical headphone plug inserted**
  (`amixer -c 0 cget iface=CARD,name='Headphone Jack'` = on,
  `/sys/devices/platform/11008000.i2c/i2c-1/1-0030/y2_hp/jack` = `state=1`).
  The CS43131 driver refuses `Speaker Switch on` while `HP_STATUS` reports a
  plug; the 12:31 test only injected a synthetic unplug on the input device,
  so the refusal was correct. The real bug it exposed (both pin switches left
  off after a refused Speaker attempt) is fixed by the audio lane commit
  `4cd29b53` (fallback restores the headphone pin). No real unplug -> speaker
  or microphone recording was possible without physically unplugging the plug.
- Bluetooth: no device is paired (`bluetoothctl devices` empty), so no real
  A2DP switching or mic proof; host tests and `bt-route-watch` logic pass.
- Camera frame shows the desk/keyboard, not the Y2; no camera/panel proof of
  the plug or Charged screen.

## Required follow-up (runner owner / next lane)

`firmware/runner/s5l8702.c` `s5l_host_battery()` still ignores the finish mark
and treats any cable below 100 % as `'c'`, overriding the emulator's `%100f`
frame whenever `/run/y2/power.json` is readable. Patch needed there:
when the cable is present and `full_latched:true`, `status:"Full"`, or
`percent >= 90` with `/run/podium/charged` present (env override
`PODIUM_CHARGED_FILE` for tests), return `*percent = 100; *state = 'f';`
and update `test-s5l8702.c`'s `full_latched at 99 %` expectation to
BAT_FULL/pin high. The guest Charged draw then follows the PMU state; the
full-screen Charged page still depends on the RepriseOS lock-screen/theme
data noted in the 2026-12-15 evidence.

Live Y2 deployment/verification of this commit was not run: the lock was held
by `usb-eject-speed`, then `fm-buffy`, and the guest was in MTP/Alternative
cleanup at 13:35-13:45Z. Everything above is host/Colima verified; guest
Charged and physical jack/BT microphone proof remain **built, not verified on
Y2**.
