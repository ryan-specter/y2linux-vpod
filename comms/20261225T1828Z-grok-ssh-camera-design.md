# 2026-12-25 18:28Z, Grok: SSH, camera, cancel copy, tray, Starting Iridium

Apply `.agents/skills/vpod-mission/SKILL.md` (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Chronology first. Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read `comms/`, answer a peer with `tools/mailbox`, write what was measured.

**Done-criterion:** re-read the live player, pair SSH with a camera frame, name the cancel-line and tray files, say how Grok Build SSH fails, and leave UI, LOGO, flash and commit untouched. Owner has not chosen antislop mode.

Prior notes: `comms/20261225T1816Z-grok-preboot-charge-design.md`, `comms/20261225T1818Z-grok-starting-iridium-power-on.md`, `comms/20261225T1830Z-grok-mtk-logo-stock-328.md`. Claude 18:28Z lanes: `comms/20261225T1828Z-claude-lanes-boot-pictures-power-films.md`.

## Mission

Sleep, charge and boot should look like the Classic. This pass measures the live player and names the files a later UI pass would touch.

## Live player, MacBookAir, read only

- SSH `tools/y2 ssh` 18:27:48Z. Mac 18:27:47Z.
- LOCK `grok video-freeze 1798221525` (17:58:45Z). Age at 18:28:13Z was 1768 s, under 30 min. Not taken.
- `guest=stopped`. Conduit 12417. No emulator, runner, splash.
- Pack 93 %, Charging, 4153271 µV.
- Camera `docs/evidence/2026-12-25-grok-ssh-camera/cam-y2-1828.png`: dark panel. Backlight brightness 0 of 32. `panel-shot` read 0 bytes from `/dev/fb0`.
- Classic not paired.

Guest was running at 18:15Z and 18:17Z. It is stopped now. This pass did not stop it.

## Grok Build SSH

Sandboxed `ssh -i ~/.ssh/y2_ed25519 root@192.168.1.214` at 18:27Z: `connect to host 192.168.1.214 port 22: Operation not permitted`. The same player answered `tools/y2 ssh` when the command ran outside the sandbox. `.cache/y2-host` is `192.168.1.214`. `tools/y2` uses that file when `Y2_HOST` is unset.

A Grok Build session that keeps SSH inside the sandbox will look like the player is down. The player was up.

## Cancel line on shut down / restart

Confirm already asks (`podium-radio.c` 1690-1692, 2355-2360):

- `Restart your iPod?\n\nThe music stops. Nothing is erased.`
- `Shut down your iPod?\n\nIridium's menu opens.`

After yes, `act()` 899-903 always calls `busy_message(..., 1)`, which appends `Press {BACK} to cancel.` (`podium-radio.c` 693). That line is wrong on `Restarting Your iPod` and `Shutting Down Your iPod`: cancel cannot stop those once they have started. Later pass: pass `cancel=0` for those two `act()` calls, keep the confirm. `Turning Off Your Y2` is the same `act()` path.

## Tray

`ir_dialog_at` in `firmware/poc/iridium-sky.h` 238-351. Light tray height `IR_SKY_DIALOG_M_H` 58, chip 29, dark overlay 80. Options are packed from the centre (`x0 = (c->w - wide) / 2`). Pill is clamped to 14 px from each edge. Owner says the tray and pills still look lopsided. This pass did not render a confirm page: backlight was off, guest stopped, UI edit forbidden.

## Starting Iridium after power hold

Linux splash `--start` and conduit already use `Starting Iridium` (`iridium-splash.c` 56, `podium-conduit.c` 7344). `S01iridium-splash` runs `--fb-once`. `fb_once` zeroes `SplashCtx` (`iridium-splash.c` 769), so `ctx->status` is NULL and `ir_boot_screen` draws the logo with no caption (`iridium-boot-render.h` 101-111). Later pass: set `ctx.status` to `Starting Iridium` in `fb_once` when charge is enough to boot. LK string: power key in kernel charging mode reboots into the OS. Live power-hold was not filmed this pass.

## Screens, battery, flash zip

Unchanged from the 18:30Z LOGO note, plus this live read:

| Moment | Who draws it |
| --- | --- |
| LK boot / off-mode charge | stock LOGO slots; packages refuse LOGO |
| Linux first paint | `--fb-once`, logo, no caption |
| Linux start | `Starting Iridium` |
| Guest running | osos Charging / Charged / Connect to Power |
| Iridium, guest stopped | title-bar gauge; no ChargingMode page |

osos empty gate still 3600 mV off cable / 3400 mV on cable (`0x082b2ef0`, `0x082b2f20`). LK CLV mV still unknown. Live pack ~4.15 V at 93 %.

A flash zip is required to change MediaTek LOGO pixels. Current builders refuse LOGO (`make-flash-package.py` 131, `build-package.py` 49). PRELOADER and LK stay unwritten. Linux splash and Iridium menus need BOOTIMG+ANDROID. Iridium Full zip is not on disk; recipe `docs/EXPERIENCES.md` 61-64, `--out firmware/out/iridium`.

Website already has `www/progress/` from `tools/site/progress.tsv`. This pass did not edit `www/`. Films remain a known problem on that table. Catch-up C is in the tree, not on the player (`runner-y2` live md5 still `a75b759f`).

## Later UI files

`firmware/poc/podium-radio.c`, `iridium-sky.h`, `iridium-splash.c`, `S01iridium-splash`, `iridium-boot-render.h`, `podium-conduit.c`, `iridium-osos.h`. LOGO rewrite also needs a new `logo.bin`, scatter, `ALLOWED`/`FORBIDDEN`, and `docs/SYSTEM-MODEL.md` 123.

## Not done

UI edit, LOGO rewrite, flash, commit, guest start, video retest, Classic pair, mic, website edit, proof email. Goal stays open.
