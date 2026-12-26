# Desktop start, 2026-12-25

Owner 19:26Z: desktop mode no longer starts on the Y2.

## What failed

`/data/podium/logs/desktop.log`:

- 14:30:56 start (VNC on-demand), 14:31:13 `the X server did not start`
- 19:23:24 start (menu, after RepriseOS exited 0x0), 19:23:36 `the X server did not start`

`iridium-desktop` waits 50 × 0.2 s for `$ROOT/tmp/.X11-unix/X0` (`firmware/poc/iridium-desktop` lines 552–556). Conduit then logs `desktop returned (status 0x100)`.

dmesg for 19:23: Iridium pointer at uptime 35194.29; no Xorg modeset until panel reset at 35207.43, after the wait expired. Xorg stdout/stderr go to `/dev/null`; the log lives on the session tmpfs and is unmounted on failure.

## What starts now

Live hashes: `iridium-desktop` `54ab0c90`, `podium-conduit` `c6b6b7b1`. Xorg, Xvfb, and fbdev are present. No deploy.

Successful starts after 19:28Z: autologin mirror, guest then desktop, cache-drop cold start (socket at 19:37:27), VNC/`Xvfb` remote (19:39:57), owner password `iridium` (19:40:53 start, 19:40:55 `session on mirror`).

Camera: `cam-y2-1941-desktop.png` shows the desktop. Terminal: `terminal-1941.txt` at 19:41:32Z, Mac `date -u` the same second, `desktop=running`, Xorg pid 30546.

Classic: not in frame, not tested on real hardware.

## Not the start failure

- `dbus-daemon --system` runs in `bind_host` before `bind_desktop_ro`, so `/usr/share/dbus-1/system.conf` is missing until the later bind. The same error is in successful starts.
- Live `iridium-desktop-storage` `c066822e` is older than the tree `8b9d52a4`. Card is vfat read-only; session uses `/data/iridium/desktop`.
- `/home/iridium` is `root:root` (`Unable to create /home/iridium/.dbus`). Session still starts.
- Saved backlight level 3 and 20 s timeout dim the panel after start. That is not the 19:23 X wait.

## Not reproduced

The 14:30 and 19:23 X socket timeout did not recur. No code change.

## Fix & Live Verification (2026-12-25 19:53–19:58Z, M2)

### Root Causes Fixed in `firmware/poc/iridium-desktop`
1. **D-Bus ordering:** `bind_desktop_ro` now runs before `bind_host` (in both `run_session` and `install_firefox`) so `/usr/share/dbus-1/system.conf` is mounted before `dbus-daemon --system --fork` starts.
2. **User home permissions:** `ensure_user_home` ensures `/home/$user` (`.cache`, `.dbus`, `.config`, `.local`) inside `$ROOT` is owned by `$uid:$gid` before `su - $user`, eliminating Openbox, Fontconfig, D-Bus, and Rofi `Permission denied` errors.
3. **X server startup & failure diagnostics:** Cleaned stale `$ROOT/tmp/.X*-lock` and `$ROOT/tmp/.X11-unix/X$DISPLAY_NUM` before launch, recorded `xorg_pid`, increased poll ceiling to 20s (`100 * 0.2s`, needed when cold starts take ~8–10s) while checking `kill -0 $xorg_pid` for fast early-exit abort, saved `$ROOT/tmp/Xorg.log` / `Xorg.err` / `Xvfb.log` tails to `$LOG` before `unbind_host` unmounts `$ROOT/tmp`, and consolidated `cleanup_session` so early failures also restore `/dev/snd/*`, run `umount_vpod`, `unbind_host`, and `iridium-desktop-storage umount`.
4. **Live binary drift resolved:** Rebuilt `firmware/poc/iridium-pointer` (`d21353d4e73c2fd54b8236ceafbbb1cb`) and atomically deployed (keeping `.bak` backups on Y2):
   - `/usr/bin/iridium-desktop`: `dd3e60976e03ae160884827179c9bb37`
   - `/usr/bin/iridium-desktop-storage`: `8b9d52a4e7a922636354d8092e111327` (was stale `c066822e`)
   - `/usr/bin/iridium-pointer`: `d21353d4e73c2fd54b8236ceafbbb1cb` (was stale `331f0eb8`)

### Host & Live Verification Results
- Host stub test `sh firmware/poc/tests/test-desktop-startup.sh`: PASS (verified `bind_desktop_ro` before `dbus-daemon`, `/home/iridium` `1000:1000` ownership fix, stale `.X0-lock` cleanup, early Xorg exit detection <15s, `Xorg.log` tail saved before `unbind_host`, `umount_vpod` cleanup on failure, and clean normal exit).
- Existing card-write test `sh firmware/poc/tests/test-desktop-card-write.sh`: PASS.
- Live Y2 (`tools/y2 ssh`, under `/data/podium/LOCK` `teamwork-m2 desktop-fix 1798228363`, released after):
  - First start created 3072 MiB `/media/sd/.iridium/desktop-storage.img` via the updated `iridium-desktop-storage` write-window path and mounted it at `/data/iridium/desktop`.
  - Four consecutive live starts via `podium-conduit` (`next-mode` + `SIGUSR1`) passed (`run1` cold after image creation, `run2` consecutive mirror 6s, `run3` cold `drop_caches` mirror 10s, `run4` remote VNC `Xvfb`), with `Xorg`, `openbox`, `tint2`, `pcmanfm`, `dbus-daemon` (system + session), `iridium-pointer`, and `x11vnc` all running and `/data/podium/logs/desktop.log` reporting `ZERO_ERRORS` for `system.conf`, `Permission denied`, `Fontconfig error`, `Openbox-Message`, and `Rofi-WARNING`.
  - Clean `iridium-desktop stop` after every run returned `desktop=stopped`, `MOUNTS_CLEAN` (`/media/iPod` and `/media/internal/music` unmounted), `fb0_blank=0`, and `podium-conduit` back at selector (`conduit: desktop returned (status 0x0)`).
- Panel & camera captures:
  - `panel-y2-fix-run1.png`, `panel-y2-fix-run3.png`: live 480x360 LXDE Desktop on `/dev/fb0`.
  - `panel-y2-fix-after-stop.png`: clean return to Iridium menu (`Ryan's Y2` -> `Desktop` / `LXDE`).
  - `cam-y2-fix-run1.png`, `cam-y2-fix-run3.png`, `cam-y2-fix-after-stop.png`: captured on Mac camera (`tools/cam-shot`); camera was aimed at Mac keyboard so Y2 screen was not in frame. Classic not in frame / not tested on real hardware.
  - Full log capture: `live-verify-1958.txt`.
