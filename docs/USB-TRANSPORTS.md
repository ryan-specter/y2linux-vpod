# USB transports between the player, the Linux workstation and the Mac

The vPod's iPod reaches a computer in one of three ways: the **cable**, **USB/IP**
(the USB device carried over TCP), or **USB/IP inside an SSH tunnel**. This page
gives the command for each pair, the latency the path adds, how that latency is
measured, and what has actually been measured.

Machines: **player** (Y2, Wi-Fi `192.168.1.108`, USB network `10.42.0.1`),
**linux** (this workstation, `192.168.1.253`), **mac** (`192.168.1.173`).
Background and setup live in `docs/USB-IP-LINK.md` (runbook) and
`docs/USB-MATRIX.md` (generated reachability table); recorded throughput
passes are in `docs/USB-MEASUREMENTS.tsv`.

## How a transport's latency is measured

USB/IP sends every URB as one `USBIP_CMD_SUBMIT` and gets one
`USBIP_RET_SUBMIT` back (Linux kernel, `Documentation/usb/usbip_protocol.rst`,
read 2026-12-05). A Bulk-Only mass-storage command is three URBs (command
block, data, status), so a transport that adds *r* ms per round trip adds about
*3r* ms to every SCSI command unless the host keeps several URBs in flight.
Three numbers cover it:

| Figure | What it is | Tool | Needs root |
|---|---|---|---|
| **connect** | TCP handshake: one network round trip, the floor of the path | `tools/usbip-rtt HOST [PORT] [N]` | no |
| **devlist** | one USB/IP request/reply (`OP_REQ_DEVLIST`) including the daemon's per-connection fork | `tools/usbip-rtt` | no (an unprivileged `usbipd -t PORT` answers it) |
| **attach / MB/s** | time from `usbip attach` to a device node, and bytes read through the bulk pipe | `tools/usb-matrix --gadget` / `--physical BUSID` | yes (writes `vhci_hcd`'s `attach` attribute) |
| **SCSI round trip** (cable) | guest bridge's own timing of a command | `scsi timing:` lines in `/data/podium/logs/usb-bridge.log` on the player, every 5 s | no |

What a path *adds* is the difference between its median and the direct
loopback median for the same figure. `tools/usbip-rtt` prints min / median /
p95, because Wi-Fi jitter lives in the tail.

## The matrix

Rows are where the USB device is; columns are who uses it. ✅ measured this
pass, 📄 recorded earlier (date and source given), ⛔ not possible as the lab
stands, ⏸ runnable but not run (reason given).

| Device on → used by | Transport | Command | Added latency | State |
|---|---|---|---|---|
| player → linux | cable | plug in; `lsusb -d 05ac:` shows `05ac:1209` | SCSI round trip ~5 ms through the guest bridge (was ~14 ms before the eventfd wake) | 📄 2026-12-04 23:22 handoff log; ⏸ today: player off the network |
| player → mac | cable | plug in; `/usr/sbin/system_profiler SPUSBDataType`, `diskutil list` | same bridge path; no Mac-side figure recorded | 📄 mount and 20 MB md5 round trip 2026-12-04; ⏸ today |
| player → linux | USB/IP, player exports | player: `firmware/poc/usbip/usbip-export.sh`; linux: `sudo usbip attach -r 192.168.1.108 -d usbip-vudc.0` | none: never attaches | ⛔ this usbip build has no vUDC serving code (`bind` answers "device with the specified bus ID does not exist") |
| linux → player | USB/IP | linux: `usbip bind -b 11-1; usbipd -D`; player: `usbip attach -r 192.168.1.253 -b 11-1` | attach 1100 ms; 2.72 MB/s bulk read (dummy_hcd gadget, 8 MiB) | 📄 `docs/USB-MEASUREMENTS.tsv` (2026-12-05 04:0x) |
| linux → linux | USB/IP over loopback (control plane) | `usbipd -t 3240` as the desktop user; `tools/usbip-rtt 127.0.0.1` | connect 0.05 ms; devlist **11.05 ms** median (13:14 rerun: 13.32 ms; daemon cost, not network) | ✅ below |
| linux → linux via mac | USB/IP over SSH tunnel (mac hop) | `ssh -i ~/.ssh/mac_ed25519 -N -L 13240:192.168.1.253:3240 ryan@192.168.1.173`; `tools/usbip-rtt 127.0.0.1 13240` | devlist **31.47 ms** median, 117 ms p95 (13:14 rerun: 34.56 ms, 125.70 ms p95): **+20.4 ms** over direct | ✅ below |
| linux → linux | USB/IP over SSH to itself (crypto cost alone) | `ssh -N -L 13241:127.0.0.1:3240 deck@127.0.0.1` | — | ⏸ this host has no host key for itself in `known_hosts`; not accepted blindly |
| linux → player | USB/IP over SSH tunnel | `ssh -i ~/.ssh/y2_ed25519 -N -R 3240:127.0.0.1:3240 root@192.168.1.108`; player: `usbip attach -r 127.0.0.1 -b 11-1` | expected ≈ linux→player figure + one Wi-Fi round trip per URB | ⏸ player off the network. The tunnel must start on linux: the player's dropbear client cannot reach a current OpenSSH (`docs/REMOTE-LAB.md`) |
| player or linux → mac | USB/IP (any) | — | — | ⛔ macOS has no USB/IP client (`vhci`); the Mac can only relay TCP, as in the mac-hop row |
| mac → linux | USB/IP | — | — | ⛔ macOS has no USB/IP server either |

## Measured this pass (2026-12-05, on linux)

Device: the workstation's `dummy_hcd` mass-storage gadget, busid `11-1`
(`1d6b:0104`), already bound to `usbip-host`. `usbipd` was started as the
desktop user (`usbipd -t 3240`), which serves `OP_REQ_DEVLIST` without root,
and stopped afterwards.

```text
$ tools/usbip-rtt 127.0.0.1 3240 50
connect ms  min/median/p95  0.03 / 0.05 / 0.08
devlist ms  min/median/p95  9.88 / 11.05 / 12.24

$ tools/usbip-rtt 192.168.1.253 3240 50        # own LAN address: same stack
devlist ms  min/median/p95  10.03 / 11.04 / 11.72

# tunnel: linux -> ssh -> mac -> TCP back to linux:3240
$ tools/usbip-rtt 127.0.0.1 13240 200
connect ms  min/median/p95  0.04 / 0.08 / 0.11
devlist ms  min/median/p95  28.20 / 31.47 / 117.26
```

The same tunnel gave 31.48 / 121.57 on a first 50-sample run. Context for
the tail: `ping 192.168.1.173` (20 packets) was 3.7 / 24.9 / 207 ms
min/avg/max, and opening one SSH session to the Mac took 205 ms.

A 2026-12-05 13:14Z rerun with 20 samples, after the code and Mac host had
been idle, measured **13.32 ms** direct (p95 14.35) and **34.56 ms** through
the Mac hop (p95 125.70). The +21.24 ms difference is the same result within
the Wi-Fi tail; no USB device was attached, so these are control-plane figures
only. The Mac hop is a TCP relay, not a Mac USB/IP client: macOS has no vhci.

Reading it:

- **Through a tunnel the connect figure means nothing.** `ssh -L` accepts the
  TCP connection locally; the real connect (SSH channel open, Mac to linux) is
  inside the devlist time.
- **So +20.4 ms is an upper bound per exchange.** It includes one channel open
  per connection. A long-lived attach opens its channel once, so each URB pays
  about one linux→mac→linux round trip (two Wi-Fi legs), not 20 ms. Taking
  three URBs per SCSI command, the mac-hop tunnel would add roughly 3 × the
  Wi-Fi round trip per command, and tail spikes over 100 ms will reach the
  host's command timeouts.
- **The 11 ms devlist cost is the daemon, not the path.** It is identical on
  loopback and the LAN address, and is paid once per connection, not per URB.

## Not measured, and why

- **Every player cell.** The player answered neither `192.168.1.108` nor
  `10.42.0.1` during this pass (`ping`: 100 % loss on both). Its figures above
  are earlier records.
- **The cable's bare USB round trip on linux.** A usbfs control transfer
  (`USBDEVFS_CONTROL`) on the gadget node failed with `EPERM`: the node is
  `root:root 0664` with no `uaccess` ACL, and usbfs ioctls need a writable
  handle. A real Y2 on the cable gets the seat's `uaccess` ACL, so this figure
  is measurable without root once the player is plugged in.
- **Data-plane latency over USB/IP (per URB).** Importing a device writes the
  socket into `usbip-host`'s sysfs and `vhci_hcd`'s `attach`, both root-only;
  `tools/usb-matrix --gadget` does this through the docker group, which is
  root-equivalent and was not used here.
