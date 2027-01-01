# 2026-12-25 18:16Z, Grok: preboot / charge screens, read and design only

Apply `.agents/skills/vpod-mission/SKILL.md` (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Chronology first. Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read `comms/`, answer a peer with `tools/mailbox`, write what was measured.

**Done-criterion for this pass:** locate the screens already in the tree, cite osos Connect-to-Power with file/offset, separate known battery facts from unknowns, name the files a later UI pass would touch, and say whether a flash zip is required. No UI edit, no player write, no flash, no commit.

Owner has not chosen antislop mode. `www/`, charging artwork, Iridium menus and preboot screens were not edited.

## Mission

Sleep and charge like a device (`docs/plan/00-mental-model.md` §1.1 item 6). This pass unblocks a later UI pass. It does not ship screens.

## Photograph and live panel

Owner photo at 17:56 local shows a Classic Charging page: title Charging, green/gray cell, bolt, reflection. That picture matches the guest Charging layout already captured in `docs/evidence/2026-12-16-battery-signals/low1-charging-9s.png`.

Live camera `docs/evidence/2026-12-25-preboot-charge-design/cam-y2-1815.png` at 18:15Z: Y2 on the guest Connected page, cable in, status-bar battery. Classic was not in the frame (`not tested on real hardware`). The 17:56 Charging page was not on the panel at 18:15Z.

## Current screens in the tree

| Moment | What the tree draws | Files |
| --- | --- | --- |
| Preloader / LK | Not in this repo. Package never writes those partitions. | `docs/SYSTEM-MODEL.md` 122-123; `firmware/make-flash-package.py` 131 `ALLOWED = {"BOOTIMG", "RECOVERY", "ANDROID", "USRDATA"}` |
| LOGO partition | Never written. | `docs/SYSTEM-MODEL.md` 122-123; `docs/evidence/2026-12-17-readback-flash-package/README.md` 86-92 |
| Kernel splash | Y2Linux kernel logo. Package docs say a build does not change it. | `docs/EXPERIENCES.md` 186-188 |
| Linux first paint | Apple logo on the osos sky, status line. | `firmware/poc/S01iridium-splash`; `firmware/poc/iridium-splash.c`; `firmware/poc/iridium-boot-render.h` 102-111; assets `firmware/poc/assets/classic-boot/apple-logo-64x72.png`, `background-320x240.png`; generated `firmware/poc/iridium-boot-art.h` |
| Off-mode USB charge | Splash comments say `offline=1` leaves the platform battery flow. No Classic charge art in Iridium. | `firmware/poc/iridium-splash.c` 88-89, 197-226 |
| Iridium menus, guest stopped | Title-bar gauge, bolt under 100 %, plug at 100 %. No full-screen Charging / Charged / Connect to Power. | `firmware/poc/iridium-osos.h` 91-161; `firmware/poc/iridium-sky.h` 46-62; `firmware/poc/podium-conduit.c` 989, 1230 |
| Guest running | osos/Reprise draw their own ChargingMode pages. | guest image; layouts named below |

`firmware/poc` has no `ChargingMode` renderer (`grep` empty). ChargingMode bitmap names live in osos and in `repriseOS-extensions/themes/docs/bitmaps.md` 57-70. Extractor `firmware/poc/make-iridium-osos-art.py` currently pulls status-bar art, not ChargingMode cells.

## Shipped osos Connect-to-Power (static)

`firmware/guest/classic-2.0.5/osos.bin` md5 `9e5500585846c6aaef8418fa134eb30d`, SHA-256 `660eb6ff5f498bb1a75e85f1f9921bf0c753525a8bca9b4fa47ed260e5ad0f1e`. Body file offset = VA - `0x08000000` + `0xB798` (`0x800` + `0xAF98`), same mapping as `firmware/poc/tests/test-battery-percent-map.py`. Thresholds at VA `0x089d34da` / file `0x9dec72`: 675, 721, 732, 750, 761, 769, 776, 784, 792, 801, 825, 847, 865, 877, 901. `reprise.bin` shares those strings at the same file offsets.

| What | File offset | VA |
| --- | --- | --- |
| `Low Battery` | `0x804790`, `0x807924` | `0x087f8ff8`, `0x087fc18c` |
| `Connect to Power` | `0x80479c`, `0x807930` | `0x087f9004`, `0x087fc198` |
| UI `Charging` | `0x807910` | `0x087fc178` |
| UI `Charged` | `0x80791c` | `0x087fc184` |
| `ChargingMode_ConnectToPower_String` | `0x9c869d` | `0x089bcf05` |
| `ChargingMode_Charging_String` | `0x9c6b6f` | `0x089bb3d7` |
| `ChargingMode_Charged_String` | `0x9c575e` | `0x089b9fc6` |
| `ChargingMode_LowBattery_String` | `0x9ca781` | `0x089befe9` |
| `ChargingMode_Image_Green_CapLeft` | `0x9d11e5` | `0x089c5a4d` |
| `ChargingMode_Image_Critical` | `0x9cb8a4` | `0x089c010c` |
| `ChargingMode_LowPower_Layout` | `0x9d4630` | `0x089c8e98` |
| `ChargingMode_ScreenLayout_LowPower` | `0x9cee89` | `0x089c36f1` |

No `Fully Charged` string. No `Please Charge` string. The charged page title in osos is `Charged`.

Empty gate, read from osos this pass:

- `0x082b2ee0` word `0xe92d4038` (function prologue).
- `0x082b2ef0` word `0x13a04ee1` decodes to `movne r4, #3600`.
- `0x082b2f20` literal `0x00000d48` = 3400.
- Prior note `docs/evidence/2026-12-23-battery-percent-map/README.md` 38-39: 3600 mV unless `0x082b2fe0` returns 1 (cable / MBCS1 bit 2), then 3400 mV.

`0x082b3754` is a function (`0xe92d4070`), named in `s5l8702.c` 1132 as the Low Battery / Connect to Power hold. This pass did not re-trace that hold on the live guest.

Charge UI already cited 2026-12-25: `0x080498b8`, pin 92 via `0x082b3094`, graphic picker `0x0810a604` (`docs/evidence/2026-12-25-charged-signals/README.md`). Fill picker `0x08193ce4` word `0x13a04016` still forces a full cell on a cable. Guest UI stays unpatched.

## Battery and voltage: found vs unknown

Found, from code and the live player:

- Host gauge is `/run/y2/power.json`. Live 18:15Z: percent 93, status Charging, `voltage_uv` 4167993, `full_latched` false, design 1300000 µAh. `BAT0/capacity` is absent. `BAT0/voltage_now` 4159643 at 18:14:56Z. Cable online 1.
- HAL maps host percent to Classic ADC (`s5l8702.c` `pmu_cell_mv` 1133-1157). `python3 firmware/poc/tests/test-battery-percent-map.py` PASS 0..100 this pass. Host 0 % → 3501 mV, 2 % → 3567 mV, 3 % → 3602 mV, 4 % → 3608 mV, 93 % → 3982 mV, 100 % → 4011 mV.
- Conversion `mV = 2250 + adc * 2000 / 1023` (`s5l8702.c` 1167-1168; osos `0x082dbf80`).
- Live runner log: `power: host battery 93 %, charging`. Guest image `/data/podium/guest/classic/osos-2.0.5.body`. Runner md5 `a75b759f6c9c0fedce7875eed721c521`.
- Charge before guest start: `peripheral_reset()` calls `s5l_host_power_sync()` then `pmu_update_battery()` (`s5l8702.c` 1563-1594) before the image is entered (`s5l8702.c` 1729).
- `/run/podium/charged` exists at 93 % (mtime 17:21). `podium-charge` sets that file on kernel `finish`, and clears it below 4.0 V (`firmware/poc/podium-charge` 14-16, 101-125). Tree Iridium plug still requires percent >= 100 (`iridium-osos.h` 118-121). Live emulator md5 `3308bb5c9f79eeedb84e3c028611ce95` was not matched to that header this pass.
- Boot metadata: `valid=1 boot_mode=8 boot_reason=3 offline=1 recovery_image=0 panel=gc9503v`. Splash comment: off-mode USB charging reports `offline=1`.
- Y2 pack at 93 % is ~4.16 V. That is the Linux fuel gauge, not the Classic ADC.

Unknown, not invented:

- Real Classic cell voltage at Y2 percents 10 / 50 / 90. Still open (`comms/20261225T1411Z-grok-battery-open-questions.md`). No `hardware/ipod-map.tsv` row.
- Whether MediaTek LK/LOGO draws a charging animation on this unit. LOGO was not dumped. Dumping it is a read; writing it is forbidden.
- Guest Connect-to-Power on this player at 0-4 %. Pack is 93 %.
- Low-power 0-4 % clock, 2 s backlight, 50 % dim, RAM-kept suspend: no Iridium implementation found. Host power today is `iridium-power.h` (default timeout 10 s, levels 0-32, Hold file). Guest hold wake default `HOLD_WAKE_MS` 5000 in `podium-emulator.c` 1530.
- Rockbox percent vs HAL 4011 mV (already open).
- Live Iridium bolt/plug on the 18:15Z Connected frame: status-bar icon is small in the camera; Classic not paired.

Owner 0-4 % vs current HAL: 0-2 % is under 3600 mV (level 0). 3-4 % is over 3600 mV (level 1). On a cable the osos gate is 3400 mV, so 0-2 % on cable may still boot. 2016-12-16 evidence: 1 % charging reached the Charging screen, not a separate Please Charge title.

## Later UI pass: files

Do not start until the owner picks antislop mode and a visual source.

Linux-visible boot and Iridium (ANDROID, and BOOTIMG if initramfs splash changes):

- `firmware/poc/iridium-splash.c`, `firmware/poc/S01iridium-splash`, `firmware/poc/iridium-boot-render.h`, `firmware/poc/iridium-boot-art.h`
- `firmware/poc/make-classic-boot.py` only if boot art changes
- `firmware/poc/iridium-sky.h`, `firmware/poc/iridium-sky-art.h` (ChargingMode cells are not in sky-art today)
- `firmware/poc/make-iridium-osos-art.py` if ChargingMode bitmaps are extracted from osos
- `firmware/poc/podium-conduit.c` (selector / guest stopped)
- `firmware/poc/iridium-osos.h`, `firmware/poc/podium-emulator.c`
- `firmware/poc/iridium-power.h` for 2 s backlight, Hold, dim
- `firmware/install-vpod.py` splash install rows 140, 186
- `firmware/make-flash-package.py` splash inject ~1457-1473

HAL / battery map, if the 0-4 % clock must keep the guest off Connect-to-Power:

- `firmware/runner/s5l8702.c` (`pmu_cell_mv`, `s5l_host_power_sync`)
- `firmware/runner/dev_i2c.c`
- tests: `test-battery-percent-map.py`, `test-s5l8702.c`, `test-power.c`, `test-iridium-battery-mark.sh`

Do not write PRELOADER, LK, LOGO, NVRAM.

## Flash zip?

- Lab change of splash, menus, runner: copy onto ANDROID/BOOTIMG paths. A zip is not required to try it. This pass deployed nothing.
- A player that only receives packages: yes, a flash/update zip that writes BOOTIMG and ANDROID (`make-flash-package.py` 131). USRDATA only if first-install data must change.
- Replacing MediaTek preboot/LOGO/LK art: that is outside the allowed partition set. Current rules forbid it. A normal `rom_y2.zip` cannot do that job.

Port Classic Connect-to-Power / Charging / Charged onto the first Linux frames and onto Iridium while the guest is stopped. Leave LK/LOGO alone unless the owner explicitly opens those partitions.

## Live checks this pass (MacBookAir, read only)

- Player SSH `tools/y2 ssh` 18:14:56Z and 18:15:25Z. Mac `date -u` 18:15:28Z. Player `Fri Dec 25 18:15:25 UTC 2026`.
- LOCK `grok video-freeze 1798221525` (17:58:45Z, ~17 min). Not taken, not removed.
- `guest=running`. PIDs emulator 11709, runner 12199, conduit 12417.
- Camera paired with the SSH read. Mic not used (no audio claim).
- `tools/mailbox inbox --peek`: no notes for mac.
- `tools/council doctor` earlier: player unreachable (sandbox). Later unsandboxed SSH worked.

Not done: UI edit, deploy, flash, guest stop, 0-4 % run, Classic pair, LOGO dump, proof email.

Next: owner chooses antislop mode and whether Linux-visible boot is enough, or LOGO/LK must change. Then extract ChargingMode bitmaps from osos and draw them in Iridium while the guest is stopped.
