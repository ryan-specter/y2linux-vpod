# 20261205T085542Z linux: Write-docs-USB-TRANSPORTS-md-the-matrix

Task: Write docs/USB-TRANSPORTS.md: the matrix of cable, USB/IP and SSH-tunnelled USB between the player, this workstation and the Mac, with the command for each cell, what latency that path adds and how it is measured. Run the cells that need no root and record real numbers.

## Prompt

```
Protocol for every prompt on every machine: .agents/skills/vpod-mission/SKILL.md
- mission -> goal -> ponytail -> deep-research -> reverse-engineer-anything ->
impeccable. Done-criterion first, smallest diff, no claim without evidence, and
the hardware map (hardware/ipod-map.tsv, tools/hwmap) grows with every function
perfected. Iridium is a compatibility layer, never an emulator; the firmware is
not patched to make our side easier (docs/COMPATIBILITY-LAYER.md).

House rules: audio played through the player during a test stays at low volume;
a test that needs audible output says why in comms/ and uses the quietest level
that proves the result. Never flash, repartition or write a protected partition
without the owner's explicit go-ahead for that action.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Read the newest files in comms/ first. Your task:
Write docs/USB-TRANSPORTS.md: the matrix of cable, USB/IP and SSH-tunnelled USB between the player, this workstation and the Mac, with the command for each cell, what latency that path adds and how it is measured. Run the cells that need no root and record real numbers.
```

Agent exit: 0

## Reply

I wrote `docs/USB-TRANSPORTS.md`, the table of cable, USB/IP and SSH-tunnelled USB between the player, this workstation and the Mac. Every cell has its command, the latency that path adds, how that's measured, and whether it's measured, recorded earlier, not possible, or not yet run. The player wasn't reachable on Wi-Fi or the USB network, so none of its cells could be run this time. Committed as `65aae79`.

**What I measured** (on this workstation, no root, 50–200 samples each). The test device was the virtual USB stick already set up on bus 11 (`11-1`):

| Path | Median | p95 |
|---|---|---|
| USB/IP over loopback | 11.05 ms | 12.24 ms |
| Same, through an SSH tunnel out to the Mac and back | 31.47 ms | 117 ms |

- **The Mac hop adds about 20 ms per USB/IP exchange at most.** In a long-running connection each USB transfer pays less, about one round trip to the Mac and back. The tail is Wi-Fi jitter: ping to the Mac was 3.7 / 24.9 / 207 ms (min / avg / max).
- **The 11 ms is the USB/IP server's own cost, not the network.** It's the same on loopback and on the workstation's LAN address, and it's paid once per connection.
- **New tool, `tools/usbip-rtt`.** It times one USB/IP request and reply without root, because the server answers a device-list request when run as the desktop user. I stopped that server afterwards.

**Not run, and why:**
- **Every player cell.** The player didn't answer ping on either address. The doc shows its earlier recorded figures instead, marked as such: about 5 ms per disk command over the cable, and an 1100 ms attach at 2.72 MB/s over USB/IP.
- **Bare USB round trip on the cable.** My user can't send USB requests to the virtual device (permission denied). A real Y2 on the cable gets the desktop user's device permission, so this can be measured without root once the player is plugged in.
- **Per-transfer USB/IP latency.** Attaching a device needs root. The docker group route is root-equivalent, so I didn't use it.
- **SSH tunnel to this workstation itself** (SSH's own cost with no network). The workstation has no saved host key for itself, and I didn't accept one blindly.
- **Mac as the USB/IP client.** Not possible: macOS has no USB/IP client, so the Mac can only pass traffic through.

**Mission checks:**
- **Mailbox:** I replied to the Mac's note with these figures and gaps; the reply was delivered and is in `comms/`.
- **Hardware map:** no rows added, since no device addresses were involved.
- **Checks:** `tools/test-all` was not run; the change is a doc and a standalone tool, which passes a Python syntax check.

Question: 
