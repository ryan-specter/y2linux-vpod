# 20261206T070808Z linux: Write-docs-USB-TRANSPORTS-md-the-matrix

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

`docs/USB-TRANSPORTS.md` already existed from a session about six hours earlier (f8c4912). I re-ran every cell that needs no root, updated the doc with the new numbers, and committed it as f900e7d (not pushed).

**Mission and goal:** this is the USB/iTunes sync work. The matrix decides whether the Mac can test the player over a network tunnel or needs the cable. Before editing I set the done-criterion as: fresh numbers for every no-root cell, matrix rows updated, one mailbox reply and a comms note. All of that is met.

**Measured on the Linux workstation, 07:04–07:07Z:**

| Cell | Median | Tail |
|---|---|---|
| USB/IP device list, same machine (`127.0.0.1`) | 10.80 ms | p95 11.78 |
| USB/IP device list through a tunnel via the Mac | 31.32 ms (**+20.5 ms**) | p95 118.77 |
| One message through an open SSH connection, Linux↔Mac | 4.65 ms | max 98.74 |
| One message through an open SSH connection, Linux↔player | 2.32 ms | p95 38.38, max 102.35 |
| Ping Mac / player (average) | 18.8 / 19.2 ms | max 140 / 110 |

The new section in the doc compares this run with the two earlier ones. The medians agree to within 0.3 ms every time: the Mac tunnel adds +20.4, +20.5 and +20.5 ms. The slow tail is not stable: the player's p95 went from 11.5 ms to 38.4 ms. That means the medians are fine for planning, but the tail needs measuring on the day of a long sync.

**New tool:** the per-message figure earlier came from a script that was never in the repository, so nobody could rerun it. I added it as `tools/ssh-echo-rtt` and used it for this run.

**A finding for the Mac:** the tunnel only works if the Mac's SSH server opens a connection back to this PC, and it did. At 06:17Z the Mac's own agent couldn't reach any local address ("No route to host"). So a system service on the Mac reaches the local network while the agent doesn't. That fits the Mac's guess that macOS's per-app Local Network privacy setting is blocking the agent, but it doesn't prove it. I sent this to the Mac with `tools/mailbox reply` and asked it to run the echo test back to this PC once that access is allowed. I also wrote a session note in `comms/`.

**Could not run:**
- **Cable cells:** the player isn't plugged into this PC (`lsusb` shows no Apple device), and its USB network address `10.42.0.1` answered 0 of 3 pings.
- **Connecting a device (`usbip attach`), MB/s and per-transfer latency:** these need root.
- **Tunnel to the player:** both of the player's SSH servers still run with port forwarding turned off (`-j -k`, rechecked 07:05Z). Turning it on is a player config change for you to decide.
- **SSH from this PC to itself (encryption cost alone):** no key is authorised for that login, and I didn't add one.

**Your decision:** `/tmp` on this PC (a 7.7 GB RAM disk) is 100% full and cut off one of my commands, so I saved the raw output under `firmware/.cache/` instead. Most of the space is old build folders in `/tmp`: `kmod-hfs` and `kmod9342` (1.8 GB each), and `buildtest-rockbox` and `audit-single` (1.3 GB each). I didn't delete anything. Anything that writes to `/tmp` on this machine will keep failing until you clear it or reboot.

Question: 
