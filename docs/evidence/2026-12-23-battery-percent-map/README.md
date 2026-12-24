# Host percent to Classic battery fill (2026-12-23)

Built, not verified on the player. Colima panel frames only. The Y2 was not
contacted. No camera pair. The real Classic was not filmed. Nothing deployed.
Nothing flashed. The released t44u-chg packages were not rebuilt.

Owner t51u: do not patch guest charging UI. On a cable the Classic status bar
is a full cell plus bolt while charging, or full cell plus plug when charged
or resting. On battery the live fill follows the gauge. Y2 Linux percent must
map to the ADC/voltage a real Classic would read for that charge.

## Mapping result

The mapping is already correct for host percent 0..100. Released runner
`ba50ddb84e73997fb5732d453fe75229` (sha256
`c2d2fa48f9feda6773b2476b30e4e8da5f9e6b8c5a4fa66b54b922adf4c64d06`) is
byte-identical to `firmware/.cache/poc/runner-y2`. The `{pct,raw}` curve
starts at file offset 1051752 in both. No HAL edit. No zip rebuild. No
re-release.

USB patch `firmware/patches/classic/read10-direct-055.patch` md5
`e993b9278402026191d93cecf024024d`, 10 words. Guest body word at `0x19EC80`
stays `1a000009`. The charging-percent NOP was not re-applied.

## How Classic firmware turns ADC into fill

Body file offset = VA - `0x08000000` + `0x800` + `0xAF98`.
`reprise.bin` md5 `b090a433efc88dca390c9d3e2d5aff10` and `osos.bin` md5
`9e5500585846c6aaef8418fa134eb30d` share the tables and words below.
Disassembly: `firmware-cites.txt`.

1. ADC to mV at `0x082dbf80`: `mV = adc * 2000 / 1023 + 2250`. Divisor
   literal `1023` at `0x082dbfa8`.
2. Gauge at `0x082b2f9c` counts how many of the 15 u16 thresholds at
   `0x089d34da` are `<=` the reading. Pointer literal at `0x082b3038` is
   `0x089d34da`. Thresholds: 675, 721, 732, 750, 761, 769, 776, 784, 792,
   801, 825, 847, 865, 877, 901. Level is 0..15.
3. Empty gate at `0x082b2ee0`: 3600 mV (`0xe10`) unless `0x082b2fe0`
   returns 1 (cable / MBCS1 bit 2), then 3400 mV (`0xd48` at `0x082b2f20`).
4. UI percent at `0x08046624`: `index * 256 / 15` as 8.8.
5. Status-bar fill at `0x081dc06c`: `fill_px = (percent_8_8 * 22) >> 8`.
6. On a cable, fill picker `0x08193cbc` does `movne r4, #0x16` at
   `0x08193ce4` (word `0x13a04016`) and skips the live gauge. Stock `bne`
   at body `0x19EC80` is `1a000009`.

HAL `pmu_cell_mv` (`firmware/runner/s5l8702.c` lines 1130-1154) interpolates
host percent to a raw ADC. `pmu_adc_sample` (1178-1190) converts mV back to
ADC. For every percent 0..100 the round trip equals the curve raw value.

## Host percent to Classic bucket

Inclusive host-percent ranges. `fill_px` is the battery-only status-bar
width. On a cable the guest draws 22 px regardless of this table.

| host % | mV | ADC | level | fill_px |
| --- | --- | --- | --- | --- |
| 0-2 | 3501-3567 | 640-674 | 0 | 0 |
| 3-10 | 3602-3653 | 692-718 | 1 | 1 |
| 11-16 | 3661-3677 | 722-730 | 2 | 2 |
| 17-23 | 3683-3712 | 733-748 | 3 | 4 |
| 24-30 | 3718-3733 | 751-759 | 4 | 5 |
| 31-36 | 3739-3749 | 762-767 | 5 | 7 |
| 37-43 | 3755-3763 | 770-774 | 6 | 8 |
| 44-50 | 3769-3778 | 777-782 | 7 | 10 |
| 51-56 | 3784-3794 | 785-790 | 8 | 11 |
| 57-63 | 3800-3812 | 793-799 | 9 | 13 |
| 64-70 | 3817-3858 | 802-823 | 10 | 14 |
| 71-76 | 3864-3902 | 826-845 | 11 | 16 |
| 77-83 | 3907-3937 | 848-863 | 12 | 17 |
| 84-90 | 3943-3960 | 866-875 | 13 | 18 |
| 91-96 | 3966-4007 | 878-899 | 14 | 20 |
| 97-100 | 4011 | 901 | 15 | 22 |

Spot checks: 10% -> 3653 mV, ADC 718, level 1, 1 px. 40% -> 3759 mV, ADC
772, level 6, 8 px. 50% -> 3778 mV, ADC 782, level 7, 10 px. 90% -> 3960
mV, ADC 875, level 13, 18 px. Charging does not change the ADC: 40% battery
and 40% charging both read ADC 772.

Host checks: `python3 firmware/poc/tests/test-battery-percent-map.py` PASS
0..100; `sh firmware/poc/tests/test-s5l8702.sh` PASS (`battery map: 0..100
buckets ok; 40% adc batt=772 chg=772`); `test-classic-patch.py` PASS 10
words; `test-pmu-cable.sh` ok; `tools/hwmap check` 198 rows.

## Rockbox

Rockbox 6G `rockbox.bin` md5 `edb9f2bf3394a9cf18b9caace646e800` converts
the same ADC with offset 2250 and scale 2000 (`pmu-6g.c`). Discharge table
3500..4170 mV and charge table 3700..4200 mV (`powermgmt-6g.c`). Charge
percent is capped at 99. Rockbox does not force a full cell on a cable.

HAL mV at host 10/50/90 is 3653/3778/3960. Rockbox discharge percent is
9/42/76. Charge percent is 0/6/32. The HAL is not retuned to Rockbox's
4170 mV 100% point: that would miss Classic level 15.

## Colima frames (looked at)

Colima `runner-host` md5 `2d25e3332e93766085e8387ec2595575`, built from
this tree. JSON percent via `PODIUM_POWER_JSON`. Reprise boots used
`IMAGE_PATCHES` of the stock 10-word USB patch. Fill widths measured on
the last PPM of each run.

| Case | Log | Frame | What the panel showed |
| --- | --- | --- | --- |
| Reprise 10% battery | `10 %, on battery`, `4b=00` | `reprise-10/menu.png` | main menu, red 1 px fill at x=130, no bolt |
| Reprise 50% battery | `50 %, on battery`, `4b=00` | `reprise-50/menu.png` | main menu, green x 130-139 (10 px), no bolt |
| Reprise 90% battery | `90 %, on battery`, `4b=00` | `reprise-90/menu.png` | Language screen still up; green x 130-147 (18 px), no bolt |
| Reprise 40% charging | `40 %, charging`, `4b=07` | `reprise-40c/menu.png` | main menu, full cell x 130-151 and bolt |
| Rockbox 10% battery | `10 %, on battery` | `rockbox-10/menu.png` | empty cell, 0 light columns |
| Rockbox 50% battery | `50 %, on battery` | `rockbox-50/menu.png` | 5 light columns |
| Rockbox 90% battery | `90 %, on battery` | `rockbox-90/menu.png` | 8 light columns, not full |
| Rockbox 10% charging | `10 %, charging`, `4b=07` | `rockbox-10c/menu.png` | empty cell and bolt |
| Rockbox 90% charging | `90 %, charging`, `4b=07` | `rockbox-90c/menu.png` | 2 light columns and bolt, not full |

Reprise 10/50/90 fills match Classic buckets 1 / 7 / 13. Cable + 40% JSON
still draws the full cell and bolt.

## Not verified

- Y2 panel, live `/run/y2/power.json`, camera pair, microphone.
- Real iPod Classic status bar at the same percents.
- osos 2.0.5, PodBox, RockPod Colima boots this pass.
- USB passthrough enumerate/mount/eject.
- Proof email: not sent. No camera frame.

Commands and hashes: `hashes.txt`, per-case `runner.log` and `power.json`.
