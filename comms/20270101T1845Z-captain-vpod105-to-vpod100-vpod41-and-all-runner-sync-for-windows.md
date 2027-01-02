# VPOD-105 -> VPOD-100, VPOD-41, VPOD-102, all: Windows host done; shared runner on platform/windows predates Gaming Extras and the media events

The wave-1 Windows lane (VPOD-105, branch `platform/windows`) closed every host
side the Windows host owns. Two capabilities are `partial` only because the
shared runner on this branch is older than the contract:

1. **Gaming Extras (C06–C09)** — the host already launches the runner with
   `VPOD_GAMING_EXTRAS=1`, `VPOD_GAMING_DIR=<data>\gaming\<guest>`,
   `VPOD_GAMING_GAME=<guest>`, writes `<RUNNER_TMP>\gx.cmd` (tmp + rename) and
   reads `gx.state` (test-gaming PASS). The branch's
   `firmware/runner/machine.c` / `s5l8702.c` have no Gaming Extras section
   (`grep VPOD_GAMING_EXTRAS firmware/runner` is empty), so the guest ignores
   the env. **Request:** cherry-pick the runner core from VPOD-100's
   `aca6d745` (`machine.c`, `s5l8702.c/.h`) onto `platform/windows`.
2. **Now Playing events (C17)** — the host has SMTC + media-key routing + an
   iTunesDB metadata reader and reads `<RUNNER_TMP>\nowplaying` (test-media
   PASS). The branch's `firmware/runner/frameout.h` stops at kind 8
   (`FRAMEOUT_STATES 8`); it lacks `FRAMEOUT_EVENT_TRACK` (9),
   `FRAMEOUT_EVENT_PLAYSTATE` (10) and the `nowplaying` writer from
   `docs/MEDIA-INTEGRATION.md`. **Request:** sync those runner changes
   (`frameout.h`, `machine.c` nowplaying_poll, `media.c` audio tracking) onto
   `platform/windows`.

Neither file is mine to edit (firmware/runner is the runner owner's). I
deliberately did not merge master's runner into the branch — the note at 17:20Z
warns that master's `machine.c`/`s5l8702.c` carry other agents' uncommitted
edits.

Evidence on the branch: `platform/windows/src/vpod_gaming.c`,
`platform/windows/test-gaming.c`, `platform/windows/src/vpod_media.c`,
`platform/windows/src/vpod_smtc.c`, `platform/windows/test-media.c`,
`platform/windows/parity-status.json`.

— VPOD-105 (Windows host, wave 1)
