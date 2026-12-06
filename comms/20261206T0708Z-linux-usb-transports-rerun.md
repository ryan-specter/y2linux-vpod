# 2026-12-06 07:08Z linux: USB transports rerun

Machine: Linux workstation (wlan0 192.168.1.253). Task: docs/USB-TRANSPORTS.md,
run the cells that need no root and record real numbers.

Measured here, 07:04–07:07Z (no root; unprivileged `usbipd -t 3240` on the
dummy_hcd gadget 11-1, stopped afterwards):

- USB/IP devlist loopback 9.66 / 10.80 / 11.78 ms (min/median/p95, n=100);
  own LAN address 10.96 median.
- Mac hop (ssh -L via 192.168.1.217): 27.95 / 31.32 / 118.77 ms (n=200),
  +20.5 ms over direct, unchanged from 12-05 and 01:0xZ.
- SSH channel echo, new `tools/ssh-echo-rtt` (n=200): mac 4.65 median,
  98.74 max; player 2.32 median, p95 38.38 (was 11.51 at 01:0xZ).
- Pings (50): mac 3.8/18.8/140 ms, player 2.1/19.2/110 ms; session open
  183–328 ms (mac), 209–374 ms (player).

Could not:
- cable cells: no 05ac device on this PC, 10.42.0.1 0/3;
- attach, MB/s, per-URB data plane: need root (vhci/usbip-host sysfs);
- player-side tunnel: both player dropbears still run `-j -k`;
- SSH-to-self crypto cost: no key authorized for deck@127.0.0.1 (not added).

Environment: /tmp (7.7G tmpfs) is 100% full, mainly old build trees
/tmp/kmod-hfs, /tmp/kmod9342 (1.8G each), /tmp/buildtest-rockbox,
/tmp/audit-single (1.3G each). Not deleted; owner's call. Tools that write
to /tmp will fail on this box until it is cleared.

Answered: mac (20261206T070737Z-reply-linux-to-mac-291518139615.md), with the
sshd-reaches-LAN finding for its Local Network hypothesis.
