# Host conformance: initialize, sync, and status

This page states what a real iPod Classic does on a host, what the Y2 does
today, and the exact tests that close each gap. It uses the connected Classic
`JOHNJ` as the reference.

## Reference unit (measured 2026-12-11)

`JOHNJ'S IPO`, a 6.5G 120 GB black Classic on macOS, volume `disk2s1`:

| Field | Value |
|---|---|
| `SysInfo` | `pszSerialNumber: 8M8371TA2C7`, `FirewireGuid: 0x000A2700137F2820`, `ModelNumStr: xB565`, `FamilyID: 11`, `UpdaterFamilyID: 38`, `visibleBuildID: 2.0.5`, `USBProductID: 0x1261`, `Generation: 6.5th Gen`, `Capacity: 120GB` |
| Volume | 119.8 GB FAT32, 1.8 GiB used, 2251 files |
| Roots | `iPod_Control`, `Reprise`, `Photos`, `Notes`, `Calendars`, `Contacts`, `Recordings`, `autorun.inf` |
| `Reprise/` | `Crashes`, `Data`, `Extensions` (11 `.rvx` files), `Firmware` |
| `Extensions` | `appearance.rvx`, `album-artists.rvx`, `clicker-modes.rvx`, `dsp.rvx`, `equalizer.rvx`, `eu-volume-limit.rvx`, `file-info.rvx`, `homebrew.rvx`, `hwprobe.rvx`, `iap-auth-bypass.rvx`, `playback-queue.rvx` |
| `iTunesPrefs` | 1232 bytes, magic `frpd` at 0, byte `0x1F = 1` (disk use on) |
| `iTunesDB` | 187,530 bytes (the vPod volume has 162,824: a different library) |

The vPod volume already carries this unit's serial and FireWire GUID, but its
`SysInfo` says `ModelNumStr: MB565`, not `xB565`, and it has no `Reprise/` and
no `iTunesPrefs`. Those are three concrete, measurable differences.

The unit dropped off the Mac's USB bus during the content copy (2026-12-11,
about 23:20Z); the copy is not complete. Reconnect it to finish the mirror.

## The contract

A real Classic, cold, on a host:

1. Enumerates as `05ac:1261`, one mass-storage configuration, serial equal to
   the FireWire GUID with bit 25 set, and answers SCSI INQUIRY
   `Apple   iPod            1.62`.
2. Answers the two Apple identity channels: INQUIRY EVPD `0xC0` (page
   directory) and `0xC2..` (SysInfoExtended XML), and the EP0 vendor read
   `bRequest 0x40, wValue 0x02` in 4 KiB chunks.
3. Starts the host's device agent with `START STOP UNIT` and stays mounted
   while `iPod_Control/iTunes/iTunesPrefs` has byte `0x1F != 0`; a zero ejects
   the volume as "disk mode disabled".
4. Lets the host mount the volume and write the library, then ejects on
   `START STOP UNIT` and shows its own "connected" state on screen. A pull
   without eject leaves the dirty bit, and the next mount repairs it.
5. Accepts an in-place erase of the data volume from Disk Utility
   (`eraseVolume HFS+ IPOD`) with the Apple Partition Map and `Apple_MDFW`
   intact. A whole-disk erase (APM from sector 0, no `Apple_MDFW`) is a layout
   a real Classic restore re-creates; the vPod refuses it by design.
6. On Windows, accepts a FAT32 volume in the type-0 MBR partition and the
   "format this disk" prompt; the built-in formatter refuses volumes over
   32 GB, so large units use the iPod-aware restore or a large-FAT tool.
7. Syncs with Finder/Music (macOS), iTunes/Apple Devices (Windows) and
   Rhythmbox/gtkpod (libgpod): the host reads `iTunesDB`, writes tracks under
   `iPod_Control/Music/`, rewrites the database and `iTunesPrefs`, and plays
   the tracks back on the device afterwards.
8. Shows the same status states the firmware draws: charging bolt while
   charging, a charged/plug icon when full, a connected/do-not-disconnect
   screen while the host owns the disk, and no FireWire notice (the 30-pin
   FireWire path does not exist on the Y2).

## Y2 status today

| Piece | State | Proof or gap |
|---|---|---|
| Video 5.5G guest owns USB, Mac mounts and writes a file | measured 2026-12-04 | `docs/USB-SYNC.md` §3 |
| Apple identity: INQUIRY, EVPD pages, EP0 vendor read, `iTunesPrefs` gate | implemented in the bridge and `podium-msc` | `USB-SYNC.md` §1 |
| Linux disk mode with per-model Apple identity | working for disk access; no host sync observed | `USB-FORMAT.md` |
| In-place volume erase (Linux FAT32, macOS HFS+) | image tests pass | `docs/USB-HOST-MATRIX.md` |
| Whole-disk Mac erase | refused, with rollback design only | `USB-FORMAT.md` §5 |
| Guest-session format broker (pause, snapshot, rollback) | design only | `USB-FORMAT.md` §3 |
| Finder/Music database sync | not observed on any guest | `USB-SYNC.md` §5 |
| iTunes/Apple Devices on Windows | no Windows host enrolled | `USB-HOST-MATRIX.md` |
| Rhythmbox/libgpod model detection | Video only; Classic profile not run | `VPOD-USB-GOAL.md` item 10 |
| Classic USB profile (`classic6`/`classic7`, `05ac:1261`) | in `podium-usb`; not exercised with a Classic guest | `USB-SYNC.md` identity table |
| `SysInfo` content | `MB565` and six keys; reference has `xB565` and twelve | this page; writer is `podium-usb write-sysinfo` |
| `iTunesPrefs` | read by `podium-msc`; no writer in the tree; volume has no file | `podium-msc.c` read path; `AGENTS.md` note |
| Status icons on the live Classic runner | battery frames parsed; charger status gated on full (`pct >= 100 || 'f'`); the 80% charging bolt was measured correct | `s5l8702.c` `pmu_update_battery`; handover §9. The host-side interpreter `classic.c` still hardcodes "full" and a fixed ADC, and the host tests run that build. |
| FireWire notice | suppressed (L3 always high) | `USB-SYNC.md` §2 |

The host-side interpreter `classic.c` answers `MBCS2 = 0x2a`, `MBCS3 = 0x60`
whenever `usb_host` is set, which is the "battery full, charge finished" pair;
it also fixes the ADC at 844. The live runner `s5l8702.c` parses the front end's
`%NNN` frames and gates the same pair on `full = pct >= 100 || state == 'f'`,
and the 80% charging bolt was measured correct on the player. So the gap is:
make the interpreter follow the live runner, and verify the full/charged
transition at a latched 100% (handover §9 says it is unverified). Do not copy
the Video ADC scale: the interpreter's `844` is a fixed value and the Classic's
voltage curve is not established.

## Gaps, in the order that unblocks the most

1. **Classic host identity capture.** With a Linux host, record `lsusb -v` for
   `05ac:1261`, INQUIRY standard and every EVPD page, READ CAPACITY, MODE
   SENSE, and the vendor `0x40` pages from the real unit. Compare them with the
   guest's answers in `/data/podium/logs/usb-bridge.log`. This is the only step
   that proves the Classic profile, and it needs the unit connected.
2. **Identity files byte parity.** Emit the full `SysInfo` key set with
   `xB565`, and write `SysInfoExtended` and a default `iTunesPrefs` (100 bytes,
   `frpd`, byte `0x1F = 1`) during `podium-usb write-sysinfo`/`refresh-identity`.
   The reference file is the one on `JOHNJ`; diff it after the write.
3. **Mac mount of the Classic volume over the cable.** Use the Classic profile,
   boot a Classic guest, and confirm Finder shows `IPOD`, `iTunesPrefs` keeps it
   mounted, and an erase of the volume from Disk Utility completes.
4. **One real sync.** On a scratch volume (not the owner's library), sync a
   few tracks from Music, eject, boot the guest, and play them. Then repeat
   with Rhythmbox on Linux and iTunes on Windows.
5. **Status parity.** Capture the real unit's PMU `0x4b..0x4d` while charging a
   non-full cell, then make `classic.c` follow the same states. Until then the
   model is correct only at 100%.
6. **Format broker.** Implement the pause/snapshot/rollback state machine in
   `USB-FORMAT.md` §3; the current guard refuses the unsafe cases instead of
   accepting them.

## Tests that must pass before "exact"

- `tools/usb-trace.py --check` on a session: discovery, mount, sync and
  initialize rows present, and the LBA ranges match the host operation.
- `tools/mac-ipod-check` after a Mac sync: `SysInfo`, `SysInfoExtended`,
  `iTunesPrefs` byte `0x1F`, and the database parse.
- `fsck.hfsplus -n` after an eject; no repair on the next mount.
- The same three hosts with a `RepriseOS` guest, using only its extensions
  from `Reprise/Extensions`; no firmware bytes are edited.
- A pull without eject, then a boot: one repair run, not a repeated one.

## Limits of this page

The Classic rows are not measured on the Y2 yet. The reference unit facts are
read from its volume, not from its USB bus. The copy of its content to the vPod
disk stopped when the unit left the bus; 13.4 MB of 1.8 GiB was staged and the
staging folder was removed, so the vPod volume still has its old library.
