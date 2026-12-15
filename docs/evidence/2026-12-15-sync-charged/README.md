# Mac host read, the `-42022` error, and the Charged screen on the Y2 — 2026-12-15

Build on the player during this pass (18:13-18:29Z):

- `/data/podium/guest/runner-y2` md5 `064590a6e2dc186e2d1218c24ad7f3fc`
  (mtime 18:09; deployed by another session inside this window)
- `/usr/bin/podium-emulator` md5 `a703a1b43eb1e166cc9ac62c94dacfc8`
  (mtime 17:23)
- guest image `/data/podium/guest/classic/reprise.bin` md5
  `b090a433efc88dca390c9d3e2d5aff10` (RepriseOS 0.5.5)
- Mac: Music.app, `AMPDevicesAgent` / `AMPDeviceDiscoveryAgent`, mounted
  `/Volumes/IPOD` (`/dev/disk3`, 103.6 GB FAT32) from the Y2's USB bridge.
- The real Classic was on the same Mac's USB bus, showing its idle `Charged`
  screen in the owner's 17:31 photo (`classic-charged-vs-y2-connected-user-photo.jpg`).

No source file changed in this pass. It records what was measured on the
existing build.

## 1. Why `-42022` happened, and why it is gone now

The earlier capture (`docs/evidence/2026-12-15-ram-overlay-mirror/ampdevicesagent-42022.log`,
11:27-11:28Z) failed with:

```
setup> device id 000A27DEAFBEEF01, family id 11, software version 2.0.5,
       build version , serial number 8M8371TA2C7
setup> failed to read database for device id 000A27DEAFBEEF01 (-42022),
       device GUID is 000A27DEADBEEF01
```

At that time the Y2 still presented its development identity: the earlier log
(`ampdevicesagent-y2.log`) shows `USB Serial Number a27deafbeef01` and
`device GUID is 000A27DEADBEEF01` (device id `000A27DEAFBEEF01`), while the
volume carries the real unit's identity (`pszSerialNumber: 8M8371TA2C7`,
`FirewireGuid: 0x000A2700137F2820`, serial `000A2700137F2820` on USB since the
13:56Z identity refresh). The volume's `iTunesDB` (187,530 B, md5
`49c5debe922bade8f9324bd00270edf5`, stored hash58 `eac2cb8f...`) and `SysInfo`
were captured from the real unit.

The `-42022` went away once the USB serial and the volume identity matched
(`000A2700137F2820`). That is a correlation, not a proven checksum diagnosis:
the stored hash58 `eac2cb8fee39801038caf27959a1895371ace393` is **not** equal
to the guest-scheme HMAC-SHA1 recomputed with the `000A2700137F2820` key
(`b074122932f901875a2b15612cf653e0f7ab08f7`), and
`docs/plan/05-sync-and-library.md` §2.2 records that the signer scheme is
unresolved. Which identity-dependent check AMPDevicesAgent failed at 11:28 was
not isolated (reverting to the dev serial to see whether `-42022` returns was
not done). What is measured now: with the matching identity, the same
`iTunesDB` reads cleanly and the agent writes its preferences back:

```
18:22:43.167 creating device with GUID 0 and USB Serial Number a2700137f2820
18:22:43.414 setup> device id 000A2700137F2820, family id 11, software version 2.0.5,
             build version , serial number 8M8371TA2C7
18:22:44.323 setup> prefs are configured
18:22:45.454 sync> not syncing because no sync settings are enabled for current library
18:22:45.465 sync> writing "iTunesPrefs", size = 1232
18:22:45.465 totals> totalAudioTracks = 107, totalAudioBytes = 1076351328 (1.08 GB)
18:22:45.465 totals> totalVideoTracks = 1, totalVideoBytes = 440336 (0.00 GB)
18:22:45.465 totals> totalPhotos = 153, totalPhotoBytes = 130507776 (0.13 GB)
18:22:45.651 sync> writing "iTunesPrefs.plist", size = 8184
```

Raw logs: `ampdevices-read-1813.log` and `ampdevices-read-1822.log` (unified
log excerpts, debug level).

Measured on the host and the player:

- `iTunesPrefs` (1232 B) and `iTunesPrefs.plist` (8184 B) on the volume were
  rewritten by the agent (mtime 18:22, again 18:25); `iTunesDB` is unchanged
  (md5 `49c5debe922bade8f9324bd00270edf5`).
- Music.app shows **Ryan's iPod** as `iPod classic · 103.55 GB (97.41 GB
  Available)` with the 107-track library (e.g. `AIN'T NO SUNSHINE`), see
  `music-ryans-ipod-107-tracks.jpg`.
- Panel states around the restart: `y2-synchronizing.png` (18:21:53Z) is the
  guest's own startup screen after the cold restart and **before** the host
  agent attached (18:22:43Z); by 18:22:35Z it showed `Connected / Eject before
  disconnecting.` (`y2-connected.png`). No panel capture was taken while the
  host was reading/writing at 18:22:44-45Z, so this pass does not show a
  "Synchronizing" screen caused by host I/O.
- No `-42022` or `failed to read database` line appears in either log.

What is still host-side: `sync> not syncing because no sync settings are
enabled for current library` and `failed to find PlayCounts.plist (-43)`. That
is Music's per-library sync setting, not a database-read failure, so a track
transfer was not attempted here. `build version ,` is still empty because
`SysInfoExtended` has no `BuildID` key; it did not block the read.

Testing disruption: at 18:13:45Z a `/run/podium/usb-cable-sim` containing `0`
appeared on the Y2 (not written by this session), which made the bridge drop
the guest USB mid-session and removed the disk. After removing the file the
guest, sitting at its menu, did not restart its USB device (`bridge log: no
USBCMD.RUN from the guest 20 s after the cable`), so the conduit was restarted
to bring back the `Connected` screen and the mount.

## 2. The Charged screen

The power path reaches the guest correctly, but the full-screen `Charged`
screen does not draw.

Test with a full battery, using the runner's documented test override
(`PODIUM_POWER_JSON`, read by `s5l_host_battery`):

```
/tmp/power-full.json:
{"battery":{"percent":100,"status":"Full","charging":true,"full_latched":true}}
PODIUM_POWER_JSON=/tmp/power-full.json /etc/init.d/S90conduit restart
```

- runner log: `power: host battery 100 %, full`; the runner's environ carried
  `PODIUM_POWER_JSON=/tmp/power-full.json`.
- With the Mac volume mounted the panel showed `Connected` with a full battery
  icon in the top bar (`y2-connected-full-sim.png`).
- `diskutil eject disk3`: 3 s later the panel showed `OK to Disconnect`
  (`y2-ok-to-disconnect.png`), then the main menu with the battery icon
  showing full green plus the plug (charged) mark
  (`y2-menu-after-eject-full-sim.png`, `y2-idle-42s-full-sim.png` after 42 s
  idle, backlight 3/32). The full-screen `Charged` screen (as on the real
  Classic, top bar `Charged`, large green battery with plug) was not shown.

The runner's logic is already there (`s5l_host_battery` treats `pct >= 99` or
`full_latched` as `'f'` when the cable is in; `pmu_refresh_mbcs23` reports
`0x4c = 0x2a`, `0x4d = 0x60` for a full cell on external power), and the
menu-bar icon does change to full + plug.

The documented remaining gap points at the guest's own lock/charging screen:
the real unit runs the RepriseOS `lock-screen` extension, while on this guest
volume `appearance.rvx` traps at `0x08b3def0` and the real unit's `/Reprise`
theme data is absent, so the lock-screen clock was not drawn before
(`docs/evidence/2026-12-14-view-restore/README.md`,
`docs/evidence/2026-12-14-guest-owns-panel/README.md`). That the same missing
theme blocks the full-screen `Charged` screen is a strong inference, not
proved here: this test never exercised hold/screen-off/lock, only eject and
idle on the lit menu. Captured shell output of the override run is in
`power-full-test.txt` (the runner log itself was overwritten by the later
restart).

Also measured: the real Y2 gauge at 18:22Z was `percent 98`, `status
Charging`, `full_latched false`, about 4.06 V on the Mac's 500 mA port, so the
real battery was not full during this pass. The `100 %` panel evidence above
comes from the override, not from a real full charge.

The conduit was restarted without the override afterwards (`power: host
battery 98 %, charging`); the volume is mounted and the panel shows
`Connected` (`y2-connected-restored.png`). `/run/podium/usb-cable-sim` is
absent and `/data/podium/usb-present` is `computer`. This was all done with
no camera capture.

## Lock ownership during the pass

This session took `/data/podium/LOCK` as `agent buffy ui-sync-charged
1797357993` at 18:06:33Z. At 18:21:35Z the lock became `agent buffy usb-sync
1797358895` (noticed at 18:28Z). The 18:21:25Z conduit restart was before that;
the full-battery override restart (~18:24Z) and the restore restart (~18:27Z)
ran while `usb-sync` held the lock. The lock was left in place for `usb-sync`;
no further player action followed. Disclosed in
`comms/20261215T1830Z-buffy-sync-charged-result.md`.

## Not done in this pass

- Menu transition speed and the right-pane backdrop pop-in were not measured
  or changed here (owned by the UI-performance/JIT session); no camera capture
  of the menu was taken.
- No full track transfer through Music (its sync settings are not enabled for
  the current library).
- No real full battery on the Y2 (98 %, charging at 500 mA).
- No camera frame of the Y2 during these tests; the Y2 images are panel
  captures (`tools/panel-shot --host root@192.168.1.248`) and the Mac image is
  a screen capture. The Classic side is the owner's 17:31 photo only.
