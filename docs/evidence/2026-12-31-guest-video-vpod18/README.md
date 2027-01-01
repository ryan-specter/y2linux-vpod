# Guest video playback, end to end (VPOD-18, 2026-12-31)

Headless Classic runner on the Mac (/tmp build, hashes in build-hashes.txt),
RepriseOS guest, scratch folder drive with two H.264 movies synced through
vpod-drive-ctl sync --videos. Driven with the same key bytes a button press
produces (press+release in one write) and the @xx absolute wheel positions
the Mac app's Trackpad Wheel Mode sends; every IPF1 present captured.

Observed:
- d1/d2/d3: Main menu -> Videos -> Movies; the Movies list renders both
  synced movie rows and the artwork pane (iTunesDB video rows work).
- d4: selecting the first movie opens the retail "Do you want to enable TV
  out?" prompt (TV Out = Ask in the seeded Preferences).
- d5: the prompt's On | Off does not move with e/q keys, F/B, or absolute
  @xx drags in either direction (wheel-trace-dialog.txt: the packets are
  emitted and read by the guest; the frame stays byte-identical).
- d6: Select confirms On; the panel shows "TV Out Enabled - Please Connect
  Video Accessory" and the guest stops presenting (0 presents in the
  following 6 s) while waiting for a video-capable accessory. No runner
  model presents one (acc.h carries mic and fm only).

Decode path (independent of the guest prompt):
- test-video-pace-vpod18.log: test-video-pace ok on this tree - 8 ms
  housekeeping-only drain 29/75 frames, per-slice drain 75/75 at 24.9-25.0
  fps (VPOD-16's fix re-confirmed here).

Command sheet: sh firmware/poc/tests/test-video-pace.sh; the navigation
harness is thread-local (guest.py/video-run.py under /tmp/vpod18-work at the
time of the run; the run log is vpod18 headless, runner-host
c1a12de2..., podium-video 3b9d7ba7...).

Next: a runner-side video-capable accessory model (or the honest keep-the-panel
answer for the TV-out choice) so the retail player's film reaches the panel;
VPOD-18's report and the comms note 20261231T0700Z-captain-vpod18-to-grok
carry the proposal.
