# USB Debug, debug serial, and power evidence — 2026-12-14 20:20–21:05Z

This record covers the pass that added the host-visible debug identity, the
one-press unlock, the low-battery clamp and the full-charge state, and that
installed `usb-debug.rvx` into the Y2's RepriseOS guest volume. All times are
UTC. Host is the Mac; player is the Innioasis Y2 at `192.168.1.248` over Wi-Fi
SSH. The real iPod Classic `000A2700137F2820` stayed on the Mac's USB bus.
Later the Y2 appeared on the same bus under the debug serial
`000A27DEADBEEF01`, and with the guest stopped its 103.6 GB `IPOD` volume
appeared as `/dev/disk5`.

## 1. Code and deployment

Built with `sh tools/build-poc.sh` (the ARM runner is cross-built in the
Debian container when the host has no ARM compiler):

| File | Local md5 |
|---|---|
| `firmware/poc/podium-emulator` | `690404f0bf254e2cab60bde0ae1b4371` |
| `firmware/.cache/poc/runner-y2` | `b55fa629d50ad93b0952f07570099345` |

Deployed to `/usr/bin/podium-emulator` and
`/data/podium/guest/runner-y2`; the device md5s matched the local files.

Changes in this build:

- **Debug USB identity.** `/data/podium/flags/manual/debug_serial` is read by
  the front end; it sets `PODIUM_SERIAL`, `PODIUM_GUID`, `VPOD_SERIAL` and
  `VPOD_GUID` for the runner. The serial is returned by
  `firmware/runner/s5l8702.c` `s5l8702_serial()` / `s5l8702_guid()` and the
  `classic.c` fallbacks; `usb_classic.c` sets string 3 (the USB iSerial) from
  `s5l8702_guid()` at line 97, and the SCSI INQUIRY serial follows
  `s5l8702_serial()`. The value used on the device is `VPOD-DEBUG-0001`; the
  guest's `emulator.log` printed `usb: debug identity VPOD-DEBUG-0001`.
  The disk's SysInfo/GUID is deliberately not changed, so the real capture
  identity is intact.
- **One-press power unlock.** `hal_power_pressed()` now treats any Power press
  while `hal.held` as wake + unlock (`hold: off (power)`), instead of needing a
  second press after the dark wake.
- **Full charge.** `platform_battery()` now reports `f` when the platform
  gauge says `percent >= 100` and `charging: true` even before
  `full_latched` is set, so the guest can reach its `Charged` screen instead
  of charging forever.
- **Low battery clamp.** In `firmware/runner/dev_i2c.c`, a host at less than
  2 % while discharging with no cable sets `force_low_battery`; PMU ADC
  channel 2 returns 3200 mV (`546` counts at the 6000 mV full scale) and
  channel 3 returns `260` (below the 0 % subtractive point `285`). The normal
  0 % point (3600 mV) is not low enough for the guest's blocker.
- **Stale bridge cleanup.** The front end registers
  `usb_bridge_request_cleanup()` with `atexit()` to remove
  `/run/podium-usb-bridge`; `podium-usbd` also drops a request whose owner is
  `stale-guest` at startup, so a killed guest cannot leave the controller
  unbound.

### The 21:00 build

| File | Local/device md5 |
|---|---|
| `firmware/poc/podium-emulator` | `868d1639eed52e05a1f15b559a7fd026` |
| `firmware/.cache/poc/runner-y2` | `1acd4d3d1e25efcbee3d61d34195c5da` |
| `firmware/poc/podium-usbd` | `8cc6f9c68da953cf77386b41764fca53` |
| `firmware/poc/podium-usb` | `f6b163f7f2f796fbc75328878365012f` |

All were deployed and matched on the device; `podium-usb` was copied to both
`/usr/bin/podium-usb` and `/data/podium/bin/podium-usb`. This build also:

- reads `/data/podium/flags/manual/debug_serial` in `podium-usb`
  `start_msc()`/`ipod_identity()`, so the **Linux disk fallback** carries the
  debug serial as well as the guest's own USB descriptors;
- registers the `atexit` bridge cleanup **after** `guest_single_instance()`, so
  a second front end that exits cannot unlink the live guest's request;
- resets the overlay chord on the one-press unlock path;
- maps `Charging` at 100 % to `f` in the runner's `host_battery()` as well as
  the front end's `platform_battery()`.

## 2. The Y2's own USB path

- `/run/podium-usb.owner`: `guest ipod 31578`; `/data/podium/usb-present`:
  `computer`; `/run/podium-usb-bridge` present.
- The bridge log showed
  `the guest's USB controller is on musb-hdrc.4.auto (high speed); cable in,
  waiting for the guest's driver` after the leftover test switch
  `/run/podium/usb-cable-sim=0` was removed. That switch was the reason the
  first session failed with `the bridge did not start`.
- At 20:20–20:40Z `/sys/class/udc/musb-hdrc.4.auto` read `not attached` and
  the Mac showed only `iPod@01120000 / 000A2700137F2820`. At 20:50Z the Y2's
  USB-C data port was on the Mac: the guest's own USB appeared as
  `iPod@01110000 / 000A27DEADBEEF01` (no RVUD), and after `S90conduit stop`
  followed by `podium-usb ipod on`, the Linux disk appeared as
  `iPod@01110000 / 000A27DEADBEEF01` with `/dev/disk5` (103.6 GB, `IPOD`).
  The guest's `Connected` screen remains the runtime bridge presenting a host
  to the guest; the Mac entry was the guest's USB, not a proof of the bridge.
- `usbd.log` reached `the guest's USB refused the computer's disk commands;
  the guest keeps the port until it exits`, then the session ended and the
  guest was offered the port again. This is the known guest USB stack/disk
  arbiter gap, documented in `docs/USB-DEBUG-AND-DUAL-IPOD.md` §3.

## 3. USB Debug on both units

The vPod volume was mounted read-write while the guest was stopped
(`iridium-vpod mount /tmp/vp rw`, rc 0). The guest had 15 extensions and no
`usb-debug.rvx`; the official seed file was copied in:

```
d048cb05a92551db127b78749f904a82  /tmp/vp/Reprise/Extensions/usb-debug.rvx
```

It was unmounted with rc 0. After the restart the guest still does **not**
show a `USB Debug` row: the guest holds the runtime's `Connected` screen, which
also blocks the Settings path, and the 0.1.7 extension is refused somewhere
after the header check. The real unit, by contrast, answers RVUD and shows:

```
USB Debug
Debugging Without Disk Mode
Speaker
...
USB Debug
Reset Settings
Settings
```

`rvud input 1 4` (Center) opens the list; the second Center stays on it. With
`rvud disk-mode on` the status becomes **`Debugging With Disk Mode`**, and the
INFO flags become `0x00000001  disk-mode`. `rvud disk-mode off` restores the
previous status. The real unit still did not export a macOS volume:
`ioreg` showed only the iPod device and `diskutil list external` showed no
iPod disk. This is the open T0.20 item, not a new failure.

The Mac now tells the two units apart. `rvud devices` at 20:50Z:

```
1:5  iPod  serial 000A27DEADBEEF01  no RVUD     # Y2 guest or Linux disk
1:4  iPod  serial 000A2700137F2820    RVUD v2   # real unit
```

The Y2 entry answered no RVUD in both the guest's own USB mode and the Linux
disk mode: the `usb-debug` extension is in the guest, and the Linux disk path
has no guest. The real unit answered RVUD and its `Debugging With Disk Mode`
status was read; its volume still did not mount (T0.20).

The real's `usb-debug` is live at guest address `0x0be3ba00`; the extension
list head is `0x0be4db0c`; `usb-debug.rvx` 0.1.7 has api 2.6 / minimum 2.5,
which matches the guest's v0.5.3 core (api 2.6, layout 2.5). The four
`rv_debug_*` imports are present in the body. The remaining possibilities are
a site mismatch, a held site, or a load error; the failure byte is in the
extension record once the row can be opened.

## 4. Camera and microphone

- `audio-mic-check --seconds 4` recorded `capture.wav` and reported:
  RMS -48.3 dBFS, peak -30.8 dBFS, flatness 0.121, crest 86.0,
  low band -53.9 dBFS, high band -68.9 dBFS, no dropouts, **verdict music
  (very quiet; raise the device a little for the next check)**. The Mac
  microphone heard the Y2's headphones; this is external audio evidence.
- `camera-20-36.mov` is a 4 s, 1280x720 camera recording. The room is dark;
  the frame is nearly black, as was `both-20-30.png`. The camera works, but
  this pass has no usable picture of the two units; the panel copies are the
  readable evidence.

## 5. Panel evidence

- `y2-now.png` — the guest's home menu after the boot (Music, Videos, Photos,
  Podcasts, Extras, Settings), battery icon full.
- `y2-settings.png` — the DSP extension page, reached through the guest's
  Extensions list with `iridium-testkeys`.
- `y2-ext-list.png` — the guest back on `Connected / Eject before
  disconnecting`; the bridge is a host to the guest.

## 6. Commands used

```
sh tools/build-poc.sh
scp firmware/poc/podium-emulator root@192.168.1.248:/tmp/podium-emulator.new
scp firmware/.cache/poc/runner-y2 root@192.168.1.248:/tmp/runner-y2.new
ssh root@192.168.1.248 'cp /tmp/podium-emulator.new /usr/bin/podium-emulator;
  cp /tmp/runner-y2.new /data/podium/guest/runner-y2;
  chmod 755 /usr/bin/podium-emulator /data/podium/guest/runner-y2'
printf 'VPOD-DEBUG-0001\n' > /data/podium/flags/manual/debug_serial
printf 'computer\n' > /data/podium/usb-present
rm -f /run/podium/usb-cable-sim
ssh root@192.168.1.248 '/etc/init.d/S90conduit start'
tools/classic-probe rvud screen
tools/classic-probe rvud input 1 4
tools/classic-probe rvud disk-mode on
tools/audio-mic-check --seconds 4
tools/cam-shot docs/evidence/2026-12-14-usb-debug/both-20-30.png
ffmpeg -f avfoundation -framerate 30 -video_size 1280x720 -i 0 -t 4 \
  docs/evidence/2026-12-14-usb-debug/camera-20-36.mov
```

## 7. What is still open

1. The Y2's USB-C **data** port was on the Mac at 20:50Z and the debug serial
   was observed from the host: `000A27DEADBEEF01`, distinct from the real
   `000A2700137F2820`. The guest's own USB and the Linux disk both carried it.
2. The guest's own USB stack still answers TEST UNIT READY with check
   condition and keeps the port; the counter experiment at `0x081D8258` /
   `0x081DC004` is the next trace (see `USB-DEBUG-AND-DUAL-IPOD.md` §3).
3. The guest's `usb-debug.rvx` 0.1.7 is still refused; open Settings >
   Extensions when the guest is not holding `Connected` and read the failure
   byte, or install the real unit's newer `usb-debug.rvx`.
4. The real unit's `Debugging With Disk Mode` still yields no macOS volume
   (T0.20).
5. The low-battery clamp and the full-charge `Charged` state were not
   exercised: the Y2 battery was 99 % and charging throughout. A host test
   should drive `power_set(1, 'u')` and `power_set(100, 'c')` and read the PMU
   ADC/full state.
6. The Y2's Linux disk is visible to the Mac as `disk5` (`IPOD`, 103.6 GB)
   under the debug serial; an actual iTunes/Finder sync and Rockbox USB
   storage/HID were not run. Open Music with both units attached to confirm
   the two libraries. The `podium-usb ipod on` path needs the guest's session
   released first: `podium-usb guest off` alone left `podium-usbd` owning the
   port; `S90conduit stop`, then `podium-usb ipod on`, then `podium-usb disk
   off` and `S90conduit start` to restore the guest.
