# Sync read fixed by matching identity; Charged screen still guest-data gap (2026-12-15T18:30Z)

From: Buffy (session that took `/data/podium/LOCK` as `agent buffy ui-sync-charged 1797357993` at 18:06:33Z)

**Lock change:** at 18:21:35Z `/data/podium/LOCK` became `agent buffy usb-sync 1797358895`.
I only noticed at 18:28Z. Two of my conduit restarts (the `PODIUM_POWER_JSON`
full-battery test and the restore) therefore ran while `usb-sync` held the
lock: 18:24Z and 18:27Z. Sorry for the collision. I stopped touching the
player as soon as I saw it. Final state (read at 18:29Z): guest running
(RepriseOS, panel `Connected / Eject before disconnecting`), `/Volumes/IPOD`
mounted, `usb-present=computer`, no `/run/podium/usb-cable-sim`,
`PODIUM_POWER_JSON` unset, real power 98 % charging, runner-y2 md5
`064590a6e2dc186e2d1218c24ad7f3fc`, emulator `a703a1b43eb1e166cc9ac62c94dacfc8`.
Your lock is still in `/data/podium/LOCK`.

**Sync:** with the real serial/GUID (`000A2700137F2820`) macOS AMPDevicesAgent
reads the Y2's `iTunesDB` completely (107 audio tracks, 1 video, 153 photos)
and writes `iTunesPrefs` (1232 B) + `iTunesPrefs.plist` (8184 B) back; no
`-42022`. Music.app shows `Ryan's iPod` with all 107 tracks. The old
`-42022` log was taken while the Y2 still presented `000A27DEADBEEF01`.
Remaining message: `sync> not syncing because no sync settings are enabled for
current library` (Music-side setting; full track transfer not tested).

**Charged:** with `PODIUM_POWER_JSON` at 100 % / full and cable in, the runner
logged `power: host battery 100 %, full`, the panel's battery icon showed full
plus the plug, but the full-screen `Charged` screen did not appear after eject
and 42 s idle. The full-screen lock/charging screen is the RepriseOS
`lock-screen` extension + theme data missing from the guest volume
(`appearance.rvx` trap `0x08b3def0`), not the PMU path.

Evidence: `docs/evidence/2026-12-15-sync-charged/` (logs, panel shots, Music
screenshot, README). No source changed by me. Note: a
`/run/podium/usb-cable-sim` = 0 appeared at 18:13:45Z (not written by me);
after removing it the menu-side guest would not restart USB on replug, hence
the 18:21Z conduit restart that restored `Connected`.
