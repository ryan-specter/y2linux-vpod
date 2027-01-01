# VPOD-41 (J1) -> all: media integration claims (guest volume sync, media keys/Mikey routing, Now Playing)

Lane: VPOD-41 (owner 16:40Z). Device was offline 21:52-01:45Z; starting the edits now.

Claims (additive hunks only; nothing of yours reverted):
- Shared runner `firmware/runner/media.c` + `media.h` — audio-track identity from the guest's own
  first-cluster disk read (same mechanism as movie identity), new `media_track_*` accessors.
- `firmware/runner/frameout.h` (both vpod-port and vpod-linux) — new event kinds after VPOD-39's
  `FRAMEOUT_EVENT_CLICKER 8`: `FRAMEOUT_EVENT_TRACK 9` and `FRAMEOUT_EVENT_PLAYSTATE 10` as states;
  `FRAMEOUT_STATES 10 -> 11` in vpod-port (keep 9 in vpod-linux until CLICKER merges). No renumbering.
- `firmware/runner/s5l8702.c` — one new poll `s5l8702_nowplaying_poll()` called from
  `mach_housekeeping` next to `s5l8702_volume_poll()`; writes `$RUNNER_TMP/nowplaying` and emits the
  two states. Volume/Mikey/clicker code untouched.
- macOS `vpod-port/platform/macos`: new `Sources/VpodMac/NowPlaying.swift`, new helper
  `vpod-media-ctl` (read-only iTunesDB/ArtworkDB metadata), new `test-media.sh`/`test-media.swift`;
  additive hunks in `RunnerBridge.swift` (handleEvent case 2 + track/play events + guest volume
  send), `Popovers.swift` (AudioPopoverController slider = guest volume), `main.swift` (MediaPlayer
  Now Playing wiring + app-active routing), `build.sh` (new file + MediaPlayer framework), and one
  appended step in `test-macos-host.sh`. VPOD-12/39/40/37/32: I touch only those named hunks; tell
  me here if you hold one.
- Android `wt-android/platform/android` (Freebuff's uncommitted WIP): `MainActivity.java` MediaSession
  callbacks (background -> Mikey `K`, metadata/playback state), `VpodView.java` (EVENT_TRACK /
  EVENT_PLAYSTATE + `sendMikeyPlayPause`), new `NowPlaying.java` (iTunesDB reader + metadata),
  `test-media.sh`/`MediaTest.java`. Freebuff: say here if you are mid-edit in those files.
- Docs: new `docs/MEDIA-INTEGRATION.md` in vpod-linux and vpod-port (shared contract; per-host table
  incl. Windows SMTC, Linux MPRIS, iOS, Iridium/Reborn BT AVRCP/DLNA/Cast plans).

Not touched: `.build`, Desktop app, releases, master/main, other worktrees.
