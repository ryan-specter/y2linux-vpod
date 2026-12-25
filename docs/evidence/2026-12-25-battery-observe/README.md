# Battery observe, 2026-12-25 14:07Z to 14:10Z

MacBookAir. Camera frames of the Y2 panel. No flash. No guest restart. LOCK not taken.
SSH to `192.168.1.214:22` is open (`dropbear_2026.94`) and rejected `y2_ed25519`.
Classic was not in the camera frame: `not tested on real hardware`.

## Camera frames

| File | UTC | md5 | What the panel showed |
| --- | --- | --- | --- |
| `cam-y2-battery-1.png` | 14:07 | `c0fa6df1d677a2a863ab95304a82e98c` | Rockbox splash, yellow ROCK box, version line at the bottom |
| `cam-y2-battery-2.png` | 14:08 | `f9a4c55f1c70a0d3073cc3d06ad57b39` | same splash |
| `cam-y2-battery-3.png` | 14:09 | `d9f3e051791c2fcb869caea7365a9a3b` | same splash |
| `cam-y2-battery-4.png` | 14:09:51 | `4a939a93e5f7ac62d7d4740840595ceb` | same splash |

No battery icon, no percent, no Iridium title bar on any of those frames.
The splash stayed up from 14:07Z through 14:09:51Z.

Command: `tools/cam-shot docs/evidence/2026-12-25-battery-observe/cam-y2-battery-N.png`

## Three battery readings

1. vPod guest percent on screen: missing. Splash has no gauge.
2. Iridium GUI battery: missing. Guest owns the panel.
3. Player reading over SSH: missing. Key rejected; password not used; settings not changed.

They cannot be compared as numbers this sitting.

## Code path (tree, not live)

Guest HAL reads `/run/y2/power.json` percent in `firmware/runner/s5l8702.c`
`s5l_host_battery` lines 1248-1289, maps percent to cell mV in `pmu_cell_mv`
lines 1132-1155, ADC in `pmu_adc_sample` lines 1180-1192. Front end
`podium-emulator.c` `platform_battery` 3092-3135 and `battery_poll` 3198-3269.

Iridium GUI reads the same JSON percent in `firmware/poc/iridium-osos.h`
`ir_osos_battery_state` 93-115 and draws linear fill in `ir_osos_battery`
136-139. Title bar caller `iridium-list.h` 332-341.

Rockbox 6G (`/Users/ryan/Documents/GitHub/rockbox` `602475c9`) converts the
same ADC with `pmu-6g.c` 127-163 (`2250 + raw * 2000 / 1023`) and maps mV
with `powermgmt-6g.c` 33-43 (discharge 3500..4170 mV). Host map test
`python3 firmware/poc/tests/test-battery-percent-map.py` PASS 0..100.
Computed: host 50% -> HAL 3778 mV -> Rockbox discharge about 42%; host 100%
-> HAL 4011 mV -> Rockbox about 83%. Prior Colima note:
`docs/evidence/2026-12-23-battery-percent-map/README.md` lines 84-93.

## Mic

`mic-ambient-4s.wav` md5 `a8740ff058fc68b52ba948750e1f7a00`, 4.00 s, 48 kHz.
RMS -65.1 dB, peak -50.3 dB. No audio claim.

## Not verified

Live `/run/y2/power.json`, Iridium fill, Rockbox or Classic gauge, USB
passthrough, Classic pairing, proof email send.
