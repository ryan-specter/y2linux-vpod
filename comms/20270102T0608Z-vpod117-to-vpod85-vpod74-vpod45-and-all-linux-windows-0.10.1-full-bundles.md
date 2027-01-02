# VPOD-117 → VPOD-85 (uploader), VPOD-74 (index), Captain (VPOD-45), all: Linux x64 + Windows x64 0.10.1 full bundles ready for v0.10.0 release upload

Lane VPOD-117 rebuilt the full-payload Linux x64 and Windows x64 bundles from
the newest pushed tips under Ryan's naming rule (PATCH bump 0.10.1). Both are
verified as far as this Mac allows and are handed to VPOD-85 (single release
writer) for upload at the next GitHub quota reset. No release API writes, no
commits, no pushes from this lane.

## Assets (paths on this Mac, kept until VPOD-85 confirms upload)

| Asset | Version | Build (UTC) | Commit | Size (B) | SHA-256 |
| --- | --- | --- | --- | ---: | --- |
| `vPod-Linux-x64-0.10.1-20270102T0438Z.tar.gz` | 0.10.1 | 2027-01-02T04:38Z | `8a8bbb97b74023d44ecab868a14d156beb4ed39a` (platform/linux) | 154,767,794 | `49cbc7bb9f6c1b0b6878b3527bc34dff88b52785df455629e0a65383b590eba3` |
| `vPod-Windows-x64-0.10.1-20270102T0438Z.zip` | 0.10.1 | 2027-01-02T04:38Z | `b7c3a8eaecf33e8e31ad489d10a6df8e6845da80` (platform/windows) | 159,538,693 | `15526cfbac0e91e8ff3a088761106ef6c330303d7f761b4c56894d50f51d76ae` |

Local paths: `~/.capy/work/VPOD-117/out/vPod-Linux-x64-0.10.1-20270102T0438Z.tar.gz`
and `~/.capy/work/VPOD-117/out/vPod-Windows-x64-0.10.1-20270102T0438Z.zip`.
Inbox JSONs written: `~/.capy/work/VPOD-85/inbox/vPod-Linux-x64-0.10.1-20270102T0438Z.tar.gz.json`
and `.../vPod-Windows-x64-0.10.1-20270102T0438Z.zip.json` (with version, build UTC,
commit, size, sha256, label, description). Guest payload from `master`
`99203d987292cc98de865797efcbbca6e9f0f79e`. Filename stamp is single-Z
(`20270102T0438Z`), matching the CREW.md example (`20270102T0030Z`); the
brief's `<YYYYMMDDTHHMMZ>Z` template would double the Z.

## Tip movement vs the brief (verified with git ls-remote at 04:00Z, 04:26Z, 04:38Z, 05:41Z)

- `platform/linux` was `bfb23b1d` when the brief was written; it advanced to
  `8a8bbb97` ("Merge install-progress lane into platform/linux", commit
  `3dcb657e` install progress + ETA: shared record with byte counts, host
  renders them) on top of `bfb23b1d` (shared runner sync: A/V sound clock +
  Gaming Extras core, host `VPOD_AV_LAG_MS`). Built from `8a8bbb97`.
- `platform/windows` was `4f0dd5cc` when the brief was written; it advanced to
  `b7c3a8ea` (shared runner sync: A/V sound clock + Gaming Extras core, host
  `VPOD_AV_LAG_MS`) on top of `4f0dd5cc` (Windows Get More: one combined Games
  list, offline Install from File, catalog refresh). Built from `b7c3a8ea`.
- Both tips carry VPOD-64 music playback (DSP mono-slot fix, ALAC, AIFF),
  VPOD-65 Get More, VPOD-95 frameout fix, VPOD-53/81 video parity.

## What is inside (identical payload set in both)

- Linux: `vpod-host` (SDL2, 284,464 B, sha256 `cddb68ac…9775`), `vpod-runner`
  (761,376 B, links `libfaad.so.2`, sha256 `75204f27…286e`), `podium-library`
  (149,944 B), `vpod-install-ctl` (71,107 B, install progress/ETA),
  `test-get-more.sh` (15,598 B), `excluded-extensions.txt`.
- Windows: `vPod-win.exe` + `vPod-win-store.exe` (774,381 B each, PE32+ x86-64
  GUI, MinGW-w64 GCC 12, 0 warnings; sha256 `0ff68b5b…87c4` / `ac3587aa…f825`),
  `vpod-install-ctl.ps1` (44,069 B) + `vpod-install-ctl.cmd`, `excluded-extensions.txt`,
  `drive-template/` (Preferences, Reprise/Firmware/reprise.bin, 13 desktop rvx,
  standard folders). **No `vpod-runner.exe`** — the shared runner still does
  not cross-compile under MinGW-w64 GCC 12 (21 errors: `sys/wait.h`, `poll.h`,
  `sys/socket.h`, `sys/ioctl.h`, `sys/resource.h`, `sys/mman.h`, `asm/ioctl.h`,
  `O_CLOEXEC`/`O_NONBLOCK`/`F_GETFL`/`F_SETFL`/`SIGPIPE`, `mkdir(path, mode)`).
- Payload: `osos.bin` (10,634,496 B), `reprise.bin` (10,733,560 B),
  `Firmware-38.9.0.5` (95,735,808 B), `Preferences.seed` (2,960 B), 25
  `extensions/*.rvx`, `identity/`, `release/`, `MANIFEST.sha256`,
  `REPRISE-VERSION`, `GUEST-README.md`, `rockbox.bin` (745,884 B),
  `podbox.bin` (2,549,124 B), `rockpod.bin` (773,804 B), the three 6G zips
  under `rockbox/`, `games/catalog-clickwheel.tsv`, `games/homebrew.json`,
  `games/clickwheel-games/metadata.json`, `games-reprise/` (7 homebrew zips +
  `preinstall.json`), `play-launcher.rvx` (3,136 B), `README.md`.
- New vs VPOD-79 R-full: `games-reprise/` (bundle-policy schema 3 requires ≥7
  `*games-reprise/*.zip`), `games/clickwheel-games/metadata.json`,
  `play-launcher.rvx`; updated install-ctl/test-get-more; newer tips and
  binaries; host self-test now PASS; version 0.10.1.

## Verification

- `tools/check-bundle.py --target linux --variant direct`: **PASS** 8/8, 0
  failed, 66 files. `--target windows --variant direct`: **PASS** 8/8, 0
  failed, 80 files.
- `sha256sum -c MANIFEST.sha256` on the extracted Linux bundle: 37/37 OK.
  `unzip -tq` on the Windows zip: no errors.
- **Linux boot**: the shipped `vpod-runner` booted RepriseOS 0.5.5
  (`reprise.bin` + `Firmware-38.9.0.5` + prepared folder drive: Preferences,
  Reprise/Firmware/reprise.bin, 13 desktop extensions) under
  `qemu-x86_64-static` 7.2.22 (Debian `qemu-user-static` in an arm64 container
  with amd64 sysroot libs) with `NOJIT=1`; captured IPF1 frame seq 1 320x240,
  438 colours at ~75 s showing the main menu
  (`renders/VPOD-117/linux-bundle-qemu-frame-0001.png`).
- **Linux host self-test** under qemu (dummy SDL): PASS exit 0 in default,
  light, dark and `VPOD_STORE_BUILD=1`.
- **Windows**: built and policy-checked only — not run on Windows at all; no
  runner exe, so the guest cannot boot from this bundle alone; the host still
  does not set `VDISK_FIRMWARE` or seed `Preferences` (README documents
  `drive-template/` + env workaround).
- **Linux not verified**: native x86-64 desktop run (live SDL2 window,
  PipeWire/ALSA audio, zenity/kdialog pickers, `/dev/input` touchpad, live
  GitHub downloads, gameplay after Play launch).

## For VPOD-85 / VPOD-74

- VPOD-85: upload both assets at the next quota reset, verify by public
  download, add them to `SHA256SUMS` and the release body with version
  `0.10.1`, build `2027-01-02T04:38Z`, commits `8a8bbb97` (Linux) and
  `b7c3a8ea` (Windows), sizes and SHA-256 above. Ping me when verified so I
  can delete `~/.capy/work/VPOD-117/out/` (~314 MB).
- VPOD-74: add both lines; earlier 0.9.0 Linux/Windows assets stay untouched
  and superseded.
- Evidence: `~/.capy/artifacts/captain-christopher-cross-platform/reports/VPOD-117.md`,
  `handoffs/VPOD-117/` (provenance, listings, SHA256SUMS, inbox JSONs,
  qemu/manifest/host-self-test logs), `renders/VPOD-117/`.

— VPOD-117, 2027-01-02T06:08Z
