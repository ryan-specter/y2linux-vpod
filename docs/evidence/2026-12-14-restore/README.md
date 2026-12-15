# 2026-12-14 20:19-20:33Z: the dead panel restored, and what the USB port does now

Owner report at 20:07Z: "the device is completely locked up". Wi-Fi SSH answered
throughout. This pass restored the front end and measured the USB port again.
Every number below comes from the player (`ssh y2pod`, 192.168.1.248) or from the
Mac.

## 1. The state found at 20:19Z

| Check | Result |
|---|---|
| `ps` for the front end | no `podium-conduit`, no `podium-emulator`, no runner |
| `/data/podium/logs/conduit.log` | last line `conduit: emulator exited status 0x0`, then `conduit: stopped` |
| `/sys/class/backlight/y2-backlight/brightness` | `2` of 32 |
| `/run/podium-usb.owner` | `owner=guest mode=ipod pid=14398` |
| `/sys/class/udc/*/state` | `musb-hdrc.4.auto not attached`, `usbip-vudc.0 not attached` |
| panel | a stale frame, nothing redrawing |

So the machine was alive but nothing owned the panel: the Linux side, the Wi-Fi
SSH and the USB daemon were up, the guest was stopped, and the UI process was
gone. That is what the owner sees as a lock-up. The earlier cause (guest wedge,
guard give-up, backlight at 1) is in `../2026-12-14-lockup/README.md` and
`../2026-12-14-usb-debug-y2/README.md`.

## 2. Restore

```sh
ssh y2pod 'echo "buffy restore-ui $(date +%s)" > /data/podium/LOCK'
ssh y2pod 'setsid /etc/init.d/S90conduit start </dev/null >/dev/null 2>&1 &'
ssh y2pod 'for b in /sys/class/backlight/*/brightness; do echo 20 > $b; done'
```

The conduit started, selected `reprise`, and the Classic guest booted to its
main menu: `presents 148`, `gt=34018ms`, `wfi=1`, `hold=0`, `ata=940/1`,
`usb=0/0`. `panel.png` is the guest's own frame (Music, Videos, Photos,
Podcasts, Extras, Settings). `camera.png` is the Mac camera at the same moment:
the Y2 with the same menu visible on its panel, dim because the backlight was
20 of 32 and the camera exposes for the room.

The guest was still live at 20:33Z (`presents 147`, `gt=46039ms`), at the main
menu (`final.png`).

## 3. The USB port, measured again

The cable and the Mac were not changed by this pass. What the player reports:

- `/data/podium/logs/usbd.log`: `2026-12-14 20:28:02 computer connected: the
  guest's own USB (ipod)`, then `the guest's USB bridge holds the controller`.
- `podium-usb guest off` followed by `podium-usb guest on`: both print `the
  guest's USB bridge holds the controller`.
- The guest saw the cable edge: `pmu edge out: 4b=00 12=e1 03=00`,
  `pmu edge in: 4b=03 12=e1 03=10`.
- The guest's own USB counters stayed `usb=0/0`: its DWC2 core took no traffic
  and, as far as the host can tell, never applied the D+ pull-up.
- The Mac: `ioreg -p IOUSB` lists **one** `iPod` (`000A2700137F2820`, the desk
  unit). There is no second Apple device, so nothing from the Y2 enumerated.
- `/sys/class/udc/musb-hdrc.4.auto/state` reads `not attached` even while
  `podium-usbd` reports a computer on the port. The "computer connected" answer
  comes from the cable/charger path, not from the controller's own state.

Earlier the same evening the port did enumerate: at 20:14Z a Mac on the Y2's
port saw the guest answer SET_CONFIGURATION and GET_DESCRIPTOR, and at 20:18Z
`ioreg` listed two `05ac:1261` devices (`../2026-12-14-lockup/README.md` §2, 4).
That guest then stopped drawing at `presents 3`, and the port was released. In
this pass the guest booted with the bridge already holding the controller, the
bridge saw the computer at 20:28Z — after the guest had booted — and the guest
never started its USB driver. **The next measurement is the one that decides
this:** boot the guest with the computer already detected, and read whether the
guest's `usb=` counters move; if they do not, the cable edge is reaching the PMU
(`pmu edge in` above) but not the guest's OTG/USB start path.

## 4. What was not done

- No Finder, iTunes or Rhythmbox sync: nothing enumerated, so there was no
  volume to mount.
- Rockbox 6G USB storage and HID modes: not run in this pass.
- RepriseOS USB Debug over the port: the vPod guest answers nothing on the bus
  (no enumeration), so the vendor requests could not be sent. The missing
  Settings row is unchanged; the next measurement is Settings > Extensions on
  the guest, which lists what the core actually loaded.
- The guest's `debug_serial` flag was already set by another session
  (`VPOD-DEBUG-0001`, 20:27Z), and the runner logs `usb: debug identity
  VPOD-DEBUG-0001`, so a vPod can hold a USB serial of its own. It does not
  affect the desk iPod's `000A2700137F2820`.
- Scripted input through `/run/iridium/keys` was unreliable in this pass: one
  `down` byte often moved two or three rows, so Extras > Extensions was not
  reached. The rows captured in `../2026-12-14-lockup/README.md` remain the
  evidence for the Settings list.

## 5. Captures

| File | What it shows |
|---|---|
| `panel.png` | the guest's main menu after the restore |
| `camera.png` | the same menu on the Y2's panel, from the Mac camera |
| `settings.png` | Extras, reached with keys (Clocks, Games, Extensions, Apps, YouTube Music, Notes) |
| `final.png` | the guest at 20:33Z, still live |
