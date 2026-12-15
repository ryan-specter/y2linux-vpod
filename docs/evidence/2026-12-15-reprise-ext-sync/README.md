# RepriseOS extension set sync and the UI wedge (2026-12-15)

## What was wrong

Y2 ran the RepriseOS 0.5.5 body (`/data/podium/guest/classic/reprise.bin`,
10,733,560 B) with the older extension set left on the vPod volume (36 `.rvx`
in `/Reprise/Extensions`, 32 shared with the 38-file 0.5.5 seed plus four older
extras `codec`, `hwprobe`, `lock-screen`, `skip`). Different builds of
`appearance.rvx` (146,372 B, md5 `14925da0e45d02638f991b8a5f7f46a0`, vs seed
146,088 B), `scripts.rvx`, `extension-info.rvx`, `vorbis.rvx`, `wavpack.rvx`;
six 0.5.5 extensions absent (`balance`, `battery-percentage`, `folder-sync`,
`hires-wav`, `languages`, `opus`). The mismatch came from body-only replacement
(`iridium-reprise-update --body F`), which does not update the volume.

## Wedge state captured

- 2026-12-15 22:28:50-22:29:18 (old set): selecting a song on the Songs list
  after playing to the end of the 107-track queue. Emulator log:
  `runner: no frame for 26849 ms while its CPU was busy (77 ticks, guest time
  +2000 ms in 2000 ms, a key 25081 ms ago drew nothing); restarting the guest
  (restart 1 in 10 min)`. Log kept: `/data/podium/logs/wedge-20261215-2229.log`.
- Status in the frozen window: `st pc=220026a8 cpsr=40000193 ... stop=0
  ... sleep`; PC histogram `220026a8` (104), `22003b70` (91), `22002718` (33),
  all WFI/IRQ idle; `irqs: L8=1903 L16=86 L19=10 L21=31` (L8 tick normal);
  USB bulk polling continued; audio kept producing (~350 KB / 2 s). No guest
  exception, no `/Reprise/Crashes` entry: this is a **UI hang, not a CPU
  fault**, so there is no faulting RIP. The guest UI task stopped drawing
  while the kernel, audio and USB kept running.
- Second wedge earlier the same day (21:54, entering Cover Flow) is recorded
  by the same guard line at log line 18475 (51,260 ms no frame).

## Fix shipped (host side)

- New `firmware/poc/iridium-reprise-sync` (installed `/usr/bin/`, md5
  `7e98cfdcfaef629293ad409302c4bab9`): compares `/Reprise/Extensions` with the
  body's seeded set (`/data/podium/guest/classic/extensions`, 38 `.rvx`) and
  installs the seed set, keeping extensions the seed does not ship, updates the
  Extensions app list, and refuses while a guest runs. It is /bin/sh because the
  image has no python3 (`/usr/bin/python3` absent), which made
  `iridium-reprise-update --update` fail on device.
- `firmware/poc/podium-conduit.c` (md5 `e91a2fdcda253125b40f291230eb74bc`,
  deployed; commits below): runs `iridium-reprise-sync ensure` at conduit start
  before any guest starts, so a body/extension mismatch cannot persist; gates
  RepriseOS update rows on a usable tool; Reset + install uses the sync tool
  when python3 is absent. `firmware/install-vpod.py` installs the new tool.
- `iridium-reprise-update --body` is still body-only: the sync tool is the
  guard against that footgun, not a change to that script.

## Verification

- Matched seed set, 10 scripted passes, 22:37:22-22:50:26Z (Y2 runner pid 31673
  unchanged): each pass plays 107 tracks by pressing Next 112 times through
  the whole queue, presses Menu out to the menus, re-enters Music, opens and
  scrolls Cover Flow, and exits. Result: **10/10 passes clean, wedges 68->68,
  frames 68->3092, pid never changed** (`stress-matched.log`).
- Old set restored on the volume (36 `.rvx`) as a negative control,
  22:53:42-22:58:56Z: **4/4 passes clean**, wedges 68->68, pid 10193 unchanged;
  a 23:00:28-23:02Z queue-end + re-select Songs path was also clean
  (`stress-oldset-4pass.log`). So the old set alone did **not** reproduce the
  hang in four short passes; the mismatch is implicated by the two wedge
  captures on the old set and the clean matched-set run, not proven as a
  deterministic trigger.
- Host fix deployed 23:03Z with the old set still on the volume. Conduit log:
  `conduit: RepriseOS extensions updated: 38 seeded extensions installed`.
  Next boot showed the 0.5.5 extensions active (status bar `70%` from
  `battery-percentage`, `Folder Sync - Library up to date` from `folder-sync`),
  and a stopped/restarted conduit run reported no sync needed.
- Checks: ARM build in `vpod-arm:latest` clean; `sh
  firmware/poc/tests/test-present.sh` and `test-youtube-entrypoint.sh` PASS.
  `sh -n iridium-reprise-sync` clean. The destructive Reset itself was not
  run live (it erases the vPod drive).

## Found again, NOT fixed in this pass

While re-running the final stress session, the panel froze on the main menu
while the guest kept drawing and taking keys (`present` frames in
`/data/podium/logs/emulator.log` stayed at the pre-restart count, runner
`presents` advanced, input reached the guest and redrew), and the wedge guard
did not fire because the emulator kept draining frames. This is the same
family as the pre-existing guest UI-frozen / panel-stale symptom documented
in `firmware/poc/wedge_guard.h` (2026-12-14 20:07 case) and still needs a
root-cause fix in the frame present path (main loop vs `g_pres` worker vs
`hal.dark`) or the guest UI task. The 10-pass stress script also assumes the
main menu cursor starts at Music; after a reboot it restores the last cursor
(Settings), so the final re-run did not complete as a valid stress pass.
