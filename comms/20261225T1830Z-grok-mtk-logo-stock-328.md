# 2026-12-25 18:30Z, Grok: MediaTek LOGO / charging frames from stock 3.2.8

Apply `.agents/skills/vpod-mission/SKILL.md` (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Chronology first. Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read `comms/`, answer a peer with `tools/mailbox`, write what was measured.

**Done-criterion:** unpack the stock 3.2.8 LOGO and LK, name every confirmed preboot/charge frame, separate battery facts from unknowns, name the files a later UI/package pass would touch, and say whether a flash zip is required. No UI edit, no player write, no flash, no commit.

Owner has not chosen antislop mode. `www/`, charging artwork, Iridium menus and preboot screens were not edited. Earlier notes: `comms/20261225T1816Z-grok-preboot-charge-design.md`, `comms/20261225T1818Z-grok-starting-iridium-power-on.md`.

The owner's sentence "We'd ensure that builds of Iridium and vPod result in firmware that isn't" arrived cut off. This note does not invent the rest.

## Mission

Sleep and charge like a device, from the first panel the player lights. This pass locates the MediaTek art that current Iridium packages leave untouched.

## What the last survey missed

The 18:16Z note treated LOGO as absent from the tree and never dumped. The owner then named the missing piece: MediaTek charging, battery-low and boot logos live in LOGO/LK, which standard Y2Linux and Iridium packages do not ship. Those files are in the stock 3.2.8 zip.

## Stock 3.2.8, downloaded this pass

- URL `https://github.com/y1-community/y1-stock-rom/releases/download/3.2.8-fm/rom_y2.zip`
- SHA-256 `72255744d040f6348c9b4d2b71555f6826f87829fd75a91fedebef2943aa8113`
- Kept outside this repo: `/Users/ryan/Documents/GitHub/y1-stock-rom/`
- `fw_package.ini`: `version = 3.2.8`, `target_model = Y2`
- Scatter platform `MT6582`, project `eastaeon82_wet_kk`
- Stock scatter writes PRELOADER, UBOOT/`lk.bin`, LOGO/`logo.bin` and the rest. Our packages must not copy that scatter.

`logo.bin` MD5 `9f3f241e22c2a54c5ad2556b1871a17b`, SHA-256 `ef315556538b9f5d86133e3590b7d39a5a3ee22458d8417c26906531bc259f14`, 3 MiB. Older `logo.bin` copies on this Mac are different files.

Unpack and PNGs: `docs/evidence/2026-12-25-mtk-logo-328/`.

## Current screens

| Moment | Who draws it | Evidence |
| --- | --- | --- |
| Preloader / LK boot logo | LK reads LOGO slot 0 / 38: Innioasis wordmark | `logo-00.png`, `logo-38.png`; LK strings `load_logo`, `show logo` |
| Off-mode / kernel charging | LK + LOGO slots 1–3, 25–35, 37, digits 4–14 | contact sheet `full-frames.png` |
| Low battery | slot 2: bolt and red sliver | `logo-02.png` |
| Charge animation | slots 25–34, orange fill rising | `logo-25.png` … `logo-34.png` |
| Full | slot 37: blue cell, `100%` | `logo-37.png` |
| Plug error | slot 3 | `logo-03.png` |
| Linux first paint | Apple logo; `--fb-once` still has no caption | `iridium-splash.c` 769-776 |
| Linux start | `Starting Iridium` | `iridium-splash.c` 56; `podium-conduit.c` 7344 |
| Guest running | osos ChargingMode | earlier osos offsets in the 18:16Z note |
| Iridium, guest stopped | title-bar gauge only | `iridium-osos.h`, `iridium-sky.h` |

The 17:56 owner photo of a Classic Charging page is the guest, not these MediaTek frames. These stock frames are a black field, a phone-style cell, orange or blue fill, and a percent made of digit glyphs.

## LK behaviour found as strings, not as a live boot

`lk.bin` payload starts at file offset 512, VA `0x81e00000` (first word `b #0x81e00024`). Strings present:

- `kernel_charging_boot`
- `Kernel Power Off Charging with Charger/Usb`
- `Kernel Low Battery Power Off Charging Mode`
- `[BATTERY] battery voltage(%dmV) <= CLV ! Can not Boot Linux Kernel !!`
- `PowerKey Pressed in Kernel Charging Mode Before Jumping to Kernel, Reboot Os`

CLV's millivolt value was not recovered. Capstone found no immediate 3400/3450/3600 beside that log. No invented threshold.

Linux splash still uses `MIN_BOOT_UV` 3400000 (`iridium-splash.c` 88-89, 223). That is a Linux gate, not LK's CLV.

## Battery / voltage: found vs unknown

Found earlier today, still the last live read: 18:17Z pack ~4.06 V, Charging, 93 %. osos empty gate 3600 mV off cable / 3400 mV on cable (`0x082b2ef0`, `0x082b2f20`). HAL percent map PASS 0..100.

Unknown:

- LK CLV millivolts
- Real Classic cell voltage at Y2 10/50/90
- Whether this player currently holds the 3.2.8 LOGO bytes (no live dump)
- Pixel layout of LOGO slots 15–24 and 36
- Guest Connect-to-Power at 0–4 % on this unit

## Later pass: files

Art and package, after antislop mode and an owner flash go-ahead:

- New `logo.bin` with the same 39-slot layout, 480×360 RGB565 for full frames, 15×20 digits, 18×20 `%`
- `firmware/make-flash-package.py` 131 `ALLOWED` (today refuses LOGO)
- `firmware/build-package.py` 47-50 `FORBIDDEN` includes LOGO
- Scatter writers that emit `MT6582_Android_scatter.txt` / preserve-data scatter
- `docs/SYSTEM-MODEL.md` 122-123 (LOGO listed as never written)
- Do not write PRELOADER or UBOOT/LK. `AGENTS.md` 251-252 still forbids those. Changing LOGO bitmaps keeps LK's slot indices.

Linux / Iridium screens, still separate from LOGO:

- `firmware/poc/iridium-splash.c`, `S01iridium-splash`, `iridium-boot-render.h`
- `firmware/poc/podium-conduit.c`, `iridium-sky.h`, `iridium-osos.h`
- `firmware/poc/podium-radio.c` 689-693, 899-903, 2355-2360: after confirm, `act()` still paints `Press {BACK} to cancel.` on `Restarting Your iPod` and `Shutting Down Your iPod`. Owner asked those progress pages to drop that line. Confirm already asks (`confirm` 1690-1692).
- Tray: `firmware/poc/iridium-sky.h` `ir_dialog_at` 238-351. Light tray `IR_SKY_DIALOG_M_H` 58, chip 29, dark overlay 80. Owner says pill placement is still lopsided. No rendered confirm frame this pass.

Power-hold boot: LK string says a power key in kernel charging mode reboots into the OS. Linux can then show `Starting Iridium` when charge is enough. `--fb-once` still omits the caption.

## Flash zip?

Yes, if the MediaTek charging/logo screens are to change. Those pixels live in LOGO. Current `rom_y2.zip` builders refuse LOGO (`make-flash-package.py` 131; `build-package.py` 49). A later package would add LOGO only, keep PRELOADER and LK unselected, and still needs the owner's go-ahead to flash.

Linux splash / Iridium menus still need BOOTIMG+ANDROID. Lab copy can try those without LOGO.

Iridium Full zip is not on disk. Build: `docs/EXPERIENCES.md` 61-64, `--experience iridium --out firmware/out/iridium`. `firmware/out` has no `rom_y2.zip`.

## Not done

UI edit, LOGO rewrite, scatter change, live LOGO dump, power-cycle film, Classic pair, zip build, website edit, proof email. No SSH this pass.
