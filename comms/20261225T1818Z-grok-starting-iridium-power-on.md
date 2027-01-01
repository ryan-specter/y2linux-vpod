# 2026-12-25 18:18Z, Grok: power-on can read Starting Iridium

Apply `.agents/skills/vpod-mission/SKILL.md` (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Chronology first. Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read `comms/`, answer a peer with `tools/mailbox`, write what was measured.

**Done-criterion:** record what the tree already paints after power-on, whether that line is `Starting Iridium`, the charge gate already in splash, the files a later UI pass would touch, and whether a flash zip is required. No UI edit, no player write, no flash, no commit.

Owner has not chosen antislop mode. Preboot screens, charging artwork, Iridium menus and `www/` were not edited. Earlier survey: `comms/20261225T1816Z-grok-preboot-charge-design.md`.

## Owner line

When the power button has been held and let go, the screen can read `Starting Iridium`, matching the other Starting Iridium screen, if there is enough charge to start.

## What already says Starting Iridium

| Painter | Caption | Evidence |
| --- | --- | --- |
| `iridium-splash --start` | First status is `Starting Iridium` | `firmware/poc/iridium-splash.c` 56-62, 702; `test-splash-boot.sh` 24 |
| Conduit panel open | `ir_boot_screen(..., "Starting Iridium")` | `firmware/poc/podium-conduit.c` 7343-7345 |
| Boot renderer | Caption under the logo, Connected baseline | `firmware/poc/iridium-boot-render.h` 98-111 |
| Guest start | `Starting` + OS name, not `Starting Iridium` | `firmware/poc/podium-emulator.c` 5429, 5674 |
| `S01iridium-splash --fb-once` | Logo only. `fb_once` zeroes `SplashCtx`, so `ctx->status` is NULL and `ir_boot_screen` draws no caption | `iridium-splash.c` 769-776; `iridium-boot-render.h` 105-111; `S01iridium-splash` 22 |

`--fb-once` is the first userspace paint after kernel boot (`S01iridium-splash` 1-8). That frame does not yet match the later `Starting Iridium` screen.

Power while Linux is already up is Hold, not boot. A long press is the platform reset and does not arrive as guest policy (`podium-emulator.c` 2747-2748). Home > Power Off Y2 paints `Turning Off Your Y2` (`podium-conduit.c` 5112-5116). The next hold-and-release is a cold boot through LK, kernel, then the splash path above.

## Charge gate already in splash

`MIN_BOOT_UV` is `3400000` (`iridium-splash.c` 88-89). `--quiet-if-normal` also requires `valid=1`, `offline=0`, battery present (`197-226`). Off-mode USB charge reports `offline=1` and leaves the platform battery flow.

This pass did not measure the voltage at which LK refuses to boot. No invented percent.

Live 18:17Z: `voltage_uv` 4074389, `BAT0/voltage_now` 4056591, status Charging, percent 93. Above 3.4 V.

## Live panel

- Player `date -u` 18:17:11Z and 18:17:26Z. Mac 18:17:14Z / 18:17:26Z.
- Camera `docs/evidence/2026-12-25-preboot-charge-design/cam-y2-1818.png`: Apple logo, caption `Starting Iridium`. Classic not in frame.
- Same sitting, 18:15Z camera was guest Connected. Guest PIDs 11709 / 12199 / 12417 still listed at 18:17:26Z. Splash PID 24041 `iridium-splash` was also running. `/run/reborn-splash/phase` was `rc_readiness`, which is not in `PHASES[]`, so the caption stays `Starting Iridium`.
- `/usr/bin/iridium-splash` md5 `7f901a772847651ad8524e77883de85f` matches the tree binary. `/usr/libexec/reborn-splash` md5 `bfe8e3fde7f19eea74e42027aa84f391`.
- Boot metadata still `offline=1 boot_mode=8 boot_reason=3`.
- LOCK `grok video-freeze 1798221525` left alone. No power-cycle this pass, so hold-and-release boot was not filmed.

## Later UI pass

Keep the caption `Starting Iridium` on every healthy power-on paint, including `--fb-once`, when charge is enough to start. Below the start threshold, the later Connect to Power page replaces it.

Files:

- `firmware/poc/iridium-splash.c` (`fb_once` status, `PHASES`, `MIN_BOOT_UV`)
- `firmware/poc/S01iridium-splash`
- `firmware/poc/iridium-boot-render.h`
- `firmware/poc/podium-conduit.c` 7344
- `firmware/poc/tests/test-splash-boot.sh`
- `firmware/make-flash-package.py` splash inject (initramfs lives in BOOTIMG)
- `firmware/install-vpod.py` 140, 186

## Flash zip

Linux splash and conduit captions live in ANDROID, and initramfs splash in BOOTIMG. A packaged player needs a zip that writes those two. Lab copy can wait. LOGO/LK stay unwritten.

Iridium Full zip is not on disk: `firmware/out` has no `rom_y2.zip`. Build recipe: `docs/EXPERIENCES.md` 61-64, `--experience iridium --out firmware/out/iridium`. Ask the owner to flash only after that zip exists.

## Not done

UI edit, power-cycle film, Classic pair, zip build, website edit, proof email.
