# Media integration: guest volume sync, media keys, Now Playing

Owner ask (2026-12-31 16:40Z): volume from inside the guest must work and the
host's volume control must show the guest's level and change it; media keys,
headphone buttons and lock-screen / Control Center controls must drive the
guest (Click Wheel buttons when the app is active, Mikey inline-remote signals
when it is not); and Now Playing metadata (title, artist, album, artwork) read
from the drive's own library must appear wherever the host shows media
(macOS Control Center, Android media session, Windows SMTC, Linux MPRIS,
Bluetooth AVRCP / DLNA / Casting on Reborn/Iridium). "vPod" / "vPod Play" is
the fallback when the guest cannot say what is playing.

This is the shared contract. The runner is firmware-neutral: every host gets
the same events and sends the same input bytes (`docs/PLATFORMS.md`).

## 1. Guest volume sync

### Signals

| Direction | Signal | Meaning |
| --- | --- | --- |
| Guest -> host | `FRAMEOUT_EVENT_VOLUME` (kind 2, also a replayed state) | `left \| right << 16`, attenuation in cB relative to the guest's full scale; `0xffff` = mute |
| Host -> guest | input bytes `V`/`v` (volume up press/release), `N`/`n` (volume down press/release) | the Mikey inline-remote volume events; the guest applies them on every screen |
| Guest -> host | `FRAMEOUT_EVENT_PLAYSTATE` (kind 10, state) | 1 playing, 0 paused/stopped (2 s of continuous audio required, so a UI beep is not playback) |

The guest's own level is linear amplitude 0...256, reported as attenuation:
`cb = -2000 * log10(level / 256)` (rounded). Each volume-key press moves the
guest level by **2**.

### Mapping

- **vPod slider (guest level, all hosts' own UI):** `percent = 10^(-cb / 2000)`
  (`0` at mute, `1` at 0 cB). This is the same level the guest's own volume bar
  shows. Target level for a slider percentage: `round(percent * 256)`.
- **OS media volume on single-task hosts (Android, iOS, Reborn/Iridium system
  volume):** map the guest's dB to the OS's own taper; Android uses the 60 dB
  taper: `frac = clamp(1 + db / 60)` with `db = -cb / 20`, mute = 0, and writes
  `STREAM_MUSIC` (already implemented in `MainActivity.onVolume` /
  `syncDeviceVolume`). The audio track stays at full scale when the stream sync
  succeeds so volume is not applied twice.
- **Host output gain:** unity. The listener volume is the guest's own; the host
  must not attenuate a second time (`RunnerBridge` now starts CoreAudio at 1.0;
  the host mute button is a separate, guest-independent mute).

### Host slider -> guest (closed loop)

A slider move does not set an output gain. The host keeps the target percent
and, every 40 ms, compares the guest's last reported level with the target:

- `target - level >= 2` -> send `Vv` (one press+release pair);
- `level - target >= 2` -> send `Nn`;
- otherwise stop.

One press per tick, so the guest's own Mikey poll (10-20 ms) sees every click;
the guest's next `FRAMEOUT_EVENT_VOLUME` closes the loop, so the slider never
runs ahead of the guest. A volume limit stops the guest at its cap; after 15
ticks without a new report the controller stops. Reference implementation:
`platform/macos/Sources/VpodMac/NowPlaying.swift` (`GuestVolume`) and
`RunnerBridge.setGuestVolume(percent:)`.

### What is verified, and the open defect

Verified headless on the production runner + RepriseOS (2027-01-01, macOS,
folder drive with two 90 s tracks; scratch driver, evidence in
`renders/VPOD-41/`):

- The guest's in-playback volume bar moves with the Click Wheel on Now
  Playing (snapshot `s6-nowplaying-up4.png`), and the guest reads the Mikey
  volume events (`mikey: rd 5 -> 01/03/04/0c` in the runner log).
- **The guest's volume does not change the audio on macOS and no volume event
  is emitted.** PCM RMS before/after 8 volume-down presses is unchanged
  (1945.1 -> 1945.0), no `FRAMEOUT_EVENT_VOLUME` arrives, and the runner logs
  no codec register writes (`CODEC_TRACE`).
- Root cause: on macOS the runner cannot map the paravirtual page
  (`loader: no paravirtual page at 0x21000000`, logged by the real app's
  runner too), so the `classic-output` HLE hook that intercepts
  `Audio_SetOutputLevel` and reports the guest volume never installs. The
  codec-register watcher (`codec_write`) never fires for RepriseOS (its
  volume path writes no CS42L55 registers), and the OSOS volume-word poll
  (`OSOS_VOLUME_WORD 0x08b70688`) finds no 0..256 word on RepriseOS (the
  RepriseOS body's RAM layout differs from OSOS 2.0.5).
- On hosts where the paravirtual page exists (Y2/Iridium with root), the
  `classic-output` hook already reports the guest volume to the host; the same
  `FRAMEOUT_EVENT_VOLUME` contract applies.
- **Open work (runner, shared):** observe RepriseOS's volume level (find its
  volume object the way `OSOS_VOLUME_WORD` was found: diff two DRAM dumps
  around a volume change — a first pass on macOS gave 581 stable candidate
  words, not yet narrowed; the guest's own mixer stage is another candidate
  for applying attenuation) and either report it through `mach_volume()` or
  apply it in the runner. Until then the host slider, mute and media keys
  work, the slider mirrors whatever the runner reports, and the guest's own
  volume bar moves without audible effect on macOS.

### Cross-check (VPOD-50 audio-smoke, 2027-01-01 12:48Z)

VPOD-50 independently measured the same defect on the same runner-host binary
and env contract: the guest volume bar moves (~55%) while PCM RMS does not
change (4853.1 -> 4830.2, -0.04 dB), and `pv_init()` cannot map the
paravirtual page with PROT_EXEC at 0x21000000 on macOS (`loader: no
paravirtual page at 0x21000000`, `mmap DRAM @ 0x08000000 ... Operation not
permitted`, no `hooks:` lines). Their suggested fix: allow the PV page on
macOS (MAP_JIT / `pthread_jit_write_protect_np`) or apply the guest's volume
without the PV page. Either way the `classic-output` hook (or an equivalent
RepriseOS volume observation in `nowplaying_poll`) is the missing piece; once
`mach_volume()` is called with the guest's level, `FRAMEOUT_EVENT_VOLUME`
reaches every host and the macOS slider/closed loop work end to end.
Evidence: `~/.capy/artifacts/captain-christopher-cross-platform/reports/VPOD-50.md`.

## 2. Media controls (Now Playing / media keys)

### Runner input bytes

| Command | Active app (foreground) | Background (not interacted) |
| --- | --- | --- |
| Play/Pause | `P` press, `p` release (Click Wheel Play button) | `K` (Mikey center-button click) |
| Next | `F` press, `f` release (Click Wheel Next) | `F`/`f` (see note) |
| Previous | `B` press, `b` release (Click Wheel Previous) | `B`/`b` (see note) |
| Volume up/down | `V`/`v`, `N`/`n` (Mikey volume) | `V`/`v`, `N`/`n` |

Note: the Mikey chip carries center and volume only — `docs/CLASSIC-6G.md` §4
and Rockbox's `ipod6g/mikey-6g.c` show reg5 volume edges and reg4/reg6 center
press/release, no next/previous channel. Multi-click on center (double = next,
triple = previous) is an inline-remote convention the guest firmware has to
count; it is not modelled or verified here, and sending two `K` to a guest that
does not count clicks would toggle play/pause twice. Next/previous therefore
stay Click Wheel buttons, which every guest handles globally while audio plays.
The play/pause split is what the owner asked for and is verified below.

Play/Pause routing rule: `active = NSApp.isActive` on macOS (the app is
frontmost and receiving input). `MediaKeys.action(for:active:playing:)` also
suppresses a no-op command (`play` while already playing, `pause` while
paused), using `FRAMEOUT_EVENT_PLAYSTATE`.

### Verified (headless, RepriseOS, 2027-01-01)

- `K` (Mikey center click) paused playback (`kind 10 = 0`) and a second `K`
  resumed it (`kind 10 = 1`).
- `P`/`p` (Click Wheel Play) paused and resumed playback the same way.
- `MIKEY_TRACE` shows the guest polling reg5/reg6 and reading the events
  (`rd 6 -> 2b` for a click, `rd 5 -> 04/0c` for volume).

### Host wiring

- **macOS (implemented, `platform/macos`):**
  `NowPlayingCenter.swift` registers `MPRemoteCommandCenter` play, pause,
  togglePlayPause, nextTrack, previousTrack, stop and publishes
  `MPNowPlayingInfoCenter` (title, artist, album, duration, artwork,
  `playbackRate` 1.0/0.0, `playbackState` playing/paused/stopped). Seek is not
  advertised (`changePlaybackPositionCommand.isEnabled = false`): the guest
  contract has no position or seek. Commands go to
  `RunnerBridge.handleMediaCommand(_:active:)`, which applies the routing
  table. `AppDelegate.applicationDidBecomeActive/ResignActive` updates the
  active flag. macOS 13+; built universal (arm64 + x86_64).
- **Android (in `wt-android`, Freebuff's lane):** `MainActivity.setupMediaSession()`
  already routes play/pause/next/previous to `VpodView.sendPlayPause/Next/Prev`
  (wheel keys). Handoff to reach parity: (1) track active state (`onResume`/
  `onPause` or `hasWindowFocus`) and send `K` for play/pause when the activity
  is not active (`VpodView.sendMikeyPlayPause()` -> `key('K')`); (2) update the
  session with `MediaMetadata` (title/artist/album/artwork) and
  `PlaybackState` (STATE_PLAYING/STATE_PAUSED) from the new `FRAMEOUT_EVENT_TRACK`
  (9) / `FRAMEOUT_EVENT_PLAYSTATE` (10) events and the runner's
  `$RUNNER_TMP/nowplaying` file, reading `iPod_Control/iTunes/iTunesDB` on the
  drive read-only; (3) `VpodView` should dispatch kinds 9 and 10 in its
  `startReader` loop next to `EVENT_VOLUME` (2) and call new
  `onTrack()`/`onPlayState(boolean)` listener methods.
- **iOS (plan, `wt-ios`):** `MPNowPlayingInfoCenter` + `MPRemoteCommandCenter`
  in the app target (same model as macOS), `AVAudioSession` category
  `.playback` already for background audio; routing active -> wheel bytes
  (`P`/`F`/`B`), background -> `K` for play/pause; metadata from the same
  `nowplaying` file + iTunesDB (Swift port of `vpod-media-ctl`, or a shared C
  helper built into the runner). `NSApp.isActive` equivalent:
  `UIApplication.shared.applicationState == .active`.
- **Windows (plan):** SMTC via `SystemMediaTransportControls`
  (`Windows.Media`): set `MediaPlaybackStatus`, `DisplayUpdater` title/artist/
  album/thumbnail, handle `Play`/`Pause`/`Next`/`Previous`/`Stop` buttons ->
  same routing table; events kind 2/9/10 arrive through `frames.fifo` as on
  every host.
- **Linux / Alpine (plan):** MPRIS2 on the session bus
  (`org.mpris.MediaPlayer2.vpod`, `org.mpris.MediaPlayer2.Player`:
  `PlayPause`, `Next`, `Previous`, `Stop`, `Metadata` with `mpris:trackid`,
  `mpris:length`, `xesam:title`, `xesam:artist`, `xesam:album`,
  `mpris:artUrl`), same routing; no D-Bus on a bare Iridium panel -> the Y2
  host maps hardware/Bluetooth AVRCP keys straight to the input bytes.
- **Iridium / Reborn (Y2, plan):** the Y2 host already maps headset jack
  events and physical volume keys to Mikey registers (`docs/CLASSIC-6G.md` §4);
  add Bluetooth AVRCP (BlueALSA `podium-btvol` already writes the headset's
  absolute volume) transport events to the same bytes, and publish Now Playing
  metadata to AVRCP (`AVRCP 1.6` metadata), DLNA (UPnP `AVTransport` /
  `ConnectionManager` metadata) and Casting where the Reborn SDK provides it.
  Until the Reborn SDK exposes a media session API, publish `vPod` /
  `vPod Play` and the guest volume percentage; the track metadata source is the
  same iTunesDB lookup.

## 3. Now Playing metadata

### Runner (shared, firmware-neutral)

`firmware/runner/media.c` already follows the guest's own disk reads on the
FAT32 volume to identify a movie. It now also records audio files (`.mp3`,
`.m4a`, `.aac`, `.wav`, `.aif`, `.aiff`, `.m4b`, `.alac`): the first read of an
audio file's first cluster is the guest opening that track.
`media_track_serial()` counts opens, `media_track_path()` returns the
volume-relative path (e.g. `iPod_Control/Music/F08/song.mp3`).

`machine.c` polls it every 200 ms (`nowplaying_poll`):

- When the path changes, it writes `$RUNNER_TMP/nowplaying` atomically
  (line 1 the path, line 2 the serial) and emits `FRAMEOUT_EVENT_TRACK` (9, a
  replayed state) with the serial. A re-read of the same track's first cluster
  (the guest streams it that way) is not re-announced.
- `FRAMEOUT_EVENT_PLAYSTATE` (10, state) reports 1 after 2 s of continuous
  audio and 0 when the guest stops.
- `FRAMEOUT_STATES` is 11; kinds 9 and 10 sit after kind 8
  (`FRAMEOUT_EVENT_CLICKER`). No existing kind was renumbered.

### Host lookup (read-only)

`platform/macos/vpod-media-ctl` (Python 3, no dependencies) reads the drive's
`iPod_Control/iTunes/iTunesDB` and `iPod_Control/Artwork/ArtworkDB` +
`F<fmt>_N.ithmb`, never writing to the drive:

```
vpod-media-ctl track <drive> <volume-path> [--artwork-out FILE]
vpod-media-ctl nowplaying <runner-tmp> <drive> [--artwork-out FILE]
```

Output JSON: `ok`, `title`, `artist`, `album`, `genre`, `duration_ms`,
`track_path`, `artwork_id`, `artwork` (PNG path). Location matching is
case-insensitive and accepts the colon form (`:iPod_Control:Music:...`);
a unique basename match is the fallback; an unknown track is `ok: false`, never
a guess. Artwork: RGB565 little-endian formats 1055 (128x128), 1060 (320x320)
and 1061 (55x55 in 56-wide rows) converted to PNG.

macOS (`main.swift` `refreshNowPlaying`): on `FRAMEOUT_EVENT_TRACK` the app
runs `vpod-media-ctl track <drive> <path> --artwork-out <dataDir>/media/vpod-nowplaying.png`
on a background queue and hands the decoded `TrackMetadata` to
`NowPlayingCenter`. Without metadata the model publishes `vPod` / `vPod Play`
(artist only while playing), and clears Now Playing when nothing is playing
and no track is known. Android/iOS read the same `nowplaying` file and
iTunesDB; the format is documented above so a native parser matches the same
fields.

## 4. Per-host status

| Host | Volume slider mirrors guest | Host volume drives guest | Media keys | Now Playing metadata | Verified |
| --- | --- | --- | --- | --- | --- |
| macOS | code done (kind 2) | code done (V/N closed loop) | MediaPlayer + routing done | iTunesDB/ArtworkDB via vpod-media-ctl | logic + helper tests PASS; app build OK; runner events/keys verified headless; guest volume defect open (see §1) |
| Android | done (Freebuff: STREAM_MUSIC sync) | volume keys -> V/N done | MediaSession -> wheel keys done; background K + metadata handoff | handoff (Java parser) | not run on device |
| iOS | plan | plan | plan (MPRemoteCommandCenter) | plan | not built |
| Windows | plan | plan | plan (SMTC) | plan | not built |
| Linux/Alpine | plan | plan | plan (MPRIS2) | plan | not built |
| Iridium / Reborn (Y2) | Mikey hook when PV is available | Mikey keys | AVRCP/headset plan | AVRCP/DLNA/Cast plan | not on device |

## 5. Tests

- `platform/macos/test-media.sh` (step 15 of `test-macos-host.sh`): runs
  `test-media.swift` against `NowPlaying.swift` (volume mapping, closed-loop
  step and press counts, routing table, metadata JSON, Now Playing model and
  fallback) and checks `vpod-media-ctl` against a synthetic iTunesDB +
  ArtworkDB (metadata, 320x320 PNG, unknown track, empty nowplaying file, and
  byte-identical databases after the lookups).
- `firmware/poc/tests/test-media-track.sh` (both trees): synthetic FAT32 volume
  fed through `media_disk_read`; folder reads identify nothing, the first read
  of `song.mp3` is the track, a movie read does not move the track, a non-media
  file is ignored, a repeat read advances the serial, `media_init()` resets.
- Headless runner scenario (evidence, not a committed test): boot RepriseOS,
  play a track, check `nowplaying` + kind 9/10, `K` pause/resume, `P`/`p`
  pause/resume, volume keys, guest volume bar snapshot.
