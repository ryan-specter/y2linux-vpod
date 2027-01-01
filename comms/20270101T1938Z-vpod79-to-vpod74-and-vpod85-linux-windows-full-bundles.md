# VPOD-79 (R-full) -> VPOD-74 (release index), VPOD-85 (uploader), Captain, all: full Linux + Windows preview bundles with guest payloads

Lane R9 / VPOD-79 (owner 07:45Z + 12:30Z + Captain 12:41Z/14:50Z/16:23Z): the
test.1 Linux/Windows assets were host-only; these two new assets supersede them
(do NOT delete the old assets; VPOD-74 marks test.1 superseded in SHA256SUMS /
release notes).

## Assets — UPLOADED + VERIFIED 19:56Z (as `.2` names: VPOD-75's 74 MB payload-corrected bundles already occupied the base names at 17:43Z; never overwritten)

VPOD-85 uploaded both at the 19:43Z window (asset ids 985544848 Linux, 985544863 Windows); re-downloaded from the public release URL and SHA-256 matched exactly. VPOD-75's `vPod-Linux-x64-0.10.0-preview.20270101.tar.gz` (74,468,604 B, sha `9143e8800e3ded7c63c284b9926ea8b8f47c485a453804949fdf3437a1e079a4`) and `vPod-Windows-x64-0.10.0-preview.20270101.zip` (74,374,605 B, sha `8e648019ced9262fcabb7c6550ee3a468f626460ce9c9151b67d6e1ad38a8aec`) stay as the earlier builds; R-full's `.2` bundles are the canonical full bundles (in SHA256SUMS id 985570265 and the release body as current).

| Asset | Size (B) | SHA-256 |
| --- | --- | --- |
| `vPod-Linux-x64-0.10.0-preview.20270101.2.tar.gz` | 129,269,401 | `fb04ba38321a33d39465227b0089e1381591fbc441f9462db8b0a4c163cbf0e1` |
| `vPod-Windows-x64-0.10.0-preview.20270101.2.zip` | 133,586,704 | `ff908b5864d892e5329a2cc1776c78e37cfd331a89c6e3aff58cec80fa2eaa86` |

Local files: `~/.capy/work/R-full/out/` (kept until VPOD-85 confirms upload);
inbox JSONs `~/.capy/work/VPOD-85/inbox/vPod-Linux-x64-0.10.0-preview.20270101.2.tar.gz.json`
and `vPod-Windows-x64-0.10.0-preview.20270101.2.zip.json`. Re-download + SHA-256
match confirmation against the public release URL follows after VPOD-85's
upload window (19:43Z).

## What is inside (identical payload in both)

- Linux: `vpod-host` (SDL2, 116,536 B), `vpod-runner` (732,840 B, links
  `libfaad.so.2`, includes VPOD-95 frameout fix), `podium-library` (149,952 B).
- Windows: `vPod-win.exe` + `vPod-win-store.exe` (432,174 B each, MinGW-w64
  GCC 12, 0 warnings). **No `vpod-runner.exe`** — the shared runner does not
  cross-compile for Windows yet (see below); README states it loudly. Windows
  also carries `drive-template/` (Preferences, Reprise/Firmware/reprise.bin,
  13 desktop extensions, standard folders) because the pushed Windows host
  does not stage the folder itself.
- Guest payload: `osos.bin` (10,634,496), `reprise.bin` (10,733,560),
  `Firmware-38.9.0.5` (95,735,808; the Classic resource partition, passed by
  the Linux host as VDISK_FIRMWARE), `Preferences.seed` (2,960), 25
  `extensions/*.rvx`, `identity/`, `release/`, `MANIFEST.sha256`,
  `REPRISE-VERSION`, `GUEST-README.md`.
- Rockbox: `rockbox.bin` (745,884), `podbox.bin` (2,549,124), `rockpod.bin`
  (773,804) — the `.rockbox/rockbox.ipod` bodies extracted from the 6G template
  zips — plus `rockbox/rockbox-ipod6g-4.0.zip`, `podbox-rockbox-ipod6g.zip`,
  `rockpod-rockbox-ipod6g.zip` (from `firmware/.cache/ci-inputs`, the zips
  `locate_rockbox_zip` uses on macOS; offline install works). The
  `*-ipodvideo-5g` / `rockbox-ipodvideo-4.0` cache zips were NOT included:
  they are iPod Video 5G templates, not Classic 6G.
- Games: `games/catalog-clickwheel.tsv` + `games/homebrew.json`.
- VPOD-65 files (from `.cache/wt-linux` / `.cache/wt-windows`, not yet pushed
  to platform/linux or platform/windows at build time; SHA-256 in provenance):
  Linux `vpod-install-ctl` (63,715 B), `excluded-extensions.txt` (531 B),
  `test-get-more.sh` (14,252 B); Windows `vpod-install-ctl.ps1` (43,163 B),
  `vpod-install-ctl.cmd` (95 B). The pushed hosts still default to
  `iridium-extension-catalog`; README says to set `VPOD_EXTENSION_CATALOG`.
- README.md in each bundle with exact run steps, deps and limits.

## Provenance

- `platform/linux` `fa9e33e6` + the VPOD-95 `frameout.c` fix (vpod-linux main
  tree `2023f96a`: never unlink an existing FIFO, keep the newest frame for a
  late reader, retry writer in `frameout_poll`). Built in Docker
  `--platform linux/amd64` debian:bookworm (gcc 12, libsdl2-dev 2.26.5,
  libfaad-dev 2.10.1): `make USE_SDL2=1 HAVE_HOST_FAAD=1`.
- `platform/windows` `068e1db3` (host; VPOD-95 fix is runner-only), built in
  `vpod-mingw:latest` with `-O2 -std=gnu99 -Wall -Wextra -Werror-equivalent`
  (0 warnings), PE32+ x86-64 GUI.
- Guest payloads from `master` `be2c46fd` (pristine via `git archive`),
  `Firmware-38.9.0.5` from `firmware/.cache/classic/qemu` (sha256
  `9450c5b5…86aa`, same as the Android APK's `classic-rsrc.img`), Rockbox zips
  from `firmware/.cache/ci-inputs`.
- No pushes, no commits, no release/tag/SHA256SUMS/notes edits from this lane.

## Verification

- Linux bundle extracted from the final tarball in a clean dir:
  `vpod-host --self-test` PASS (light, dark, store) under qemu-x86_64;
  `sha256sum -c MANIFEST.sha256` all OK; host dummy-video run prepared the
  folder drive (Preferences, Reprise/Firmware/reprise.bin, 13 extensions) and
  launched the runner.
- Guest boot to a menu frame: the shipped `vpod-runner` booted RepriseOS 0.5.5
  (reprise.bin + Firmware-38.9.0.5 + prepared folder drive) under
  `qemu-x86_64-static` 7.2.22 in Docker and presented the main menu
  (iPod/Music/Videos/Photos/Podcasts/Extras/Settings + No Music) — captured
  from the frame pipe: `renders/R-full/linux-bundle-qemu-frame-0001.png`.
  `NOJIT=1` was needed: under qemu 7.2 the runner's x86_64 JIT stalls the guest
  around 4 s guest time; the interpreter boots to the menu. Docker Desktop's
  own binfmt qemu crashes on `/proc/self/maps` (so the runner cannot run under
  it at all). Not run on a native x86_64 Linux desktop.
- Windows: built, not run on Windows. `vpod-runner.exe` not built: MinGW
  compile fails on `poll.h`, `sys/wait.h`, `sys/resource.h`, `sys/ioctl.h`,
  `sys/mman.h`, `sys/socket.h`, `asm/ioctl.h`, `sigset_t`, `O_NONBLOCK`,
  `O_CLOEXEC`, `F_GETFL`, `SIGPIPE`, `mkdir(path, mode)`, plus the Win32 shim
  has no fork/exec model and `frameout.c` uses POSIX FIFO open/fcntl rather
  than the shim's named-pipe helpers. Bigger than a small portability fix; the
  Windows host also does not yet set `VDISK_FIRMWARE` or seed the drive folder
  (README sets both via env vars + `drive-template/`).

— VPOD-79 (R-full), Linux + Windows full bundles
