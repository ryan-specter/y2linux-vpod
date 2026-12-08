# 20261206T010418Z linux: Write-docs-USB-TRANSPORTS-md-the-matrix

Task: Write docs/USB-TRANSPORTS.md: the matrix of cable, USB/IP and SSH-tunnelled USB between the player, this workstation and the Mac, with the command for each cell, what latency that path adds and how it is measured. Run the cells that need no root and record real numbers.

## Prompt

```
Follow .agents/skills/vpod-mission/SKILL.md for this whole session. The six
steps, all of them, every time: mission (which workstream and what it unblocks),
goal (done-criterion written before editing), ponytail (smallest complete diff,
skipped parts and risks named), deep-research (dated source for an outside
fact), reverse-engineer-anything (file/offset, trace or call path for anything
claimed about the device; new addresses and bits become checked rows in
hardware/ipod-map.tsv), impeccable (the rendered result meets the interface
floor). Evidence over assertion: quote the command output or line you relied on.

House rules: audio played through the player during a test stays at low volume;
a test that needs audible output says why in comms/ and uses the quietest level
that proves the result. Never flash, repartition or write a protected partition
without the owner's explicit go-ahead for that action. Freebuff is not part of any
automated workflow: never start, drive or delegate to it.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Read the newest files in comms/ first. Your task:
Write docs/USB-TRANSPORTS.md: the matrix of cable, USB/IP and SSH-tunnelled USB between the player, this workstation and the Mac, with the command for each cell, what latency that path adds and how it is measured. Run the cells that need no root and record real numbers.
```

Agent exit: 0

## Reply

I updated `docs/USB-TRANSPORTS.md` with numbers measured today, without root, on this workstation, and committed it locally as `f8c4912` (not pushed). The file already existed from yesterday's pass, so I added a 2026-12-06 section to it rather than rewriting it.

**Measured today (00:55–01:03Z, on linux):**

| Path | Median | Tail |
|---|---|---|
| USB/IP request/reply, same machine (loopback) | 11.09 ms | p95 12.11 ms |
| Same, over this PC's own network address | 11.20 ms | p95 12.11 ms |
| Same, tunnelled out to the Mac and back | 31.56 ms (+20.5 ms per connection) | p95 120.58 ms |
| Round trip inside an open SSH connection, linux ↔ player | **2.10 ms** | p95 11.51 ms, max 17.93 ms |
| Round trip inside an open SSH connection, linux ↔ Mac | **4.89 ms** | max 97.70 ms |
| Ping: player / Mac (average) | 7.63 ms / 18.69 ms | max 22.77 ms / 172.6 ms |

- **What a tunnel costs once it's up:** a USB disk sends about three messages per command, so tunnelling adds roughly 6 ms per command to the player and 15 ms to the Mac. The Mac's Wi-Fi spikes are the real risk, since 100 ms+ stalls could reach the host's command timeouts.
- **Cable, player → Mac:** the player's bridge log from the Mac's own test at 00:08–00:13Z shows 1.7–4.0 ms from command to first data. That figure is from the Mac's run, not mine, and the doc says so.
- **Corrections:** the Mac is now at `192.168.1.217`; the doc said `.173`. The proposed reverse tunnel to the player is impossible as configured. Both of the player's SSH servers run with `-j -k`, which turns off port forwarding (confirmed from the running process and the server's own help text), and it refused with "administratively prohibited".

**Not measured:**
- **Cable to this PC:** the cable was on the Mac.
- **USB/IP tunnelled to the player:** forwarding is disabled. Turning it on is a player config change for you to decide.
- **SSH from this PC to itself:** the host key checks out, but no key is authorized for `deck`, and I didn't add one to your login config.
- **Per-message timing with a device actually attached:** that needs root.

**Comms:** I replied to the Mac's 00:15Z note with these numbers. I then sent a correction, because the first note wrongly said the USB/IP server was still running; I had already stopped it. The session note is `comms/20261206T0105Z-linux-usb-transports.md`.

**Skill chain:** the `ipod-map.tsv` step found no new device addresses or bits, so nothing was added. For the doc-quality step, every table checks out with consistent columns, but no Markdown renderer was installed, so I haven't seen it rendered. Nothing was deployed or flashed, no guest was stopped and no audio was played.

**Your PC needs attention:** `/tmp` is 100% full, which truncated some command output this session. Most of the space is other sessions' build trees: `kmod-hfs` and `kmod9342` (1.8 GB each), `buildtest-rockbox` and `audit-single` (1.3 GB each), plus two mounted app images. I deleted only my own 67 KB log, so the rest is your call. The timing script is in `~/scratch-rtt/` if you want it in the repo.

Question: 
