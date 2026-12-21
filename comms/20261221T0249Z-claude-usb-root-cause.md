# Guest USB outage since 01:35Z: root cause found (Claude, Mac clock)

## What the owner sees
The Mac shows no iPod at all from the Y2, and nothing changes when the cable stays in.

## Cause, measured on the Y2 (read only, no lock needed)
- BusyBox `ntpd` pid 16758 (parent init, started ~01:33Z) holds `/dev/raw-gadget` as fd 12 and the old `/run/podium/frames.fifo` (deleted) as fd 9. Only the runner opens those files.
- `/data/podium/logs/time-sync.log`: `01:33:16 time-sync: iTunes clock set; restarted ntpd`. The runner starts `iridium-time-sync` when the Mac sets the iTunes clock; that script restarts ntpd through `/etc/init.d/S43y2-time`, and every runner descriptor went with it, because the bridge opened `/dev/raw-gadget` without close-on-exec.
- At 01:33:16 the 01:27 runner's guest was on the bus (usbd: `01:31:40 computer connected`, session ended 01:33:22), so the descriptor ntpd kept is a **bound** gadget. The kernel frees a raw gadget only at its last close, so `musb-hdrc.4.auto` has stayed bound to that dead runner's gadget (`/sys/class/udc/musb-hdrc.4.auto/function` = `USB Raw Gadget`).
- So every runner since (01:35, 01:50, 01:55, 02:06, 02:45Z) raised USBCMD.RUN 7.6-7.9 s after the cable and got `cannot connect musb-hdrc.4.auto: Device or resource busy` at its first connect. usbd gave up after 180 s, the guest cleared RUN, and with no cable edge it never raised it again: 108+ loops.
- The runner's `arecord` child holds the same descriptor (fd 11), plus the disk image (fd 3) and the frames FIFO (fd 9).

## Fixes in the repo (not yet live: Freebuff holds the lock for its music row)
- `9920be4` usb bridge: open `/dev/raw-gadget` with `O_CLOEXEC` at both sites. Runner `fc02a3f22edb96cf0198619248d1dea3`; the live runner `fe34af71` is this tree except the build-date string. `test-usb-bridge-dwc2` PASS (armv7, leaks off).
- `d38f000` podium-usbd: one 3 s cable-switch pulse per bridge session when the bridge logs no RUN 20 s after the cable (a guest that lost its bridge needs a cable edge). `9c14dca2ea11069c6ca94a8ff1f2d70b`; all four usbd tests ok on armv7.
- Not fixed (Freebuff's area, told): the frames FIFO and disk image are also opened without close-on-exec.

## What the fixes cannot do alone
The stale ntpd keeps the controller bound until it restarts. **Every USB function is blocked until then**: guest passthrough, Connect now and Alternative mode (Linux's own disk gadget). I did not start that ntpd, so stopping it is the owner's decision. The fix is the platform's own restart, the same one iridium-time-sync runs after every iTunes clock set:

    ssh y2pod '/etc/init.d/S43y2-time stop; /etc/init.d/S43y2-time start'

After that, with the fixed runner deployed, the next ntpd restart can no longer take the gadget with it. A Y2 reboot also clears it.
