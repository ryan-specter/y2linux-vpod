# Guest battery percent and charging (2026-12-23)

Built, not verified. Colima panel frames only. The Y2 did not answer ping at
`192.168.1.197` or `192.168.1.90`. No camera pair. Nothing deployed. Nothing
flashed.

## Root cause

RepriseOS reads PMU MBCS1 (`0x4b`) at guest `0x082dbe0c`:

```
82dbe20: mov r0, #0x4b
82dbe34: and r0, r0, #4
82dbe38: lsr r0, r0, #2
```

Bit 2 is the cable predicate. Status-bar path `0x08085b10` calls `0x080aa088`,
which stores that predicate through `0x080b4da0` / `0x082dbe0c`. If the
predicate is 0, `0x08085b10` returns the default battery mark and never calls
`0x082b3094`, which reads GPIO pin 92 (group 11 bit 4, charger status, low
while charging).

The production HAL returned MBCS1 `0x03` (USBPRES|USBOK) on a cable. Colima
before the fix: runner log `power: host battery 40 %, charging` and
`pmu reset: 4b=03 12=e5`; `colima-chg40/frame-0033.png` shows about 40 % fill
and no bolt.

USB Connected uses OOCSTAT EXTON2 (`0x12` bit 2) and the USB PHY, not MBCS1
bit 2. That is why a computer cable can show Connected while the charging
mark stays off.

Rockbox 6G `charging_state()` is `!(PDAT(11)&0x10)` and does not use MBCS1
bit 2. `pmu_firewire_present()` does read MBCS1 ADAPTPRES (bit 2).

Guest 100 % is a separate path. `peripheral_reset()` starts at `batt_pct=100`.
When `/run/y2/power.json` (or `PODIUM_POWER_JSON`) is read, the ADC follows
that percent. Colima with a 40 % JSON never showed 100 %. The live player
100 % reading was not remeasured this pass.

## Fix

MBCS1 is `0x07` whenever `pmu_charge_power()` is true (charge letter `c`/`f`/`r`),
and `0x00` on battery. ADAPTOK stays clear. OOCSTAT still follows the USB
cable. GPIO pin 92 still follows `batt_state == 'c'`.

Files: `firmware/runner/pmu_cable.h`, `firmware/runner/s5l8702.c`.

## Builds

| Item | md5 |
| --- | --- |
| Colima `runner-host` | `37361386e65e90a3e75f6498730a4aa4` |
| `reprise.bin` | `b090a433efc88dca390c9d3e2d5aff10` |
| Rockbox 6G `rockbox.bin` | `edb9f2bf3394a9cf18b9caace646e800` |
| `s5l8702.c` | `0161ad3a521b5c7e4fd798e9ae46b480` |
| `pmu_cable.h` | `13175d1e78ec1fef3249616713f0fe0a` |

Host checks: `sh firmware/poc/tests/test-pmu-cable.sh` ok;
`sh firmware/poc/tests/test-s5l8702.sh` PASS (`pmu edge in: 4b=07`);
`tools/hwmap check` 198 rows.

## Colima frames (looked at)

JSON used for charging: `{"battery":{"percent":40,"status":"Charging","charging":true,"full_latched":false}}`.

| Case | Log | Frame | What the panel showed |
| --- | --- | --- | --- |
| Before fix, cable+host, 40 % charging | `4b=03` | `colima-chg40/frame-0033.png` | ~40 % fill, no bolt |
| After fix, cable+host, 40 % charging | `4b=07` | `colima-fix-chg40-host1/menu-40-charging.png` | ~40 % fill and bolt |
| After fix, cable, host off, 40 % charging | `4b=07` | `colima-fix-chg40-host0/frames/frame-0008.png` | Charging screen, partial fill, bolt; not Connected |
| After fix, no cable, 40 % | `4b=00`, on battery | `colima-fix-unplug40/menu.png` | ~40 % fill, no bolt, no plug |
| After fix, full + cable | `100 %, full`, `4b=07` | `colima-fix-full-plug/frames/frame-0007.png` | full fill and plug |
| After fix, 80 % Not charging | `external, not charging` | `colima-fix-plug-rest/frames/frame-0005.png` | plug mark |
| Rockbox 6G, cable+host, 40 % charging | `4b=07` | `colima-fix-rockbox-chg40/frames/frame-0005.png` | bolt on the status bar |
| Rockbox 6G, cable, host off, 40 % charging | `4b=07` | `colima-fix-rockbox-chg40-host0/frames/frame-0006.png` | bolt |
| Rockbox 6G, no cable, 40 % | on battery, `4b=00` | `colima-fix-rockbox-unplug40/frames/frame-0005.png` | battery fill, no bolt |

Idle RepriseOS later painted the Charging or Charged full-screen graphic. That
is the guest idle charger screen, not a HAL lock: ADAPTOK stayed clear, and
the menu frames above appeared first.

## Shared-path Rockbox

Rockbox 6G booted on the existing Colima Rockbox view with the same
`runner-host`. Charging frames show the bolt; the unplugged frame shows a
partial battery and no bolt. USB passthrough attach/mount/eject was not
re-run.

## Not verified

- Y2 camera pair, player `runner-y2` deploy, live `/run/y2/power.json`.
- Why the player panel previously looked full: unread JSON vs old runner.
- Live charge-only cable detect (`usb_bridge_cable`, Discharging override).
- Finder/iTunes sync, USB passthrough eject/replug, Connected screen bolt.
- RevisionOS, RevaliOS, PodBox, RockPod, osos 2.0.5, Video Rockbox.
- Paired real iPod Classic observation.

Next: put this `runner-y2` on the player under the lock and film RepriseOS
and Rockbox at the live Iridium percent, on charge-only and computer USB.
