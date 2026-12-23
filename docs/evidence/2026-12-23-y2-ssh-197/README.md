# Y2 SSH diagnosis at 192.168.1.197 (2026-12-23)

Mac lab, 18:07Z–18:10Z. Owner t21u: live address is `192.168.1.197`, not `.90`. LOCK not taken. Nothing flashed. Guest and USB gadget not restarted.

## Done-criterion

Answer whether SSH refuses, times out, or accepts, with ping vs SSH distinguished. Pair a camera frame. USB bus check. Read-only player status only if a key is accepted.

## Measured on this Mac

| Check | Command | Result |
| --- | --- | --- |
| Ping `.197` | `ping -c 2 192.168.1.197` | 0% loss, 5.1–6.2 ms at 18:07Z; 4.6–13.6 ms at 18:10Z |
| SSH `.197` with `y2_ed25519` | `ssh -v -o ConnectTimeout=5 -o BatchMode=yes -i ~/.ssh/y2_ed25519 -o IdentitiesOnly=yes root@192.168.1.197 true` | TCP up, `dropbear_2026.94`, then `root@192.168.1.197: Permission denied (publickey,password).` |
| SSH `.197` default keys | same without `-i` | same exact line: `Permission denied (publickey,password).` Default OpenSSH did not offer `y2_ed25519` (no Host entry for `.197`) |
| Ping stale `.90` | `ping -c 1 192.168.1.90` | 100% loss; ARP incomplete |
| Ping stale `.72` / `y2pod` | `ssh y2pod` | `connect to host 192.168.1.72 port 22: Operation timed out` |
| USB ping/SSH | `10.42.0.1` | ping 100% loss; `ssh: connect to host 10.42.0.1 port 22: Operation timed out` |
| USB bus | `ioreg` / `networksetup` | `Y2Linux` / `Y2` serial `Y2LINUX-DEV-01`, CDC ECM; Mac port `en5` active at `169.254.91.113` |
| Host USB IP | `sudo -n ifconfig en5 inet 10.42.0.2` | `sudo: a password is required`. USB SSH path not finished |
| `tools/y2 iface` | Darwin | exit 1, no name: the tool walks `/sys/class/net`, which this Mac does not have |
| Camera 18:08Z | `tools/cam-shot cam-y2-197.png` | Iridium home: Start RepriseOS, Power Off Y2, Settings. Classic not in frame |
| Camera 18:10Z | `cam-y2-197-now.png` | Same home menu. Looked at. Paired with ping `.197` success and SSH Permission denied |

No `Connection refused` line was printed.

## Why `.90` was wrong

Journal and `tools/test-all` still probed `192.168.1.90`. ARP for `.90` is incomplete. Owner correction t21u named `.197`. Ping and ARP agree: `.197` at `fa:a7:89:f3:30:87` on `en0`. `~/.ssh/config` `y2pod` still names `192.168.1.72`. `tools/peers` still names player `192.168.1.248`.

## Cause, ranked

1. Agents probed stale DHCP leases (`.90`, `.72`) while the player answered on `.197`.
2. Dropbear on `.197:22` is up. BatchMode cannot type a password. The lab key `SHA256:MbaiGG4csUTQuh+ZESMLgElnVRzKRby2TnstY5gA390` was offered and not accepted. A public `--no-owner-key` image would do that (`firmware/make-flash-package.py` 1029–1030). Player `authorized_keys` was not readable without a session.
3. USB is a data CDC link, not charge-only. This Mac's `en5` has no `10.42.0.2`, so `10.42.0.1` times out. That is a host address gap until sudo works.

Login at 18:05Z was Iridium's SSH page (`podium-conduit.c` `ssh_page`, title `Login` at 2354). At 18:08Z and 18:10Z the home menu is up, so Linux is running.

## Not checked

- `podium-flags status`, dropbear listeners, `ip addr`, guest process: no accepted key
- USB SSH after a host `10.42.0.2` address
- Password login (not typed)
- Paired Classic observation (`not tested on real hardware`)
- Rockbox, Finder sync, audio
