# Desktop Start & Host Test Parity (2026-12-28, M2)

## 1. Host & Container Test Parity (`firmware/poc/tests/test-desktop-startup.sh`)

### Root Cause of macOS Timing Flakiness
In `test-desktop-startup.sh`, Case 1 wraps the entire `sh "$tool" run iridium` invocation (`bind_desktop_ro`, `bind_host`, `ensure_user_home`, `install_apk_sudo`, `mount_vpod`, `iridium-pointer`, `Xorg` launch/poll, `kill_session`, `umount_vpod`, `unbind_host`) under `t0=$(date +%s)` and asserts `[ "$elapsed" -lt 15 ]`.

Tracing `iridium-desktop` on macOS `/bin/sh` (`GNU bash 3.2.57`) showed:
- The `kill -0 "$xorg_pid"` early-exit poll itself only took `~0.3s` (`the X server exited early`).
- The remaining `~5s–7s` idle (`10s–15s` total across Case 1 + Case 2, climbing to `15s–20s` under host load) came from ~170 `#!/bin/sh` stub invocations per case (`mountpoint`, `mount`, `umount`, `pidof`, `chgrp`, `chmod`, `dbus-uuidgen`, `x11vnc`), where `mount`/`mountpoint`/`umount` each spawned extra `echo | tr` subshells (`170x sh -c` measured `4.097s` on idle macOS vs `0.2s` under Linux `dash`).

### Fix Applied
- Kept pure-POSIX host execution (no Docker or compiler requirement).
- Replaced `tr`-based path sanitization in `mount`, `mountpoint`, and `umount` stubs with direct `$tmp/mounts-state$path/.mounted` checks (zero `echo | tr` forks).
- Linked `chgrp`, `chmod`, `dbus-uuidgen`, `x11vnc` to native `true` and `pidof` to native `false` when present (falling back to `sh` scripts if absent), and used saved `$real_chmod` when setting `+x` on the `Xorg` stub.

### Test Results
- macOS host (`GNU bash 3.2.57`, 3 consecutive runs): `test-desktop-startup: ok` on all 3 runs (`10s`, `15s` under concurrent SSH check, `11s` total across Case 1 + Case 2; Case 1 well below `15s`).
- macOS host: `sh firmware/poc/tests/test-desktop-card-write.sh` -> `test-desktop-card-write: ok`.
- Linux container (`vpod-arm:latest`, `dash`): `sh firmware/poc/tests/test-desktop-startup.sh` -> `test-desktop-startup: ok` (`4s` total).

## 2. Live Y2 Preflight (`tools/y2 ssh`)

Read-only inspection before taking lock:
- **Lock:** `/data/podium/LOCK` held `buffy radio-gui-audio 1798487889` (`2026-12-28 19:58:09Z`), `4773s` (`>1800s`) stale at `21:17:42Z`, with no active peer `radio-gui-audio` test process running in `ps`.
- **Logs around `2026-12-27 22:15:38`:** `desktop.log` ended with 3 entries at `2026-12-27 22:15:25`, `22:15:30`, and `22:15:38` (`desktop-storage: mounted /media/sd/.iridium/desktop-storage.img at /data/iridium/desktop`). `conduit.log` had rotated/un-timestamped entries with `conduit: next reprise (asked for by the desktop)` at lines 516 and 803; `vpod-mount.log` started at `2026-12-28 16:36:52`.
- **`iridium-pointer` md5 drift:** Y2 `/usr/bin/iridium-pointer` is `baf184405b947d54f95cda548801521f` (`Dec 27 21:12`, 666,152 B), whereas repo `firmware/poc/iridium-pointer` is `a750c3e4de328e7f54f6c0da66951190` (`Dec 28 14:52`, 666,152 B), rebuilt after commit `be081fd5` (`2026-12-28 04:30:36Z`, `firmware/poc/iridium-pointer.c`). Y2 `/usr/bin/iridium-desktop` (`dd3e60976e03ae160884827179c9bb37`) and `/usr/bin/iridium-desktop-storage` (`8b9d52a4e7a922636354d8092e111327`) match repo.
- **`/data` headroom:** `df -k /data` reported `771,128` 1K-blocks, `753,008` used, `0` non-root available (`100%`). `tune2fs -l /dev/mmcblk1p7` showed `4,813` free 4 KiB blocks (`19,252 KiB ≈ 18.80 MiB` free inside the `10,240`-block root-reserved pool). `/data/podium/run/runner.log` was `1.2M` (`runner.log.1` `129K`).

## 3. Live Y2 Desktop Start/Stop Verification

1. Acquired `/data/podium/LOCK` (`m2-desktop desktop-verify 1798492662`) and ran `/etc/init.d/S90conduit stop`.
2. Verified storage safety gate before starting Desktop: `/usr/bin/iridium-desktop-storage mount` printed `/data/iridium/desktop`, `mountpoint -q /data/iridium/desktop` succeeded, and `df -h /data/iridium/desktop` showed `/dev/loop0` `2.9G` total, `282.2M` used, `2.6G` free (`10%`) backed by `/media/sd/.iridium/desktop-storage.img` (`uid=1000` never touched `0`-free `/data`).
3. Started `/usr/bin/iridium-desktop run iridium`:
   - `iridium-desktop status` reported `desktop=running`, `installed=yes`, `vnc=on`.
   - `/media/iPod` mounted rw via `/dev/loop1` for `uid=1000,gid=1000`; `/data/iridium/desktop/run/dbus/system_bus_socket` created.
   - Running processes inside `/data/iridium/desktop`: `dbus-daemon --system --fork` (pid 27727), session `dbus-daemon` (pid 28490), at-spi `dbus-daemon` (pid 28942), `openbox` (pid 28485), `tint2` (pid 28838), `Xorg` (pid 28160), `x11vnc` (pid 28476), `iridium-pointer` (pid 28112).
   - `desktop.log` had zero occurrences of `system.conf`, `Permission denied`, `Fontconfig`, `ENOSPC`, or `No space left`.
4. Captured `panel-desktop.png` (`480x360`, LXDE/Openbox desktop + `tint2` bar at `21:18`) and `cam-desktop.png`.
   - `cam-desktop.png` showed the Y2 physical LCD dark (`y2-backlight/brightness=0`, `fb0_blank=0`, `/data/iridium/backlight-level=3`, `/data/iridium/backlight-timeout=2` from the pre-`811fe70a` `podium-emulator` running on Y2). Temporarily writing `20` to `/sys/class/backlight/y2-backlight/brightness` (leaving `/data/iridium/backlight-level` untouched) and capturing `cam-desktop-lit.png` confirmed the live desktop + cursor + `tint2` bar on the Y2 screen.
5. Stopped cleanly with `/usr/bin/iridium-desktop stop`:
   - `desktop.log` recorded `2026-12-28 21:19:44 desktop: session ended; tidying up` and `2026-12-28 21:19:47 desktop: stopped`.
   - `iridium-desktop status` returned `desktop=stopped`; `/data/iridium/desktop` and `/media/iPod` were unmounted (`CLEAN_MOUNTS`).
6. Restored guest via `/etc/init.d/S90conduit start` (`podium-conduit` 5243 -> `podium-emulator` 8946 -> `runner-y2` 9472 running, `panel-after.png`, `cam-after.png`, `panel-restored.png`), and released `/data/podium/LOCK` (`LOCK=NONE`).

**Classic parity:** Real iPod Classic stayed on its `Charged` battery screen in `cam-before.png`, `cam-desktop.png`, `cam-desktop-lit.png`, and `cam-after.png` (`Classic: no Desktop mode; not tested on real hardware`).
