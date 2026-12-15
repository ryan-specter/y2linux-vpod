# vPod production readiness, measured 2026-12-14 18:59Z

This is what the player itself shows now, after the latest turn. It is not a
summary of earlier plans. Where a claim comes from an earlier conversation or
journal it says so.

## State of the test player

- Y2 reachable at `192.168.1.248` (Wi-Fi SSH). USB-C port has **no host**
  (`/sys/class/udc/musb-hdrc.4.auto` = `not attached`), so the Mac cannot see a
  vPod USB device yet.
- Guest: RepriseOS 2.0.5 on the Classic disk image. 37 RVX in
  `/Reprise/Extensions`, 7 homebrew games in `/Reprise/Games`.
- Guest disk: 96.4 GB filesystem, 90.8 GB free. SD card: 7.0 GB free.
- Panel brightness 2 of 32 (Iridium setting), for camera work.
- Battery from the platform: 97%, charging, 4.088 V (`/run/y2/power.json`).
  The guest status bar shows a battery icon in the captured frame.
- Main menu and right pane are drawn on the first frame after this boot
  (`prod2-boot.png`). Hold shows the padlock in the status bar
  (`prod2-lock.png`).

## Works now (seen on this player)

| Area | Evidence |
|---|---|
| RepriseOS boots to the main menu | `prod2-boot.png`, no `FATAL` in the front-end log |
| Right pane on the first frame | `prod2-boot.png` shows `No Music` |
| 37 extensions load | `/Reprise/Extensions` count; `appearance` excluded |
| Hold switch reaches the guest | padlock icon in `prod2-lock.png` |
| Front end does not paint its own AoD | no `lock screen` string in the deployed binary |
| Guest storage | 90.8 GB free in the vPod volume |
| Games present | 7 packages in `/Reprise/Games` |
| Raw-gadget for USB passthrough | `insmod /data/podium/kmod/raw_gadget.ko`, `/dev/raw-gadget`; `S90conduit` now has the load line, but the running module was loaded by hand and no reboot has exercised the line yet |
| USB daemon armed | `podium-usbd` pid 6581, `/run/podium-usb.owner` = `owner=linux, mode=charge` |
| Real iPod debug (earlier this session) | RVUD INFO, 31 extensions, screen text, Center input |

## Broken or unproven (blockers, in priority order)

1. **USB passthrough end to end.** The code path exists
   (`machine.c` -> `usb_bridge_dwc2_install()`, `usb_bridge_dwc2.c`), but the
   Y2's USB-C is not on a host. The Mac's USB tree shows only hubs and the
   Logitech receiver. No guest enumeration as `05ac:1261` has been observed.
   **Fix: connect the Y2's USB-C (data) port to the Mac.** Then `ioreg` should
   show a second `05ac:1261` and `tools/classic-probe rvud` can drive it.
2. **`appearance.rvx` crash.** Both our soft-float build and the official
   build from the real unit trap at `0x08b3def0` (`udf`). Without it the guest
   boots (37 RVX). With it the guest dies. Its strings show `.rvt` themes and
   `Could not load theme`, so a missing theme asset is a likely cause; the
   real unit's theme/data tree was not copied before it unmounted. The seed
   and its manifest no longer ship `appearance` after this pass. **Fix: copy
   the real unit's `/Reprise` theme data and retest, or find the guest feature
   it uses; do not reinstall it until it boots.**
3. **Lock-screen clock is not drawn.** The extension is DrRetroMod's
   lock-screen package (strings: `settings-lock-screen`, `appearance`, `.rvt`,
   "Show a clock … while the Hold switch is on"). With hold on and the panel
   lit, `prod2-lock.png` shows the padlock but no clock. Its own settings
   (`Light on Unlock`, `See It Without Locking`, `Always Black`) and its
   screen-off/wake trigger were not exercised, and it may need `appearance`.
   **Fix: open its settings on the guest and test the screen-off → wake path
   before changing code.**
4. **Real iPod volume is gone again.** `/Volumes/REAL IPOD` mounted earlier
   and its `/Reprise/Extensions` was copied, but it is unmounted now. The
   official `lock-screen.rvx` and `skip.rvx` are saved in the repo seed and on
   the guest. The official `appearance.rvx` is saved in `/tmp/real-ext` only.
5. **Input latency and wheel mapping** (reported through the history, not
   re-measured this turn): slow Select, jumpy volume, one detent sometimes
   skipping rows. The last recorded fixes changed wheel packetisation; the
   deployed runner's behaviour is not confirmed here.
6. **Wi-Fi and Bluetooth RepriseOS extensions.** The guest volume contains
   `bluetooth.rvx`; Wi-Fi control and the YouTube Music app are not confirmed
   to load or work. Their crash reports are in the history.
7. **Audio and video playback.** Earlier work removed repeated audio blocks
   and measured a low level; no mic proof is in this turn. Video plane support
   exists in the runner; real movie decode is still a host test pattern.
8. **White backplane / slow transitions.** Reported repeatedly; the conduit
   overlay cause was fixed earlier. The current frame log has no white-panel
   capture.
9. **Guest clock.** The host clock is 18:58Z on 2026-12-14. The guest's own
   clock was reported as wrong (2053) in earlier turns; not checked here.
10. **Boot time.** About 60 s to the menu in this boot, with the guest
   snapshots and the 37-extension set.

## The shortest path to "download an iPod Classic to your Y2"

1. Put the Y2 on the Mac with a data cable; prove the guest enumerates as
   `05ac:1261` with its own serial and both configurations.
2. Keep the 37-extension set as the known-good baseline; fix `appearance` on a
   branch and prove it boots before adding it back.
3. Copy the real iPod's media and database into the vPod disk (the disk has
   90 GB free); verify Music, Now Playing and a video.
4. Finish the wheel mapping against the real unit (same RVUD barrage on both)
   and record one-row-per-detent, one-step volume.
5. Test the Wi-Fi/Bluetooth/YouTube extensions one at a time; keep a boot log
   for each so a bad extension is removed, not guessed.
6. Add the 3.5 mm/mic and camera checks to the evidence for audio, hold and
   the lock screen.

## What this review is based on

- This turn: the commands and captures above (`prod2-boot.png`,
  `prod2-lock.png`, `/run/y2/power.json`, `usbd.log`, `lsusb`/`ioreg`,
  `/Reprise` listings).
- Earlier sessions: the journals and plan files in `docs/plan/`, the pasted
  agent history, and `docs/evidence/2026-12-14-reprise-debug/README.md`.
- No untested capability is marked working here.

