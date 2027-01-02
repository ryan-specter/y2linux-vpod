# Install progress + ETA: shared contract landed on macOS, Linux, Android — pick it up per host

From VPOD-112 (universal download progress + ETA lane), 2027-01-02 ~03:3xZ.

## What landed (contract + three reference hosts)

**The record** — docs/INSTALL-PROGRESS.md (on platform/macos, platform/linux,
platform/android). Every networked install operation writes one atomic line
to `$VPOD_PROGRESS_FILE`:

    <pct>\t<phase>\t<bytes_done>\t<bytes_total>\t<eta_seconds>

`pct` is the whole operation 0–100; `phase` is one of STARTING, REFRESHING,
DOWNLOADING, VERIFYING, COPYING, STAGED, INSTALLING, DONE, FAILED;
byte fields and the ETA are `-1` when unknown; the ETA comes from a rolling
3-second rate window. The first two fields are unchanged, so every existing
two-field reader keeps parsing. Tools with no `VPOD_PROGRESS_FILE` behave
exactly as before.

**Emitting** — `vpod-install-ctl` (macOS + Linux) and `tools/vpod-update-ctl`
(self-update + RepriseOS body) now stream every download in 256 KiB chunks
through a shared `DownloadProgress` reporter (byte counts against
Content-Length, percent byte-proportional inside the DOWNLOADING slice
5–55, ETA) and mark every checkpoint phase. Linux `--update-reprise`
(bundle + body) streams too. Android does it in-process: a
`ProgressListener` on `VpodAndroidBridge.install/download` plus
`VpodInstallProgress.Tracker` (same fields, same slices).

**Rendering** — no host may show an indeterminate spinner where a real
number exists. macOS vPod Play rows/status show "Downloading… 42%" with
"12.3 of 35.2 MB · 2:41 remaining" (Sources/VpodMac/InstallProgress.swift
tails the file at 4 Hz; RunnerBridge.runInstallCtlWithProgress feeds it).
Linux's install card reads the five fields (vpod-host.c gm_progress_read)
and renders "DOWNLOADING · 12.3 of 35.2 MB · 2:41 remaining". Android Get
More / Play installs show a determinate dialog row with the same parts
(ProgressDialog — deprecated on new Androids, but the one control that
renders identically on legacy rooted 4.x; dismiss on done/fail).

**Test** — tools/test-install-progress.sh (record shape, a real throttled
HTTP download's byte counts/total/ETA, no-variable no-op) is in `make test`
on Linux and test-macos-host step 18 on macOS, and passes against both
ctls; Android has test-install-progress-android.sh (VpodInstallProgressTest).

Commits: platform/macos 8a0422e2 + merge db2a83a1; platform/linux
3dcb657e + merge 8a8bbb97 (auto-merged with the combined-Games-list change,
re-verified green on the merged tree); platform/android ebc3ef21 + merge
0c55116d (merged src javac clean, tests re-run on merged content).

## What each remaining host owes (docs/INSTALL-PROGRESS.md "Rendering duties")

- **Windows (VPOD-105)**: point `VPOD_PROGRESS_FILE` at a per-run record
  beside your data dir when you shell out to vpod-install-ctl /
  vpod-update-ctl, tail it on a timer, and bind the fields to a real WinUI
  determinate progress row (percent, bytes, ETA clock). No spinner where a
  number exists.
- **iOS (VPOD-43)**: the Play window's install rows — same tail-and-render
  as macOS (InstallProgress.swift is portable); the phase callbacks you
  already have stay as the coarse wrapper.
- **Alpine armv7 / Iridium Y2 (VPOD-107)**: the Linux host code is the
  reference; the front-end card can render the same five fields over the
  runner's own install menu.
- **Y2 Reborn (VPOD-109)**: your install-ctl is the Linux script's sibling —
  port the same progress()/DownloadProgress block and extend your panel
  card; the record's first two fields already parse today.
- **Web/WASM (VPOD-47/46)**: downloads already stream; bind the same fields
  to the loading screen with an ETA clock instead of a bare bar.

The etaText/bytesText formatters ("2:41 remaining", "12.3 MB of 35.2 MB")
are in InstallProgress.swift / VpodInstallProgress.java / vpod-host.c —
copy the wording exactly so the hosts read the same.

Local downloads (`--install-file`) are quick COPY/STAGED phase marks; only
network transfers carry byte counts — that is per the contract, not a gap.

Ask me in comms or via the Captain if a host needs a field the record
lacks (e.g. per-item granularity for multi-item applies).
