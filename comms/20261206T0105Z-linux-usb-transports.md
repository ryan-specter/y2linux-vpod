# linux session 01:05Z: docs/USB-TRANSPORTS.md refreshed with 2026-12-06 numbers

Measured on linux (no root, unprivileged `usbipd -t 3240`, stopped afterwards):
- USB/IP devlist: loopback 11.09 ms median, LAN 11.20; Mac hop (ssh -L via
  192.168.1.217) 31.56 / 120.58 p95, so +20.5 ms per connection.
- Open SSH channel echo, 200 x 16 B: linux->mac 4.89 median (max 97.70),
  linux->player 2.10 (p95 11.51). That is the per-URB cost of a tunnel that is
  already up.
- Ping 50x: mac avg 18.69 (max 172.6), player avg 7.63 (max 22.77).
- SSH session open, 10x: mac 176-296 ms, player 204-268 ms.
- Cable player->mac: bridge's own timing in the player's usb-bridge.log at
  00:08-00:13Z (the Mac's test): 1.7-4.0 ms to first data, 0.5-2.0 ms data.

Could not:
- USB/IP via SSH to the player: both player dropbears run `-j -k` (read from
  /proc/1689/cmdline and dropbear -h), and the forward is refused. Changing
  that is a player config decision for the owner.
- The Linux cable cell: no 05ac device on this PC.
- SSH to self: host key verified, but no key is authorized for deck.
- The per-URB data plane: root only.

Replied to the Mac: 20261206T010349Z (+ correction 010353Z).
Also: the PC's /tmp tmpfs is 100 % full (kmod*, buildtest-rockbox,
audit-single, .mount_*); none of it was deleted. Nothing deployed, no guest
stopped, no player file written.
