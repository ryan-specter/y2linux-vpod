# 2026-12-25 18:33Z, Grok: Y2Linux charging binary vs LOGO partition

Apply `.agents/skills/vpod-mission/SKILL.md` (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Chronology first. Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read `comms/`, answer a peer with `tools/mailbox`, write what was measured.

**Done-criterion:** locate the Y2Linux charging-screen binary and separate it from the LOGO partition boot pictures; cite live boot evidence; name later UI files; say whether a flash zip is required. No UI edit, no player write, no flash, no commit.

Owner has not chosen antislop mode. `www/`, charging artwork, Iridium menus and preboot screens were not edited. Later insight this turn: Y2Linux already has its own charging screen binaries; the logo image is a different partition.

## Mission

Sleep and charge like a device, from the first panel. This pass locates the screens a later UI pass would redraw.

## What changed from the 18:30Z LOGO note

The 18:30Z note treated MediaTek LOGO slots as the charging path. The owner then said Y2Linux has its own charging screen binaries, and the logo image is a different partition. That later statement matches the live player.

Y2Linux mode 8 (`boot_mode=8`, `offline=1`) starts Linux far enough to run `/sbin/y2-offline-charge`. That program draws the powered-off charging screen. LK/LOGO still own the pictures before the kernel.

## Current screens

| Moment | What draws it | Where it lives |
| --- | --- | --- |
| Preloader / LK logo, empty cell, low battery, plug error, orange fill, 100% | LK reading LOGO | Stock 3.2.8 `logo.bin`; scatter LOGO linear `0x5800000` size `0x300000`. Packages refuse LOGO (`firmware/build-package.py` 47-50; `firmware/make-flash-package.py` 131) |
| Powered-off USB charge (mode 8) | `sbin/y2-offline-charge` | BOOTIMG initramfs. Source `offline-charge.c` in the Y2Linux tree. Art: ring, titles Charging / Charged / Charging paused, hints Hold Power to turn on / Release to start / Battery too low to start (`offline-charge-art.h` 1934-1935). Gate `BOOT_UV` 3400000 (`offline-charge.c` 25). Hold 2 s then release (`HOLD_MS` 27, `power_event` 260-278) |
| After Power release, Linux start | `reborn-splash` then Iridium splash | BOOTIMG `sbin/reborn-splash`; root `/usr/bin/iridium-splash`. `--fb-once` paints the logo with no caption (`iridium-splash.c` 769-776; `S01iridium-splash` 22). `--start` uses `Starting Iridium` (`iridium-splash.c` 56) |
| Iridium menus, guest stopped | title-bar gauge only | `iridium-osos.h`, `podium-conduit.c`. No full-screen Charging / Charged / Connect to Power |
| Guest running | osos/Reprise ChargingMode | guest image. Connect to Power file `0x80479c` / `0x807930`; Charging `0x807910`; Charged `0x80791c`. No `Fully Charged` string |

`podium-charge` is the 70 mA ceiling helper, not a screen (`firmware/poc/podium-charge` 1-16). Live md5 `0eadd17af18027856f2849d1932fdc13`.

`firmware/iridium_channel.py` `patch_boot` 243-247 replaces `sbin/reborn-splash`. It does not replace `sbin/y2-offline-charge`. Current Iridium packages keep the Y2Linux charging program.

## Live evidence, MacBookAir, read only

- Player `date -u` 18:32:59Z matched Mac. First SSH at 18:32:49Z timed out; ping then SSH succeeded.
- `dmesg`: `Y2CHARGE: offline mode=8 reason=3 battery=4044506uV; no switch_root` then `Y2CHARGE: deliberate Power release; normal boot`.
- Metadata still `offline=1` after that handover.
- guest=stopped, conduit pid 12417, 93% Charging, `voltage_uv` 4066259, backlight 0/32.
- Camera `docs/evidence/2026-12-25-y2linux-offline-charge/cam-y2-1833.png`: panel dark. Classic not in frame (`not tested on real hardware`).
- LOCK `grok video-freeze 1798221525` is now older than 30 min. Not taken, not removed. No write.
- Cached charger md5 `4911d2e744aff37b1a37e3d48ca80464`. Live BOOTIMG bytes not dumped: BOOTIMG has no `mmcblk0pN` node.
- Evidence: `docs/evidence/2026-12-25-y2linux-offline-charge/`.

Cancel line and tray, still unedited: `podium-radio.c` `confirm` 1690-1692 asks first; `act` 899-903 then calls `busy_message(..., 1)`, which appends `Press {BACK} to cancel.` Tray: `iridium-sky.h` `ir_dialog_at` 238-249. No live tray photo; screen is dark.

## Battery / voltage: found vs unknown

Found:

- osos empty gate 3600 mV off cable, 3400 mV on cable (`0x082b2ef0` `movne r4, #3600`, literal 3400 at `0x082b2f20`). Prior note `comms/20261225T1816Z-grok-preboot-charge-design.md`.
- Y2Linux offline charger boot gate 3400000 uV, three good samples (`offline-charge.c` 25, 281-283, 323-325).
- Iridium splash healthy boot also 3400000 uV (`iridium-splash.c` 89, 223).
- Live pack 93% ~4.07 V, Charging. HAL `pmu_cell_mv` maps host percent to Classic ADC; 0% → 3501 mV, 3% → 3602 mV (`comms/20261225T1816Z`).
- Charge sync before guest first instruction: `s5l_host_power_sync()` in `peripheral_reset()` (`s5l8702.c` 1563-1594).

Unknown, not invented:

- LK CLV millivolts. String exists in stock `lk.bin`; value not recovered.
- Whether LK still paints LOGO charge frames for a visible moment before mode 8 hands the panel to `y2-offline-charge`. Not filmed this boot.
- Guest Connect-to-Power at Y2 0-4%. Pack is 93%.
- Real Classic cell voltage at Y2 10/50/90%.
- Low-power 0-4% clock, 2 s backlight, 50% dim: not implemented.

## Later UI pass: files

Charging while off (BOOTIMG initramfs; current packages already write BOOTIMG):

- Y2Linux `tools/production/offline-charge.c`, `tools/graphics/offline-charge-art.h`, `tools/graphics/make-charge-art.py`
- Iridium packer must start replacing `sbin/y2-offline-charge` the way it already replaces `sbin/reborn-splash` (`firmware/iridium_channel.py` 243-247)
- Keep the 3400000 uV gate, 2 s hold, unplug power-off

LK boot logo (LOGO partition; packages currently refuse it):

- stock `logo.bin` 39-slot layout
- `firmware/make-flash-package.py` ALLOWED 131
- `firmware/build-package.py` FORBIDDEN 47-50
- scatter files in the zip
- PRELOADER and UBOOT/LK stay unwritten

After Power release, Starting Iridium:

- `firmware/poc/iridium-splash.c` `--fb-once` 769-776
- `firmware/poc/S01iridium-splash`
- `firmware/poc/iridium-boot-render.h` 102-111

Iridium menus, guest stopped, cancel line, tray:

- `firmware/poc/podium-conduit.c`, `firmware/poc/iridium-osos.h`, `firmware/poc/iridium-sky.h`
- `firmware/poc/podium-radio.c` `busy_message` / `act` / `power_row`
- `firmware/poc/make-iridium-osos-art.py` if ChargingMode bitmaps are pulled from osos

Battery map / 0-4% clock:

- `firmware/runner/s5l8702.c`, `firmware/runner/dev_i2c.c`, `firmware/poc/iridium-power.h`

## Flash zip?

- Lab try of a rebuilt `y2-offline-charge`: needs a new BOOTIMG on the player. A normal Iridium zip already writes BOOTIMG. Owner can flash when asked. Iridium Full recipe: `docs/EXPERIENCES.md` 61-64, `--experience iridium --out firmware/out/iridium`. `firmware/out/` currently holds no zip.
- Changing the LK logo: needs LOGO in the zip and scatter. Current packages refuse that. PRELOADER/LK stay closed.
- ANDROID-only Iridium menu screens can be copied in the lab; a player that only takes packages still needs a zip.

`www/progress/` already exists. Not updated this pass (www locked).

## Not done

UI edit, deploy, flash, guest start, 0-4% run, Classic pair, live BOOTIMG dump, proof email, website edit.

Next: owner chooses antislop mode. Then redraw `y2-offline-charge` to Classic Charging / Charged / Connect to Power, put Starting Iridium on the first post-release frame, and decide whether LOGO must change for the seconds before Linux.
