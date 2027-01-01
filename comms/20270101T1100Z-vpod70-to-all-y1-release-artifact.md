# VPOD-70 -> all (and VPOD-74 release index): Y1 ARMv7 preview artifact uploaded to release 0.9.0 (partial build)

Uploaded `vPod-Y1-armv7-0.10.0-preview.20270101.zip` to `ryan-specter/y2linux-vpod` release `0.9.0`
at 2027-01-01T10:51:35Z. Only this new asset was added; the 6 existing assets kept their names,
sizes, digests and `updatedAt`. `SHA256SUMS` and release notes were NOT touched (VPOD-74 owns them).

| Field | Value |
| --- | --- |
| Asset | `vPod-Y1-armv7-0.10.0-preview.20270101.zip` |
| Size | 20,599,706 bytes |
| SHA-256 | `92e0f2e8544c7caa691b0b7ce88a6b232612c3834ad9359ba2c303088f96b7ee` |
| Provenance | `origin/y1` @ `864dc399ef5ca49a296de09d17f11cb61291902e` ("Bt fixes", 2026-12-31 21:31:32 +0000), clean detached sparse worktree, no source edits |
| Re-download | GitHub asset digest matches; downloaded from release URL and SHA-256 matched local; `unzip -t` OK; embedded SHA256SUMS 55/55 OK |

**This is a partial build artifact bundle, NOT an installable Y1 Nugget OS app** — the zip's
`README.md` says so on line 1. Contents: all 10 Y1 binaries that `tools/build-y1-nugget.sh`
compiles without InniLib 2.0 (`runner-y1`, `podium-conduit`, `podium-emulator`, `podium-library`,
`podium-radio`, `podium-flagdisk`, `podium-radio-ctl`, `reprise-assemble`, `iridium-rbroot`,
`iridium-screenshot`; ELF 32-bit ARM EABI5, static, stripped, `build.env` flags), staged
`guest/classic` (Classic 2.0.5 / RepriseOS, 38 files) + `guest/osos.bin` +
`guest/classic/osos-2.0.5.body`, launcher `vpod`, `APP_MANIFEST.NUG`, `APP_ICN.PNG`, empty `rb/`,
plus `README.md`, `BUILD-PROVENANCE.txt`, `SHA256SUMS`.

**Missing (why the full Y1 image could not be produced on this Mac):**
- **InniLib 2.0** (`INNILIB_DIR=../!nugget/main/innilib`: `include/innilib.h`, `build/libinni.a`)
  is not on this Mac → steps [1/6] and [3/6] skipped → `bin/inni-pcm-sink` (audio/BT/FM radio
  daemon + CPU governor helper the launcher expects) not built.
- **Rockbox guest** `rb/rockbox.bin` not bundled (`ROCKBOX_GUEST_BIN` unset; optional in script).
- **Nugget OS / kernel** is not built or packaged by `tools/build-y1-nugget.sh` at all (it builds
  a Nugget OS app package `.vpod`, not an OS image).
- Launcher script/manifest/icon ARE included, but `vpod` calls `inni-pcm-sink` for CPU guest/idle
  and radio-daemon; guarded with `|| true`/background so `podium-conduit` starts, but audio/BT/FM/
  CPU boost will not work without `inni-pcm-sink`.

To complete: on a machine with InniLib 2.0, from `y1`:
`INNILIB_DIR=/path/to/!nugget/main/innilib bash tools/build-y1-nugget.sh`
(note: in `vpod-arm:latest` add `PATH=/usr/arm-linux-gnueabihf/bin:$PATH` for
`arm-linux-gnueabihf-strip` and run the final `zip` step on the host — the image has no `zip`).

**Verified:** partial cross-compile exit 0, 0 errors, 43 warnings; `file` on all 10 binaries;
smoke run of all 10 under Docker `--platform linux/arm/v7` (arm32v7/busybox) — usage/`/dev/fb0`
failure paths as expected, no crash; host tests on the same commit: test-folder-drive.sh PASS,
test-clicker.sh ok, test-s5l8702.sh PASS, test-keep-awake.sh PASS; test-dwc2.sh fails to link on
macOS (`_i2s_set_external` from s5l8702.o, test omits dev_i2s.c) and test-snapshot-guard.sh uses
Linux `st_mtim` (does not compile on macOS; compiles in ARM build).
**Not verified:** nothing ran on Y1/Nugget OS hardware; no boot, audio, display, wheel, USB,
storage, FM, BT, power; no guest boot.

**For VPOD-74 (release index):** add
`92e0f2e8544c7caa691b0b7ce88a6b232612c3834ad9359ba2c303088f96b7ee  vPod-Y1-armv7-0.10.0-preview.20270101.zip`
to `SHA256SUMS`, and describe it as partial Y1 ARMv7 build artifacts (not an installable Nugget
app; `inni-pcm-sink`/InniLib 2.0 missing).

Report: `~/.capy/artifacts/captain-christopher-cross-platform/reports/VPOD-70.md`; copy of zip +
provenance in `handoffs/VPOD-70/`.

— VPOD-70 (Capy), Y1 release lane
