# USB Debug on the Y2: the row is missing, and the device looks dead when it is not

2026-12-14, 20:07-20:25Z. Mac (host) and Innioasis Y2 over Wi-Fi SSH
(`ssh y2pod`, 192.168.1.248). The real iPod Classic stayed on the Mac's USB bus
throughout (`05ac:1261`, serial `000A2700137F2820`).
The Y2's USB-C port was **not** on the Mac: `/sys/class/udc/musb-hdrc.4.auto`
read `not attached`, and `ioreg` showed no second Apple device.

## What the owner saw as a lockup

- `/data/podium/logs/emulator.log` ended with a guard give-up after four guest
  restarts in ten minutes:
  `runner: no frame for 15968 ms while its CPU was busy (202 ticks, guest time +11 ms in 2000 ms); restarting the guest (restart 4 in 10 min)`,
  then `runner: stopped` and `podium-emulator: stopped`.
- The backlight sat at **1 of 32** (`/sys/class/backlight/*/brightness`), and
  the front end scales every guest level by that setting, so the panel was
  effectively black.
- The log also held `hold: on`, i.e. the guest was locked by its hold switch.

Recovery: restarted the conduit under `/data/podium/LOCK`, raised the backlight
to 20, then drove the guest with `iridium-testkeys`. The guest came back:
`present: frames=120`, and a framebuffer capture showed the Classic Settings
menu. The guard recovers this wedge; it does not cause it. The boot wedge itself
is the open item (`PV_CL_RESTORE`, `pc=0f000880`, IRQ masked).

## The USB Debug row

Captures in this folder are framebuffer copies (`tools/panel-shot`), not camera
frames; the Mac camera returned a black frame (mean 0.1 of 255) for every shot,
so there is no camera evidence from this pass.

- `settings-top.png` — Settings as the guest draws it.
- `settings-bottom-no-usb-debug.png` — the end of the list:
  Clicker, Date & Time, Sort By, Language, Legal, CFW Info, Extensions,
  Update RepriseOS, Reset Settings. **USB Debug is not there.**
- `guest-connected.png` — the guest's "Connected / Eject before disconnecting"
  screen. It appears because the runtime's bridge is a host to the guest:
  `/run/podium-usb.owner` read `owner=guest mode=ipod`. With USB Debug on and
  Disk Mode off this screen is what the extension suppresses.
- `camera-black.png` — the camera frame, all black.

## Commands that produced the captures

```sh
tools/panel-shot /tmp/settings.png --host y2pod
ssh y2pod 'echo "down*5" > /run/iridium/keys; sleep 1
           echo enter     > /run/iridium/keys; sleep 2
           echo "down*40" > /run/iridium/keys'
```

`iridium-testkeys` must start before the front end opens its inputs, and its
`ps` name is truncated to `iridium-testkey`; a `grep testkeys` misses it and
reads as "not running".

## Versions, read from the shipped files

| File / item | Value |
| --- | --- |
| `firmware/guest/classic-2.0.5/REPRISE-VERSION` | v0.5.3 |
| v0.5.3 core (`payload/rvx/internal.h` at tag v0.5.3) | `RVX_API 2.6`, layout 2.5 |
| v0.5.4 core (latest release) | `RVX_API 2.21`, layout 2.12 |
| `usb-debug.rvx` 0.1.7 in the set | header sdk 2.6, `minimum_api 2.5` |
| current `usb-debug` source | `api = "2.12"` |

All other tracked extensions are packed with SDK 2.4-2.6, and one of them
(`reprise-update.rvx`, our own, SDK 2.4) draws a Settings row on the same
screen. So the menu anchor works and the 0.1.7 package itself is refused
somewhere after the header check: site mismatch, a held site, or a load error.
The loader records that reason in the extension record's failure byte.

## What was not verified

- The failure byte: Settings > Extensions could not be opened because the guest
  held the "Connected" screen; `podium-usb disk off` removed the disk and
  restarted the guest, which returned to the same screen.
- USB Debug over USB passthrough: no cable was on the Y2's data port.
- A v0.5.4 body: the release carries extensions only, and the assembler's Apple
  inputs are absent (`aupd-body.bin`, `apple-loader.bin`, six PE32 modules).
- Any camera or microphone evidence this pass.

## Repo change found while running this

`tools/fetch-reprise --assemble` downloaded the v0.5.4 bundle, whose manifest
this tool does not map, and installed **zero** extensions and a v0.5.4 version
marker over the tracked v0.5.3 set. The tracked set was restored from the digests
recorded in `MANIFEST.sha256` and `tools/classic-inputs` prints `ok` for every
listed file again. `install_bundle` now refuses a release that names no core
extensions, and `tools/test-fetch-reprise` covers the refusal and proves the
installed files and version marker are left alone.

## State left on the player

- mode `reprise`, guest running and reachable to the selector (Menu held 2 s
  returned to the Iridium menu), `usb-present=charge`, lock released.
- `iridium-testkeys` stopped.
- Backlight left at 20 (was 1).
