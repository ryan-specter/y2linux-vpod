# USB/IP link between the vPod, this computer and the Mac

The vPod presents the iPod over a real USB cable. USB/IP carries that same
device over TCP so a second computer can import it without a cable, which is
how a Mac can mount and initialise the vPod while the player sits next to
another machine.

This is a runbook, not a claim that the link is up. State on 2026-12-11 22:45:

| Piece | State |
|---|---|
| Player kernel | 6.18.56-y2linux-1.0.0-beta.9.3.53. USB/IP is disabled in its shipped config and the OTA removed the 9.3.42 modules, so the player had no USB/IP after the upgrade |
| Player modules | rebuilt 2026-12-11 from the 9.3.53 release config with `USBIP_CORE`, `USBIP_VUDC`, `USBIP_HOST` and now `USBIP_VHCI_HCD` (the client side); `build-modules.sh` copies `vhci-hcd.ko` too |
| Player userspace | static `usbip` and `usbipd` from `firmware/.cache/usbip-build/out`, now shipped by `install-vpod.py` with `/etc/init.d/S91usbip` |
| Mac (`192.168.1.174`) | `usbipd-mac` installed with Homebrew (`beriberikix/usbipd-mac` tap); daemon listens on TCP 3240 in userspace IOKit mode. It can share only devices macOS has not bound a driver to |
| Real iPod on the Mac | **cannot be shared**: macOS owns it (`IOUSBMassStorageInterfaceNub`). `usbipd bind` refuses it, and unmount/eject does not release it; releasing needs an Apple DriverKit entitlement. A device in DFU or vendor-specific mode is shareable |

Historical state on 2026-12-05 05:00 (the player is offline at the time of writing; see the last row):

| Piece | State |
|---|---|
| Physical port on this computer | **working**: `05ac:1209`, iSerial `000A2709203608FA`, `96.5G` disk with `[mac]` APM, iProduct `iPod` |
| This host's kernel modules | **loaded on demand in a container**: the `usbip` client image (`vpod-usbip-client:1`) has the tools and runs privileged, so nothing needs root on the desktop itself |
| This host's `usbip` tool | **installed** at `/usr/bin/usbip` and `/usr/bin/usbipd`, and also inside the client image; the matrix never installs per tick |
| Mac `ryans-air` (`192.168.1.217`) | SSH answers; macOS has no native USB/IP client, so it can only relay TCP |
| Player exporting its own emulated USB | **dead end in this userspace**: `usbip-core`, `usbip-host`, `usbip-vudc` and `vhci-hcd` are all built for 9.3.42 and loaded, but this usbip 2.0 build has no vUDC serving code (`usbip list -l --device` lists nothing; `usbip bind -b usbip-vudc.0` answers "device with the specified bus ID does not exist"). The working bulk path is a `dummy_hcd` gadget exported from Linux and attached by the player: `tools/usb-matrix --gadget` |
| Player today | **reachable on Wi-Fi at `192.168.1.229`** (`ssh y2wifi`, 2026-12-07). The USB/IP userspace daemon is still missing on the player; the working bulk path remains the `dummy_hcd` gadget exported from Linux |

### Staged 2026-12-05

The player-side kernel modules were built from the running release's
configuration and the pinned ARM toolchain:

```sh
firmware/poc/kmod/kernel/build-modules.sh \
  firmware/.cache/rel/Y2Linux-1.0.0-beta.9.3.42-first-install \
  /tmp/empty-patches /var/tmp/kmod-build
```

`/var/tmp` is deliberate: the kernel's top Makefile refuses a source path that
contains spaces, and this workspace's path has them. The output carries
`vermagic 6.18.56-y2linux-1.0.0-beta.9.3.42 SMP ARMv7`; `usbip-core.ko` is
SHA-256 `0253282108ca9f28f27a8f3c7b6204364643fc79fa36bf73cb4fc7a64af11624`
and `usbip-vudc.ko` is
`48069a470900e44b5077d7ca8dfc709040484e6e36d538ddb465dcd3d986a53b`. They are
staged in `firmware/.cache/kmod/` with `SHA256SUMS.usbip` and on the player in
`/data/podium/kmod/`.

Loading them with `insmod` adds `usbip-vudc.0` beside `musb-hdrc.4.auto` in
`/sys/class/udc`; the guest bridge still binds the real controller, so the live
Mac session is untouched. The kernel has no module unloading, so a load lasts
until the next reboot.

The player now runs the userspace too. `firmware/poc/kmod/usbip/build-usbip.sh`
builds `usbip` and `usbipd` with the pinned ARM toolchain against libudev-zero
(the sysfs-only libudev API, pinned by digest and fetched, never committed), so
both binaries are static and need nothing from the image's library set.
`firmware/poc/usbip/usbip-export.sh` then creates a file-backed mass-storage
gadget on `usbip-vudc.0` and starts `usbipd --device`, which listens on TCP 3240.

**Correction (2026-12-05):** the following two properties are read from the
vUDC design, which this usbip build cannot serve at all; they are kept only as
a record of why that path was abandoned.

- `usbip list -r <player>` answers `no exportable devices` even when everything
  is correct. A vudc device only appears on a bus once a client attaches, so the
  client names the device instead: `usbip attach -r <player> -d usbip-vudc.0`.
- the attach side writes `/sys/.../vhci_hcd.*/attach`, which is `root` only, so
  attaching is the one step that needs privilege on the test host. The Mac has
  no native USB/IP client at all.

`tools/test-all` reports these separately and now finds the player's kernel
support and its daemon present.

`tools/test-all` probes these four prerequisites on every full run and prints a
`usb-ip:` verdict with one `[ok]` or `[missing]` line per item; the same object
is written to `report.json` as `usb_ip`. A missing prerequisite is reported,
never treated as a test failure. The Mac item is attempted only when
`Y2_MAC_USER` (and optionally `Y2_MAC_KEY`) names a credential; the probe does
not guess a login from the local account. When this table and a run disagree,
the run is the observation.

## Export the physical port (Linux host)

`usbip bind` detaches the device from its normal driver; everything that had
it open loses it. Do this on the machine the cable is plugged into.

```sh
sudo pacman -S usbip                     # Arch/CachyOS; other distros: usbip package
sudo modprobe usbip_host vhci_hcd
usbip list -l                            # find the bus id, e.g. 7-1.1
sudo usbip bind -b 7-1.1
```

## Import it on another Linux machine

```sh
sudo modprobe vhci_hcd
sudo usbip attach -r 192.168.1.253 -b 7-1.1   # this host's LAN address
usbip port                                    # the imported device and its port
lsusb -d 05ac: ; lsblk -o NAME,SIZE,LABEL,MODEL
```

Detach and restore the exporting host when done:

```sh
sudo usbip detach -p 00       # on the importing machine
sudo usbip unbind -b 7-1.1    # on the exporting machine
```

## The Mac

macOS has no USB/IP client in the box, so the Mac leg needs a client (for
example a Homebrew USB/IP client or a commercial USB-over-IP product) or a
physical cable. Once a client is installed, it attaches to the exporting
host's TCP port 3240 exactly like the Linux `attach` above. Without a
credential for the Mac (`~/.ssh` has no key it accepts), this host cannot run
that step, and the Mac's `system_profiler SPUSBDataType` / `diskutil list`
cannot be read back from here.

## Export the player's own emulated USB

The guest's USB is a gadget, not a host device, so `usbip-host` cannot export
it. The design is `usbip-vudc`: a virtual USB device controller the guest's
raw-gadget bridge binds, whose traffic `usbip` carries over TCP. The kernel
module is not in the Y2 build; `firmware/poc/kmod/kernel/build-modules.sh`
already names `USBIP_VUDC`, so an out-of-tree build is the step, followed by
loading it and binding the bridge to the virtual controller instead of
`musb-hdrc.4.auto`.

## Security

`usbip` has no authentication or encryption. Bind only on a trusted network,
never expose port 3240 to the internet, and prefer an SSH tunnel:

```sh
ssh -N -L 3240:127.0.0.1:3240 user@192.168.1.253
```

Then attach to `127.0.0.1`. Unbinding the device while a filesystem is mounted
over it is a data-loss risk; unmount on the importing machine first.
