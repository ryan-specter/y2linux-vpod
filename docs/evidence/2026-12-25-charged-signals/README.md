# Charged only at 100 % (2026-12-25)

Built, not verified on the player. Colima guest frames and host tests.
Nothing deployed. Nothing flashed.

Owner t5u: Iridium's fully-charged plug must appear only at 100 % on a charge
source. Under 100 % on a cable the overlay is the lightning bolt, and the
battery fill behind it is the live gauge, not a snapped full cell. vPod guests
need the matching charger signals so they emit Charged status and the Charged
screen only when the pack is actually full.

## Guest contract (static)

`osos.bin` and `reprise.bin` share these words. Body offset =
VA - `0x08000000` + `0xB798`.

- Charge UI `0x080498b8` calls cable predicate `0x080aa088`, then
  `0x082b3094`. State 4 returns Charged (3). State 6 returns Charging (1).
- `0x082b3094` on board type 2 reads GPIO pins `0x62`, `0x61`, `0x5f`, `0x5c`.
  Pin `0x5c` (92) low sets state 6. Pin 92 high sets state 4
  (`0x082b3154` `cmp r0, #0` / `moveq r4, #6` / `movne r4, #4`).
- Overlay picker `0x08193c1c` draws child `0x1b` when charge state is 3, and
  the bolt path otherwise while the cable predicate is set.
- Graphic picker `0x0810a604` selects the Charged layout when charge state is
  3, and the Charging layout when it is 1 or 2. Layout names include
  `ChargingMode_Progress_ScreenLayout_Charged` and
  `ChargingMode_Charged_String`.
- Fill picker `0x08193cbc` still forces child 22 (`movne r4, #0x16` at
  `0x08193ce4`) whenever the cable predicate is set. That is stock Classic
  status-bar fill. This change does not patch guest UI.

Rockbox 6G `charging_state()` is `!(PDAT(11) & 0x10)` in
`firmware/.cache/rockbox-src/firmware/target/arm/s5l8702/ipod6g/power-6g.c`.

HAL: pin 92 is low only while `batt_state == 'c'`. Cable in and gauge 100 %
now reports `'f'` (MBCS2 `0x2a`, pin high). Cable in below 100 % reports
`'c'` (MBCS2 `0x23`, pin low), even if JSON says Not charging, Full or
`full_latched`.

## Host checks

- `sh firmware/poc/tests/test-iridium-battery-mark.sh` PASS
- `sh firmware/poc/tests/test-s5l8702.sh` PASS
- Debian `sh firmware/poc/tests/test-power.sh` `test-power: ok` (earlier this session)
- `python3 firmware/poc/tests/test-battery-percent-map.py` PASS 0..100
- `tools/hwmap check` 198 rows

## Colima frames (looked at)

Colima `runner-host` md5 `9b9a1173e6d8ea272ce52a3f07ea1ca9`, built from this
tree. JSON via `PODIUM_POWER_JSON`. Cable in, USB host off. Reprise boots used
`IMAGE_PATCHES` of the stock USB patch. Fresh disks stopped on Language until
Select; after that the idle charger screen appeared.

JSON for both percents:
`{"battery":{"percent":N,"status":"Not charging","charging":false,"full_latched":true}}`.

| Case | Log | Frame | What the panel showed |
| --- | --- | --- | --- |
| Reprise 99 % Not charging | `99 %, charging` | `colima/reprise-99c/frame-0001.png` | Language, bolt on a full cell |
| Reprise 99 % after Select | `99 %, charging` | `colima/reprise-99-keys2/frame-0012.png` | main menu, bolt |
| Reprise 99 % idle | `99 %, charging` | `colima/reprise-99-keys2/frame-0020.png` | title Charging, bolt graphic |
| Reprise 100 % Not charging | `100 %, full` | `colima/reprise-100c/frame-0001.png` | Language, plug on a full cell |
| Reprise 100 % after Select | `100 %, full` | `colima/reprise-100-keys/frame-0012.png` | main menu, plug |
| Reprise 100 % idle | `100 %, full` | `colima/reprise-100-keys/frame-0021.png` | title Charged, plug graphic |
| osos 99 % | `99 %, charging` | `colima/osos-99c/frame-0001.png` | Language, bolt |
| osos 100 % | `100 %, full` | `colima/osos-100c/frame-0001.png` | Language, plug |
| Rockbox 99 % | `99 %, charging` | `colima/rockbox-99c/frame-0012.png` | USB plug; battery animating, not a full cell |
| Rockbox 100 % | `100 %, full` | `colima/rockbox-100c/frame-0012.png` | USB plug; fuller static cell, still short of Rockbox 100 % |

Stock Classic status-bar fill still jumps to a full cell on a cable. The idle
Charging graphic at 99 % later showed a partial fill (`frame-0047.png`); the
title stayed Charging. Rockbox percent still follows its own 3700–4200 mV
charge table, so HAL 4011 mV is not Rockbox 100 %.

## Camera

- `cam-y2-1600.png` at 16:00:24Z: Y2 awake on Connected, cable in, battery in
  the status bar. That panel is the deployed runner, not this uncommitted HAL.
  Classic not in the frame.
- `cam-y2-1603.png`, `cam-y2-1604.png`, `cam-y2-1612.png`, `cam-y2-1625.png`:
  player not in the camera frame. Classic side: `not tested on real hardware`.

## Live player

- ping `192.168.1.214` OK
- SSH `root@192.168.1.214` Permission denied (publickey,password)
- this Mac is `192.168.1.68`
- 16:25Z: `/Volumes/RYAN'S Y2` mounted again; camera did not show the player
- `/run/y2/power.json` unread

## Not verified

Iridium bolt under 100 % and plug at 100 % on the Y2 panel. Guest Charging
vs Charged on the Y2. Paired Classic observation. Deploy of this HAL.
