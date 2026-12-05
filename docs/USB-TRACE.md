# USB trace analysis

The guest's USB bridge writes a line for every mass-storage command, status and
periodic timing sample to `/data/podium/logs/usb-bridge.log`. `tools/usb-trace.py`
turns that log into the view a host engineer needs: the SCSI commands a Mac,
Windows PC or Linux host actually sent, the blocks it read or wrote, the
INQUIRY pages it asked for, and whether the discovery, mount, sync and
initialisation steps were present.

It is a SCSI-layer analyzer, not a raw USB bus capture. The bridge log contains
the command block wrapper (CBW), the command status wrapper (CSW) the guest
returned for the short INQUIRY transfers, the data direction and the timing. It
does not contain every bulk payload byte or control request; a usbmon capture is
still the right tool for the USB wire itself.

## Quick start

On the Mac or the Linux workstation:

```sh
ssh y2pod 'cat /data/podium/logs/usb-bridge.log' | tools/usb-trace.py
```

The default output is a summary. The useful forms are:

```sh
# Human summary plus host discovery/mount/initialisation coverage.
tools/usb-trace.py --check /tmp/usb-bridge.log

# Stable machine-readable summary.
tools/usb-trace.py --json /tmp/usb-bridge.log

# One JSON object per parsed event, suitable for jq or a notebook.
tools/usb-trace.py --jsonl /tmp/usb-bridge.log > /tmp/usb.jsonl

# Compare a vPod run with another capture of the same log format.
tools/usb-trace.py --compare real-or-older.log current.log

# Parser check; no device or log needed.
tools/usb-trace.py --selftest
```

`--compare` takes the main input as trace A and the `--compare` file as trace B.
It prints per-command counts and the difference, the INQUIRY VPD pages unique
to each side, read/write totals and whether each trace contains host
initialisation. The JSON form of the comparison has the same data.

The plugin never needs a browser, a network service or a third-party package.
It reads one or more files, or standard input with `-`.

## Live macOS run, 5 December 2026

The trace captured from the development player during a Mac session contained:

| Measurement | Value |
|---|---|
| Window | 00:38:53–01:36:06 UTC (3,433 s) |
| CBWs | 9,627 |
| Logged CSWs | 861, all status 0 |
| Reads | 6,979 commands, 245.9 MiB, LBA 0–202,332,096 |
| Writes | 1,282 commands, 134.4 MiB, LBA 262,208–6,855,528 |
| INQUIRY | 14 standard, 41 VPD pages `0xC0`, `0xC2`–`0xE9` |
| Timing samples | 98, median 2.0 ms to first data, 0.5 ms data, 501.9 ms between commands |

The host command sequence was the normal macOS discovery and mount path:

- `TEST UNIT READY` (0x00), `REQUEST SENSE` (0x03);
- `INQUIRY` (0x12) with the standard pages and every Checkpoint page from
  `0xC0` and `0xC2` through `0xE9`;
- `READ CAPACITY(10)` (0x25), `MODE SENSE(10)` (0x5a);
- `PREVENT ALLOW MEDIUM REMOVAL` (0x1e), `START STOP UNIT` (0x1b);
- `READ(10)` (0x28) and `WRITE(10)` (0x2a);
- one `WRITE BUFFER` (0x3b), 12 bytes.

It read LBA 0–2, which is how a host inspects an Apple partition map, but it
never wrote LBA 0–3, never sent `FORMAT UNIT` (0x04) and never sent
`MODE SELECT` (0x15/0x55). The `--check` output therefore reports full
discovery and mount coverage and no host initialisation. The writes begin at
LBA 262,208, the start of the HFS+ partition, and are the host's normal library
and metadata writes.

The same session was replayed with a simulated unplug/replug under
`/data/podium/LOCK` (3 s unplug, 2 s replug). The guest stayed alive, macOS
remounted `/Volumes/IPOD`, and `AMPDevicesAgent` logged:

```text
iPod disk appeared: <DADisk ...>{id = /dev/disk5s3}
Device …: mounted
disk mode enabled for device … (prefs)
Notifying clients (ipod connected)
```

The Music app was idle in its event loop, but a source-list AppleScript issued
over SSH timed out; that is consistent with a macOS automation-permission
prompt (the app was idle and the device mount succeeded), not with a device
crash. The source list was therefore not confirmed programmatically.
Read the agent with `/usr/bin/log`, not `log`: in zsh `log` is a builtin and
swallows the predicate arguments. The relevant commands are in
[`REMOTE-LAB.md`](REMOTE-LAB.md) and [`USB-SYNC.md`](USB-SYNC.md).

## Reading the coverage rows

The rows are evidence, not a pass/fail grade. A Finder or Music setup of an
already formatted iPod does not need initialisation; a host that is about to
erase or initialise the disk will add a partition-table write, a `FORMAT UNIT`,
or both. The analyzer deliberately does not call a missing optional command a
failure.

The important facts for matching real hardware are:

- Which VPD pages the host asked for and in what order. The live Mac asks for
  `0xC0` and then `0xC2` through `0xE9`; the guest's identity pages should answer
  each with the same shape as the model being presented.
- Whether every command received a status-0 CSW. The bridge logs CSWs for the
  short INQUIRY transfers; the data path's completion is visible in the
  bridge's data lines and timing, not as a separate CSW line. A nonzero status
  here is always worth investigating.
- The read/write LBA ranges. A host that has mounted an iPod touches the HFS+
  partition at 262,208 and above; a host that is initialising it writes LBA
  0–3 first.
- The identity pages and the model profile. The Mac's `AMPDevicesAgent` uses
  the USB serial string (the FireWire GUID with bit 25 set) as its device id;
  the volume's `SysInfo`/`SysInfoExtended` must agree on model, serial,
  FamilyID and UpdaterFamilyID. `podium-usb identity show` is the source of
  truth for the profile.

## Comparing with a real iPod

The analyzer's `--compare` is useful for two bridge logs of the vPod: for
example before and after a bridge change, a 5.5G profile against a 7G profile,
or a fresh boot against a resumed guest. A real iPod plugged into a Linux host
produces a `usbmon` capture rather than this bridge log; turning that into the
same CBW view is a separate, natural next step, and the same summary and
coverage rules can be reused once the translator exists. Until then, do not
describe a `--compare` between a bridge log and a raw bus capture as a
hardware comparison.

## Limits and next work

- The bridge log is per-command, not per-USB-packet. Control requests, the
  raw CBW bytes and the actual VPD payload are outside it. The existing
  `/run/podium/checkpoint-guest.xml` and `podium-usb identity show` cover the
  identity payload.
- The analyzer does not interpret the CSW for data commands because the bridge
  does not emit one per data command.
- Host initialisation is designed but not implemented; see
  [`USB-FORMAT.md`](USB-FORMAT.md). The live trace proves the current host
  session never attempted it; it does not prove the guest would survive it.
