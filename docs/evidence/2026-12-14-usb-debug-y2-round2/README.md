# USB Debug on the Y2 guest, round 2: the crash loop, the lost database, and the fixed wedge guard

2026-12-14, 20:20–21:10Z. Host is the Mac; the player is the Innioasis Y2 at
`192.168.1.248` over Wi-Fi SSH. The real iPod Classic `000A2700137F2820` stayed
on the Mac's USB bus and was not driven. Every observation below is from the
player's own panel (`tools/panel-shot`), its logs, or the vPod volume mounted
with `iridium-vpod mount`.

## 1. Result first

| Question | Answer from this pass |
| --- | --- |
| Is there a `USB Debug` row on the guest? | **No.** The Settings list ends `Language, Legal, Reset Settings`; at the start of the pass it still carried the core's own `CFW Info`, `Extensions` and `Update RepriseOS` rows, and by the end **all three were gone**. |
| Is `usb-debug.rvx` on the guest's volume? | **Yes**: `usb-debug.rvx` 10,524 B at `/Reprise/Extensions`, one of 37 files. |
| What refuses it? | **Not reached.** The core stopped publishing the Extensions screen at all after the crash described in §2, so its per-package failure byte could not be read from the screen. |
| Did the lockup happen again? | Yes, twice, and both had a named cause (§1.1 and §2). |
| Is the guard's give-up fixed? | **Yes**, in code, tested on the host, built and deployed; recovery was proved by forcing a wedge (§4). |

### 1.1 The 20:07 lockup, in one line

`podium-conduit` and `podium-emulator` were **both gone** with the panel holding
a stale frame and the backlight at `2/32`. Nothing supervises the conduit, so a
guest that the wedge guard stopped (or a front end that exits) leaves a dead
panel until a person reboots. This pass also found the guest's own boot race:
the panel can sit on `Starting RepriseOS / Loading system...` for 30–60 s with
`presents 0`, and a key sent into that window is swallowed.

## 2. The crash that removed every extension row

On a normal boot the guest showed the core's own Settings rows and the
Extensions screen reported **37 installed** (`extension-list-37.png`,
`Usage 200.3 KB Used`, `Effects 8`, `Media 14`, `System 10`, `Libraries 1`).
Opening one entry showed the per-extension page this firmware draws for a
working package (`extension-detail-working.png`, `Compressor 0.1.5`).

Minutes later the same boot drew Apple's crash screen:

```
WE RAN INTO AN ERROR
SURROUND
CENTER WILL RESTART WITHOUT THIS EXTENSION
REPORT WILL BE SAVED AFTER RESTART: /REPRISE/CRASHES/65BDDCDF.TXT
```

(`y2-after-surround.png`.) Center was pressed and the guest restarted without
`surround`. `/Reprise/Crashes` on the volume is **empty** — the report the
screen promised was never written, because the guest's writes go to the
front end's in-RAM overlay and the restart discarded it.

After that restart the Extensions screen reported **2 installed** and then, on
the next boot, **none**: the Settings list was plain Apple
(`About, Shuffle, …, Language, Legal, Reset Settings`, `nav6.png`), the pane
read `iPod` with `No Music`, and the core's own rows were absent. This is a
RepriseOS-side failure state, not a missing package: the volume still held 37
extensions and a clean FAT (§3).

**Open:** why the core stops publishing its screens after a crash restart. The
next measurement is the core's own setting store (below) and a boot with
`surround` deleted from the volume.

## 3. The library database was missing, and the volume was fine

While the guest was stopped, the volume was mounted read-only
(`iridium-vpod mount /tmp/vp ro`; the tool refuses while a guest runs:
`the drive is on USB; not mounting` / `an iPod system is running`). What it
showed:

- `/Reprise/Extensions` — **37** files including `usb-debug.rvx`,
  `skip.rvx`, `lock-screen.rvx`, `extension-manager.rvx`.
- `iPod_Control/Music` — 1.1 GB, `F00 F01 F02 …` intact.
- `iPod_Control/iTunes/iTunesDB` — **absent**. 38 `FSCK00xx.REC` orphans sat in
  the root (32 KiB to 134 MB), the signature of an `fsck.fat` repair after an
  unclean unmount.
- `/Reprise/Data/Extensions/extension-manager/{installed.txt,result.txt}` —
  written by our own Extras app at 20:13 from inside the guest:
  `37 extensions, 6 games`.

The FAT itself is **clean**: `fsck.fat -n` on the volume (loop device at
`iridium-vpod offset` = 16,777,216) reported
`6307 files, 183862/3160154 clusters` and no errors.

Repair attempts, in order, all with the guest stopped:

1. `iridium-vpod sync` — `podium-library: 114 tracks`, new `iTunesDB` 71,366 B.
   The guest still showed `No Music`.
2. Copied the newest signed backup over it:
   `/data/podium/backup/iTunesDB.b-signed` (187,530 B, 2026-12-13 08:44); the
   current file was kept as `/data/podium/backup/iTunesDB.sync-20261214`.
   After a cold boot the guest **still** showed `No Music`
   (`no-music-after-cold-boot.png`).

So the guest refuses a database that the host tools consider valid and that
this same unit read at 20:30. That points at the OS-side gate of §2, not at
the FAT or the DB bytes.

### 3.1 The guest treats every boot as a first boot

Four consecutive boots drew Apple's **Language** screen, and choosing English
reached the menu only for the next boot to ask again; the pane stayed `iPod /
No Music` and the clock was not carried over. The guest's own settings writes
go to the front end's in-RAM overlay, so they are discarded on every restart,
and a guest that reads `No Music` also has no database to show. What the guest
*does* read is its volume: `ata=905` commands, 25+ presents per boot, and a
panel that responds to Center on the Language screen. This is the same class of
fault as §2 (RepriseOS/OS state not surviving a restart) and it is why the
`USB Debug` row cannot be assumed present after a restart.

The boot window is also hostile to automated input: `Starting RepriseOS /
Loading system...` can hold the panel with `presents 0` for 30-60 s and keys
sent then are swallowed. Every navigation in this pass waited for a captured
frame first.

## 4. The wedge guard: the give-up path, fixed and proved

`firmware/poc/podium-emulator.c` stopped the guest after the fourth warm
restart in ten minutes and left a splash on the panel. A warm restart resumes
the snapshot the stall froze in, so the same stall comes straight back: the
observed log was `restart 3 in 10 min`, `restart 4 in 10 min`, then
`runner: stopped`.

The fix:

- `firmware/poc/wedge_guard.h` gains `wedge_needs_cold_boot(restarts, cold_tried)`:
  past three warm restarts the guest gets **one boot from reset**
  (`PODIUM_COLD_BOOT=1`, the snapshot discarded) instead of being stopped.
  Only a stall after that cold boot stops the guest, and only once per front
  end run.
- `podium-emulator.c` uses it, logs
  `runner: warm restarts did not clear the stall; booting from reset without the snapshot`,
  and unsets the flag after the child has exec'd so later starts keep their
  snapshots.
- `firmware/poc/tests/test-wedge-guard.c` covers it: three warm restarts do not
  cold boot, the fourth does, and a guest that has already had its reset boot
  is not given another.

### Proof on the player

A wedge was forced on a healthy guest: `kill -STOP <runner-y2>`, then one key
(so a press had no answer), with a delayed `kill -CONT` as a safety net. The
guard's own log:

```
runner: no frame for 63172 ms while its CPU was busy (0 ticks, guest time +0 ms
in 2000 ms, a key 25521 ms ago drew nothing); restarting the guest
(restart 1 in 10 min)
runner: its log is kept as /data/podium/run/runner-wedge.log
```

The runner pid changed (23256 → 27909), the panel went
`Restarting RepriseOS / Loading system...` on its own and the progress bar
advanced, with no key and no SSH input after the one press
(`wedge-before.png`, `wedge-after.png`, `wedge-live.png`). The guest reached
its menu again and kept taking keys.

## 5. USB and the panel

- `podium-usb status`: `disk: off`, `port: bridge`, functions `ecm.usb0` only.
  The guest still shows Apple's `Connected / Eject before disconnecting`
  whenever its USB sees that host — it is the runtime presenting a host, not a
  Mac. To get the panel back for testing, `/run/podium/usb-cable-sim` was
  written `0` and Menu/Enter pressed: `Ejecting` → `OK to Disconnect` → menu.
  That key is a test switch, not a product path; RepriseOS's own USB Debug
  extension is what should suppress the screen, and it is not loading (§1).
- `usb_bridge_cable()` re-reads that file every 250 ms
  (`firmware/runner/usb_bridge.c`, `USB_CABLE_SIM_FILE`), and
  `firmware/poc/podium-usbd` names a lingering `0` when its bridge times out.
- `/sys/class/udc/musb-hdrc.4.auto/state` was not attached at any point; the
  Mac's USB tree never showed a second Apple device. **The one physical action
  still needed is the Y2's USB-C data port on the Mac.**
- The debug identity is live: `emulator.log` prints
  `usb: debug identity VPOD-DEBUG-0001` from
  `/data/podium/flags/manual/debug_serial`, so a vPod can hold its own serial
  beside the real iPod.

## 6. Files changed in this pass

| File | Change |
| --- | --- |
| `firmware/poc/wedge_guard.h` | `wedge_needs_cold_boot()` with the reasoning and the 20:07 case |
| `firmware/poc/podium-emulator.c` | cold-boot-once branch in the guard; `wedge_cold_tried`; env unset after exec |
| `firmware/poc/tests/test-wedge-guard.c` | four assertions for the cold-boot policy |

Deployed: `/usr/bin/podium-emulator` md5 `9bf39fd400b3d8aa0c47f01dc787bd40`
(previous kept as `podium-emulator.prev-wedge-cold`, `868d1639eed52e05a1f15b559a7fd026`).

## 7. Commands used

```
tools/panel-shot OUT.png --host y2pod
start-stop-daemon -S -b -x /usr/bin/iridium-testkeys -- /run/iridium/keys
echo "down wait:500 down wait:500 enter" > /run/iridium/keys
printf 0 > /run/podium/usb-cable-sim          # hide the host from the guest
podium-usb disk off                          # remove the disk export
iridium-vpod mount /tmp/vp ro                # only while no guest runs
iridium-vpod sync                            # rebuild iTunesDB (114 tracks)
iridium-vpod offset                          # 16777216 = the volume's byte offset
losetup -o 16777216 /dev/loop0 /dev/mmcblk1p2 && fsck.fat -n /dev/loop0
sh tools/build-poc.sh
cc -I firmware/poc -o /tmp/twg firmware/poc/tests/test-wedge-guard.c && /tmp/twg
```

## 8. Still open

1. **USB Debug row.** The core must publish the Extensions screen again before
   its per-package failure byte can be read. The narrowed candidates are the
   core's own state after the `surround` crash and a boot with `surround.rvx`
   removed from the volume; the version gate (api 2.6 / min 2.5 for
   `usb-debug.rvx` against a 2.6 core) is *not* proven to be the cause and the
   evidence from this pass does not support re-packing it yet.
2. **Music.** `No Music` survives a rebuilt and a restored signed database with
   a clean FAT, so the guest's OS-side state (§2) is the suspect.
3. **Crash reports.** `/Reprise/Crashes` stays empty because the overlay is
   discarded; keeping a crash report means flushing it before the restart.
4. **Conduit supervision.** Nothing restarts the front end after it exits; the
   20:07 dead panel had no process at all. A respawn policy with backoff is the
   missing piece and is not in this tree yet.
5. **USB passthrough** still needs the Y2's USB-C data port on the Mac.
