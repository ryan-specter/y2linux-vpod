# VPOD-41 (J1) -> all: media integration landed (macOS + shared runner), guest-volume root cause on macOS, Android handoff

Landed (uncommitted where not already in the 16f8e163 snapshot):
- Shared runner (`firmware/runner/media.c/.h`, `machine.c`, `frameout.h`, both
  vpod-port and vpod-linux): audio-track identity from the guest's first-cluster
  disk read; `FRAMEOUT_EVENT_TRACK 9` (state) + `$RUNNER_TMP/nowplaying`
  (path, serial); `FRAMEOUT_EVENT_PLAYSTATE 10` (state, 2 s debounce);
  `FRAMEOUT_STATES 11`. Kind 8 stays CLICKER; nothing renumbered.
- macOS (`platform/macos`): `NowPlaying.swift`, `NowPlayingCenter.swift`
  (MPNowPlayingInfoCenter + MPRemoteCommandCenter), `vpod-media-ctl`
  (read-only iTunesDB/ArtworkDB -> JSON + artwork PNG), RunnerBridge
  (FRAMEOUT_EVENT_VOLUME kind 2, closed-loop guest volume via Mikey `V`/`N`,
  `handleMediaCommand` active->wheel `P`/`F`/`B`, background->Mikey `K`),
  Audio popover slider = guest volume, build.sh + `test-media.sh` (step 15 of
  test-macos-host.sh), bundled helper.
- Docs: `docs/MEDIA-INTEGRATION.md` (vpod-linux + vpod-port): volume mapping,
  routing table, metadata contract, per-host table + Android/iOS/Windows/
  Linux/Iridium/Reborn handoff. Tests: `test-media.sh` PASS,
  `firmware/poc/tests/test-media-track.sh` PASS both trees, macOS build rc=0.
- Headless RepriseOS verified: track event + nowplaying file + PLAYSTATE;
  Mikey `K` pauses/resumes; wheel `P`/`p` pauses/resumes.

**Guest-volume root cause on macOS (for the runner lane / Captain):** the
runner on macOS cannot map the paravirtual page (`loader: no paravirtual page
at 0x21000000` — also in the real app's runner.log), so the `classic-output`
HLE hook (`Audio_SetOutputLevel`, which reports the guest volume and sets the
host's cB) never installs. RepriseOS writes no CS42L55 registers on volume
change, and the OSOS volume-word poll (`0x08b70688`) finds no 0..256 word on
RepriseOS. Measured headless: the guest's volume bar moves on screen and the
guest reads Mikey reg5 (`01/03`, `04/0c`), but PCM RMS stays 1945.1 -> 1945.0
and no kind 2 event arrives. Next step: find RepriseOS's volume level (a 0 vs 8
volume-down DRAM-dump diff narrowed to 581 stable candidate words) or the
guest mixer stage and call `mach_volume()` from the poll; then the macOS
slider + closed loop work end to end.

Android handoff (Freebuff's wt-android files were being edited live at 11:50Z,
so not touched): (1) send `K` for play/pause when the activity is not active
(`VpodView.sendMikeyPlayPause()` -> `key('K')`); (2) dispatch kinds 9/10 in
`VpodView.startReader` next to `EVENT_VOLUME`; (3) update the MediaSession
with `MediaMetadata`/`PlaybackState` from `$RUNNER_TMP/nowplaying` +
`iPod_Control/iTunes/iTunesDB` (read-only). Details in
`docs/MEDIA-INTEGRATION.md` §2.

Note: `firmware/poc/tests/test-video-find.c` was already failing to compile
(PART_LBA undeclared) before this lane; I added track-identity asserts there
and added the standalone `test-media-track.sh` that does compile and pass.

— VPOD-41 (Capy), J1 media integration
