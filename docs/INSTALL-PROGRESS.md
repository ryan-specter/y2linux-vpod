# Install progress contract: bytes, percent, phase and ETA on every host

Every networked operation a user waits on — a firmware (RepriseOS body +
core extensions) update, a RepriseOS homebrew or click-wheel game install,
an extension install, a catalog refresh, a self-update — reports its live
progress through one mechanism, and every host renders it as a determinate
progress row with a computed ETA. **No host shows an indeterminate spinner
where a real number exists.**

The contract has two halves: the record the install tools emit, and the
rendering every host owes the user.

## The record

A progress-emitting tool writes one line to the file named by the
environment variable `VPOD_PROGRESS_FILE`:

    <pct>\t<phase>\t<bytes_done>\t<bytes_total>\t<eta_seconds>

- `pct` — 0–100, the whole operation (not just the current download).
- `phase` — UPPER_SNAKE, one of the phases below.
- `bytes_done`, `bytes_total` — byte counts for the transfer in flight;
  `-1` when the tool cannot know them.
- `eta_seconds` — whole seconds remaining for the transfer in flight,
  computed from a rolling 3-second rate window; `-1` when unknown (no
  total yet, or fewer than two rate samples).

The line is rewritten atomically (write `path.tmp`, rename over `path`),
so a host never reads half a record. Tools without `VPOD_PROGRESS_FILE`
in their environment behave exactly as before and write nothing. Readers
that only want the two fields this record started with
(`<pct>\t<phase>`) keep parsing it; the numeric tail is additive.

Tools emit the record with a shared `progress()` helper (each helper
script is self-contained by design) and stream every download through a
shared `DownloadProgress` reporter that counts bytes per 256 KiB chunk,
derives the whole-operation percent from the phase's slice, and computes
the ETA. A host that runs these helpers as subprocesses points
`VPOD_PROGRESS_FILE` at a per-run record file and tails it.

## Phases

| Phase         | Meaning                                              |
|---------------|------------------------------------------------------|
| `STARTING`    | the host has accepted the request, the tool has not run yet |
| `REFRESHING`  | catalog metadata is being re-fetched                 |
| `DOWNLOADING` | a package is downloading (byte counts + ETA live here) |
| `VERIFYING`   | the downloaded package's checksum is being checked   |
| `COPYING`     | a local file is being copied into the staging folder |
| `STAGED`      | the package waits for the apply/restart step         |
| `INSTALLING`  | staged payloads are being written into the drive     |
| `DONE`        | finished (`pct` 100)                                 |
| `FAILED`      | failed (`pct` 100, the host shows the tool's error line) |

Host-side coarse labels (macOS vPod Play's `staging`/`applying`/
`restarting` phase callbacks, VPOD-97) stay: they wrap the host's own
steps around the tool run. A record maps onto them — `DOWNLOADING`,
`VERIFYING`, `REFRESHING`, `STAGED` are staging; `COPYING`, `INSTALLING`
are applying — but wherever a record exists it wins over the canned
phase fractions, because it carries the real percent.

The percent map a staged install follows (the DOWNLOADING slice is
byte-proportional inside 5–55):

    REFRESHING 5 → DOWNLOADING 5–55 (bytes) → VERIFYING 55 (70 for an
    update-all stage) → STAGED 75 → INSTALLING 80–95 (per item) → DONE 100

## Rendering duties (every host)

While an install or download runs, each active operation gets one visible
progress row with:

- the phase in words ("Downloading…") and the real percent,
- the byte counts when known ("12.3 of 35.2 MB"),
- the ETA when known, as a clock, e.g. "2:41 remaining" (hours as
  h:mm:ss), never a bare spinner.

A phase without numbers (VERIFYING, INSTALLING) keeps its last percent
and shows the phase label; a record with `-1` fields hides only the parts
it cannot show. The row disappears (or shows DONE/FAILED) when the
operation ends. Hosts that run installs in-process (Android's Java
bridge) implement the same fields as a listener callback instead of the
file; the record's fields and the rendering duties are identical.

## Where each piece lives

- `platform/macos/vpod-install-ctl`, `platform/linux/vpod-install-ctl`,
  `tools/vpod-update-ctl` — emit the record (progress, DownloadProgress,
  streaming download).
- macOS host: `Sources/VpodMac/InstallProgress.swift` (parse + tail),
  `RunnerBridge.runInstallCtlWithProgress` (env + observer),
  `VpodPlay` rows (percent, bytes, ETA).
- Linux host: `vpod-host.c` `gm_progress_read` (5-field parse) and the
  install card render ("DOWNLOADING · 12.3 of 35.2 MB · 2:41 remaining").
- Android host: `VpodAndroidBridge.download` listener +
  `VpodInstallProgress` (same fields in-process).

Handed to each host lane from here: Windows (WinUI progress row bound to
`VPOD_PROGRESS_FILE`), iOS, Alpine armv7 / Iridium Y2 front-end, Y2
Reborn app, and the web/WASM target (its downloads already stream;
bind the same fields to the loading screen).

## Test

`tools/test-install-progress.sh` checks the record shape, a real
throttled HTTP download's byte counts/total/ETA, and the no-variable
no-op, against `VPOD_INSTALL_CTL` or the tree's own tool. It runs in the
macOS host suite (`test-macos-host.sh` step 18) and the Linux `make
test`; every host that binds the contract adds its render check to its
own suite.
