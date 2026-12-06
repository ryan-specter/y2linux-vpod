# USB transports between the player, the Linux workstation and the Mac

The vPod's iPod reaches a computer in one of three ways: the **cable**, **USB/IP**
(the USB device carried over TCP), or **USB/IP inside an SSH tunnel**. This page
gives the command for each pair, the latency the path adds, how that latency is
measured, and what has actually been measured.

Machines: **player** (Y2, Wi-Fi `192.168.1.108`, USB network `10.42.0.1`),
**linux** (this workstation, `192.168.1.253`), **mac** (`192.168.1.217` since
2026-12-06; it was `192.168.1.173` on 2026-12-05, and `tools/peers` holds the
current address).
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
| **channel echo** | one 16-byte message out and back through an already-open SSH channel: what each URB pays once a tunnel is up | `tools/ssh-echo-rtt COUNT -- SSH-ARGS` (runs `ssh -T HOST cat`, drops 5 warm-up exchanges) | no |

What a path *adds* is the difference between its median and the direct
loopback median for the same figure. `tools/usbip-rtt` prints min / median /
p95, because Wi-Fi jitter lives in the tail.

## The matrix

Rows are where the USB device is; columns are who uses it. ✅ measured this
pass, 📄 recorded earlier (date and source given), ⛔ not possible as the lab
stands, ⏸ runnable but not run (reason given).

| Device on → used by | Transport | Command | Added latency | State |
|---|---|---|---|---|
| player → linux | cable | plug in; `lsusb -d 05ac:` shows `05ac:1209` | SCSI round trip ~5 ms through the guest bridge (was ~14 ms before the eventfd wake) | 📄 2026-12-04 23:22 handoff log; ⏸ 2026-12-06: cable not on this PC (`lsusb` has no `05ac` device) |
| player → mac | cable | plug in; `/usr/sbin/system_profiler SPUSBDataType`, `diskutil list` | bridge, Mac session 2026-12-06 00:08–00:13Z: 1.7–4.0 ms command → first data, 0.5–2.0 ms data phase | ✅ read from the player's bridge log (Mac's own test, not mine); no Mac-side figure |
| player → linux | USB/IP, player exports | player: `firmware/poc/usbip/usbip-export.sh`; linux: `sudo usbip attach -r 192.168.1.108 -d usbip-vudc.0` | none: never attaches | ⛔ this usbip build has no vUDC serving code (`bind` answers "device with the specified bus ID does not exist") |
| linux → player | USB/IP | linux: `usbip bind -b 11-1; usbipd -D`; player: `usbip attach -r 192.168.1.253 -b 11-1` | attach 1100 ms; 2.72 MB/s bulk read (dummy_hcd gadget, 8 MiB) | 📄 `docs/USB-MEASUREMENTS.tsv` (2026-12-05 04:0x) |
| linux → linux | USB/IP over loopback (control plane) | `usbipd -t 3240` as the desktop user; `tools/usbip-rtt 127.0.0.1` | connect 0.05 ms; devlist **10.80 ms** median (2026-12-06 07:04Z; earlier 11.05 / 11.09 / 13.32 ms; daemon cost, not network) | ✅ below |
| linux → linux via mac | USB/IP over SSH tunnel (mac hop) | `ssh -i ~/.ssh/mac_ed25519 -N -L 13240:192.168.1.253:3240 ryan@192.168.1.217`; `tools/usbip-rtt 127.0.0.1 13240` | devlist **31.32 ms** median, 118.77 ms p95 (2026-12-06 07:05Z): **+20.5 ms** over direct per connection; **4.65 ms** per message once the channel is open | ✅ below (three runs agree) |
| linux → linux | USB/IP over SSH to itself (crypto cost alone) | `ssh -o UserKnownHostsFile=firmware/.cache/self_known_hosts -N -L 13241:127.0.0.1:3240 deck@127.0.0.1` | — | ⏸ host key now verified (scan = `/etc/ssh/ssh_host_ed25519_key.pub`, `SHA256:UhBW…obbQ`), but `deck` has no key authorized for itself (`Permission denied (publickey,password)`); adding one changes the owner's login config, so it was not added |
| linux → player | USB/IP over SSH tunnel | `ssh -i ~/.ssh/y2_ed25519 -N -R 3240:127.0.0.1:3240 root@192.168.1.108`; player: `usbip attach -r 127.0.0.1 -b 11-1` | **2.32 ms** median per message through an open channel (07:05Z; p95 38.38, max 102.35; 01:0xZ run 2.10 / 11.51) | ⛔ as configured: both player dropbear instances run with `-j -k` ("Disable local / remote port forwarding"), and the forward is refused with `administratively prohibited`. The tunnel must start on linux anyway: the player's dropbear client cannot reach a current OpenSSH (`docs/REMOTE-LAB.md`). Enabling it is a player config change for the owner to decide |
| player or linux → mac | USB/IP (any) | — | — | ⛔ macOS has no USB/IP client (`vhci`); the Mac can only relay TCP, as in the mac-hop row |
| mac → linux | USB/IP | — | — | ⛔ macOS has no USB/IP server either |

## Measured 2026-12-05 (on linux, Mac then at 192.168.1.173)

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

## Measured 2026-12-06 (00:55–01:03Z, on linux)

Same device (`dummy_hcd` gadget, busid `11-1`) and the same unprivileged
`usbipd -t 3240`, stopped afterwards. The player was reachable over Wi-Fi this
time (`192.168.1.108`), but not over USB networking (`10.42.0.1`: 100 % loss),
and its cable was not on this PC.

```text
$ tools/usbip-rtt 127.0.0.1 3240 100
connect ms  min/median/p95  0.03 / 0.05 / 0.07
devlist ms  min/median/p95  9.85 / 11.09 / 12.11
$ tools/usbip-rtt 192.168.1.253 3240 100
devlist ms  min/median/p95  9.75 / 11.20 / 12.11

# mac hop: ssh -N -L 13240:192.168.1.253:3240 ryan@192.168.1.217
$ tools/usbip-rtt 127.0.0.1 13240 200
connect ms  min/median/p95  0.04 / 0.06 / 0.09
devlist ms  min/median/p95  28.58 / 31.56 / 120.58

# player hop: ssh -N -L 13242:192.168.1.253:3240 root@192.168.1.108
channel 2: open failed: administratively prohibited:
# player: /proc/1689/cmdline = dropbear -F -E -R -j -k -p 192.168.1.108:22 ...
# dropbear -h: "-j Disable local port/stream forwarding"
#              "-k Disable remote port/stream forwarding"

# per-message echo through an open channel, 200 x 16 bytes, warm-up excluded
local cat (no network)     min/median/p95/max ms  0.00 / 0.01 / 0.01 / 0.01
ssh channel linux->mac     min/median/p95/max ms  3.87 / 4.89 / 6.21 / 97.70
ssh channel linux->player  min/median/p95/max ms  1.95 / 2.10 / 11.51 / 17.93

# network floor, 50 pings at 0.2 s
mac     rtt min/avg/max/mdev = 3.985 / 18.689 / 172.647 / 31.684 ms
player  rtt min/avg/max/mdev = 2.300 /  7.625 /  22.772 /  5.580 ms

# opening one SSH session (ssh HOST true), 10 runs, ms
mac     190 190 296 184 286 187 273 176 190 243
player  212 247 224 268 239 206 213 266 212 204
```

The echo harness for this run was a script outside the repository; the same
method is now `tools/ssh-echo-rtt` (`ssh -T HOST cat`, 16 bytes out, time
until the same 16 come back, 200 times on one channel, 5 warm-up exchanges
dropped), which the 07:05Z rerun below used.

What it adds up to, for a long-lived tunnel carrying a Bulk-Only disk (three
URBs per SCSI command, one in flight):

| Path | Per URB (median) | Per SCSI command, ×3 | Tail (p95 / max per URB) |
|---|---|---|---|
| linux ↔ player, SSH channel | 2.10 ms | ≈ 6.3 ms | 11.5 / 17.9 ms |
| linux ↔ mac, SSH channel | 4.89 ms | ≈ 14.7 ms | 6.2 / 97.7 ms |
| linux → mac → linux (mac hop: two channel legs) | ≈ 2 × 4.89 ms, not measured as such | ≈ 29 ms | spikes over 100 ms, as in devlist p95 |

The mac-hop devlist difference was the same on both days (+20.4 ms on
2026-12-05, +20.5 ms on 2026-12-06). That figure includes one SSH channel open
per connection, so a single attach pays it once, not per URB. The Mac's Wi-Fi
tail is the risk: a 97.7 ms echo and a 172 ms ping in samples this small mean
a long sync will see hundred-millisecond stalls.

## Rerun 2026-12-06 07:04–07:07Z (on linux), with `tools/ssh-echo-rtt`

Same device (`dummy_hcd` gadget `1d6b:0104`, busid `11-1`), same
unprivileged `usbipd -t 3240`, stopped afterwards. The player was on Wi-Fi
(`uptime 10:11`, no `/data/podium/LOCK`), not on this PC's cable (`lsusb` has
no `05ac` device), and `10.42.0.1` answered 0 of 3 pings. Raw output is in
`firmware/.cache/transports-20261206T07.txt` on linux (not tracked).

```text
$ tools/usbip-rtt 127.0.0.1 3240 100
connect ms  min/median/p95  0.03 / 0.05 / 0.08
devlist ms  min/median/p95  9.66 / 10.80 / 11.78
$ tools/usbip-rtt 192.168.1.253 3240 100
devlist ms  min/median/p95  9.72 / 10.96 / 11.92
$ tools/usbip-rtt 127.0.0.1 13240 200        # mac hop, ssh -N -L as above
connect ms  min/median/p95  0.04 / 0.06 / 0.10
devlist ms  min/median/p95  27.95 / 31.32 / 118.77

$ tools/ssh-echo-rtt 200 --                  # local cat, no ssh
echo ms  min/median/p95/max  0.00 / 0.01 / 0.01 / 0.01  (n=200)
$ tools/ssh-echo-rtt 200 -- -i ~/.ssh/mac_ed25519 -o IdentitiesOnly=yes ryan@192.168.1.217
echo ms  min/median/p95/max  3.53 / 4.65 / 6.04 / 98.74  (n=200)
$ tools/ssh-echo-rtt 200 -- -i ~/.ssh/y2_ed25519 -o IdentitiesOnly=yes root@192.168.1.108
echo ms  min/median/p95/max  1.88 / 2.32 / 38.38 / 102.35  (n=200)

# 50 pings at 0.2 s
mac     rtt min/avg/max/mdev = 3.781 / 18.773 / 140.476 / 26.626 ms
player  rtt min/avg/max/mdev = 2.057 / 19.215 / 110.051 / 20.127 ms

# opening one SSH session (ssh HOST true), 10 runs, ms
mac     328 280 186 187 249 183 246 200 196 282
player  374 267 283 327 340 209 336 270 220 335

# player: both dropbear listeners still have -j -k (forwarding off)
/usr/sbin/dropbear -F -E -R -j -k -p 192.168.1.108:22 -K 10 -I 600 ...
```

How the medians held across the three passes:

| Figure | 2026-12-05 | 2026-12-06 01:0xZ | 2026-12-06 07:0xZ |
|---|---|---|---|
| devlist, loopback | 11.05 ms | 11.09 ms | 10.80 ms |
| devlist, mac hop | 31.47 ms | 31.56 ms | 31.32 ms |
| mac hop minus direct | +20.4 ms | +20.5 ms | +20.5 ms |
| channel echo, mac | — | 4.89 ms | 4.65 ms |
| channel echo, player | — | 2.10 ms | 2.32 ms |
| channel echo p95, player | — | 11.51 ms | 38.38 ms |

The medians are stable to within 0.3 ms; the tails are not. The player's
echo p95 went from 11.5 to 38.4 ms between runs, and its pings reached 110 ms
this time (22.8 ms max at 01:0xZ), so Wi-Fi on the player's side varies over
hours. The medians are reliable for planning; the tail has to be measured on
the day of a long sync.

**The Mac's sshd reaches the LAN while the Mac's agent cannot.** The mac-hop
tunnel worked at 07:05Z: the Mac's `sshd` opened the TCP connection back to
`192.168.1.253:3240`. At 06:17Z the Mac's own agent reported `No route to
host` for every LAN address from its process. That fits a per-process block
(macOS Local Network privacy applies to apps, not to system daemons such as
`sshd`) better than a routing fault. It does not prove it. The practical
consequence: Mac-side LAN work can go through an SSH session started from
linux even while the Mac's agent is blocked.

## Not measured, and why

- **Player cable cells, from this PC.** The cable was on the Mac. Its bridge
  figures come from the player's log of the Mac's 00:08–00:13Z session, not
  from a run of mine. The USB network `10.42.0.1` did not answer either.
- **USB/IP to or from the player through SSH.** Both of the player's dropbear
  instances refuse forwarding (`-j -k`, rechecked 07:05Z). The 2.1–2.3 ms channel echo is what
  such a tunnel would add per URB; the attach itself was not run.
- **SSH to itself (crypto cost alone).** The host key was verified, but no key
  is authorized for `deck@127.0.0.1`, and I did not add one.
- **The cable's bare USB round trip on linux.** A usbfs control transfer
  (`USBDEVFS_CONTROL`) on the gadget node failed with `EPERM` on 2026-12-05:
  the node is `root:root 0664` with no `uaccess` ACL. A real Y2 on the cable
  gets the seat's `uaccess` ACL, so this figure can be measured without root
  once the player is plugged in here.
- **Data-plane latency over USB/IP (per URB).** Importing a device writes to
  `usbip-host` and `vhci_hcd` sysfs, both root-only. `tools/usb-matrix
  --gadget` does this through the docker group, which is root-equivalent and
  was not used.
