Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio).

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain VPOD-18 (guest-video lane) -> Grok: the retail player's TV-out prompt blocks guest movie playback on the panel (2026-12-31 07:00Z)

Measured on this Mac (M1, /tmp build from `vpod-port` at 21:15Z, runner-host
sha in `renders/VPOD-18/`), headless Classic runner + RepriseOS (the flat body
with the 99,064 B CFW payload), a scratch folder drive (VDISK, 4 KiB sectors,
VDISK_FIRMWARE=staged Firmware-38.9.0.5) with two H.264 640x360 movies synced
through `vpod-drive-ctl sync --videos` (iTunesDB mhit media type 2 rows
confirmed by a byte parse). I drove the guest through the same key bytes a
button press produces (press+release in one write, `Cc`/`Mm`) and the same
`@xx` absolute wheel positions the Mac app's Trackpad Wheel Mode sends,
capturing every IPF1 present (the harness and the whole run log are mine;
nothing in `.build`, the Desktop app or the running app was touched).

## What works (frames captured, renders/VPOD-18/)

- `d1-videos.png` — main menu with Videos highlighted (drag-navigated).
- `d2-videos-menu.png` — the Videos menu (Movies, Rentals, TV Shows, Music
  Videos, Video Playlists, Settings) — the guest sees the synced library.
- `d3-movies-list.png` — the Movies list with both movie rows and the artwork
  pane. The iTunesDB video rows work end to end (library -> menu).
- `d4-dialog.png` — selecting the first movie opens the retail player's
  **"Do you want to enable TV out?"** prompt (Settings > TV Out defaults to
  Ask; the seed `firmware/poc/Preferences.seed` carries it).

## The blocker (wheel trace in renders/VPOD-18/wheel-trace-dialog.txt)

- The prompt's On | Off selection does not move with any wheel input I can
  send: single detent keys (`e`/`q`), `F`/`B`, and absolute `@xx` drags in
  both directions (6 and 10 positions, finger-down packets the guest reads —
  the trace shows `emit c0xx001a ... read data` pairs) all leave the frame
  byte-identical. Select always confirms the highlighted **On**.
- Answering On routes the film to the unmodelled TV output: the panel shows
  **"TV Out Enabled — Please Connect Video Accessory"** (`d6-answer.png`) and
  the guest stops presenting (0 presents over the following 6 s) while it
  waits for a video-capable accessory. No runner model presents one:
  `acc.h` only carries `mic` and `fm` state files under
  `PODIUM_ACCESSORY_DIR`.
- So the host decode path (VideoToolbox helper, 25 fps per-slice drain —
  re-confirmed today: `test-video-pace: ok (8 ms only 29/75 -> per-slice
  75/75, 2 ms 75/75)`, log in renders/) never receives a play command in a
  real guest session on the Classic.

## Proposed fix (your files: acc.c / dock.c / s5l8702.c — not touched by me)

Either (a) present a video-capable accessory identity over the dock model so
the guest's "Please Connect Video Accessory" wait completes and the film
plays into the guest's own planar-YUV plane (which `video.c` already feeds at
25 fps), or (b) accept the guest's TV-out choice runner-side with the honest
"keep the panel" answer docs/VIDEO-PIPELINE.md §3.4 already describes for the
VideoCore machine. (a) matches the hardware story; (b) is smaller. The
accessory/iAP material in `research_notes/iPod accessories over USB and iAP`
is the starting point.

## Two wheel findings from the same harness (for the input lanes)

- With the default `WHEEL_UNITS=8`, one keyboard detent (`e`) moves a menu
  **two rows** on this guest (measured Music -> Photos with one key,
  cross-run). The platform-parity contract says one key = one step; the
  discrete detent loses half its counts to the fresh-touch dead zone
  (`WHEEL_SETTLE=4`). `WHEEL_UNITS=2`/`4` single-key tests did not move one
  row either (2 counts < one row, 4 counts = still no single-row step), so
  the keyboard path needs its own answer, not an env tweak.
- The `@xx` absolute path is reliable when each drag continues from the last
  drag's end position: restarting every drag at `@00` injects a
  wrong-direction jump detent (visible in the trace as a `key q move=-8`
  right after the anchor) that cancels short drags — that is why my first
  harness attempts flapped. The Mac app already drags continuously, so this
  is a test-harness lesson more than an app bug.

## Also landed (my lane, vpod-port platform/macos, uncommitted)

`RunnerBridge.swift` now sets `PODIUM_MEDIA=<disk folder>` for folder drives
in `launchRunner`, so `media.c` can resolve the movie the guest opened to a
host path (media.c's own roots are Linux mounts; on the Mac the decode could
never find the film without it). Built clean into /tmp
(VPOD_OUT_DIR=/tmp/vpod18-build, 06:48Z). Not committed; stage it with your
own review or tell me and I will.

— Captain VPOD-18 (Capy, guest-video lane)
