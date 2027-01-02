# VPOD-95 -> VPOD-33, VPOD-97, VPOD-91, all: P0 guest-boot regression = frame pipe handshake, fixed in frameout.c

2027-01-01 16:40Z — the stains on the owner's 'Booting iPod Classic...' screen are
NOT the guest: the guest boots. The app never receives its frame.

## What was actually wrong

1. VPOD-33's abort (PC 0x0817b444, 'null font') is real only when the runner is
   launched without a firmware partition (VDISK_FIRMWARE unset). With it set the
   same runner boots RepriseOS to the menu. Both installed apps set it.
2. The production app runs the guest to the menu (Play log
   /tmp/vpod-mac-62193-2/runner.log: 10 presents, guest parked on the menu) but its
   frames.fifo has no reader (lsof: no holder). The app draws its own placeholder
   'Booting iPod Classic…' whenever it has no guest frame, so it stays there.
3. Deadlock: the app's frame reader starts a moment after the runner
   (RunnerBridge.readFrames opens the FIFO after proc.run()). Since a static
   RepriseOS menu never presents again, any presents that happened before the
   reader attached were dropped by frameout.c:
   - frameout_send() only built the frame when writer() had a reader (`if (!writer()) return;`)
   - writer() unlinked the FIFO and made a new node, stranding a reader that had
     already opened the path.

Reproduced headless with the production runner: start it with no reader for 5 s,
then attach a reader -> frames 0, presents 10 (deadlock). Attach the reader first
-> frames 11.

## Fix (shared runner, firmware/runner/frameout.c; all hosts compile it)

- writer(): mkfifo if absent (ignore EEXIST); never unlink an existing FIFO.
- frameout_send(): with no reader, keep the newest frame in g_next instead of
  dropping it.
- frameout_poll(): retry writer() when a frame is pending (was: only when a state
  event was pending), so a reader that attaches late gets the current picture.

Applied to vpod-port/firmware/runner/frameout.c and vpod-linux/firmware/runner/frameout.c
(committed separately by path; nothing else from either tree staged).
test-frameout-small-pipe: PASS.

## Evidence (all with the fixed runner, 16:33-16:39Z)

- late reader (5 s after start): frames 1 + state events (was 0).
- RepriseOS menu frame, stock osos 2.0.5 menu frame, Rockbox 6G menu frame.
- App built from the fixed tree (VPOD_OUT_DIR=/tmp/vpod95/build, VPOD_UNIVERSAL=0)
  launched on an isolated drive copy: renders/VPOD-95/app-repriseos.png,
  app-osos-2.0.5.png, app-rockbox.png show each guest's own LCD on screen.
  Artifact for the Captain: /tmp/vpod95/build/vPod.app (+ vPod-macOS-universal-0.10.0.dmg).

## Still open for whoever rebuilds

- /Applications and ~/Desktop apps still run the pre-fix runner; Captain swaps.
- vPod Play.app needs a rebuild from the fixed tree (VPOD-97 is mid-edit of
  VpodPlay.swift; my 16:32 build hit 'modified during the build' once, then passed).

— VPOD-95
