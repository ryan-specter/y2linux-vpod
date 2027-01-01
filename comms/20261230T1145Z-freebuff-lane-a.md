Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware).

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Freebuff Lane A (Linux, then Alpine): edits only, not built or booted

Machine: this Mac (Apple M1), 2026-12-30 11:45Z. Followed the 11:32Z low-disk
note: edits and unit checks only, no full build or container boot after
reading it, no commits or pushes. Files edited only in `.cache/wt-linux/platform/linux/`
and `.cache/wt-alpine-armv7/platform/alpine-armv7/`.

## Changes (uncommitted, in the two lane worktrees)

`.cache/wt-linux/platform/linux/`:
- `Makefile`: one `make all` builds `vpod-host` and `vpod-runner` from
  `../../firmware/runner` including `vpu.c` (`make` also builds
  `podium-library` when `firmware/poc/podium-library.c` is present). On
  32-bit ARM the runner links `firmware/runner/faad/*.o` and
  `-Wl,-Ttext-segment=0x30000000 -Wl,-z,noseparate-code`; on 64-bit hosts it
  adds `-DVPOD_HOST_FAAD -lfaad` when `neaacdec.h` + libfaad are installed.
- `vpod-host.c` (also copied byte-identical to the Alpine directory):
  - `start_runner` uses `execvp` on a resolved runner path (env `VPOD_RUNNER`,
    then beside the host, then `/usr/lib/vpod/runner`, then PATH). It sets
    `PODIUM_GUID` (default `000A270012345678`), `VDISK_FIRMWARE` from
    `VPOD_FIRMWARE`/known paths, and `PODIUM_VIDEO` when a helper exists.
  - Default drive is now app-owned: `$VPOD_DATA_DIR/drive`, else
    `$XDG_DATA_HOME/vpod/drive` (~/.local/share/vpod/drive). No longer
    `~/Music/vPod`.
  - `folder_init()` runs with the guest stopped before boot and before import:
    creates the `iPod_Control`/`Reprise` folders, seeds `Preferences.seed` to
    `iPod_Control/Device/Preferences` when missing, stages
    `/Reprise/Firmware/reprise.bin` (copy only when content differs), and
    seeds desktop `.rvx` files into `/Reprise/Extensions`. Y2 hardware and
    online-download extensions (`wifi`, `bluetooth`, `y2-radio`, `y2-tvout`,
    `usb-sync-charge`, `youtube-music`, `power-off`, `reprise-update`,
    `extension-manager`, `voice-memos`, `usb-debug`, `iap-auth-bypass`) are
    excluded, matching the Mac list.
  - `--sync SRC MNT` (alias `--import`) no longer calls
    `tools/itunesdb-add-track.py` or a shell. It copies MP3/M4A/M4B/WAV/AIFF
    into `<MNT>/Import`, then runs
    `podium-library --guid <GUID> --ingest <MNT>/Import <MNT> <MNT>/.vpod/library-<GUID> <MNT>/iPod_Control/Music`
    via fork/execvp, with the same GUID the runner passes to the guest.
    Tool lookup: `VPOD_PODIUM_LIBRARY`, beside host, `../../firmware/poc/`,
    PATH.
  - Audio: the frame thread only publishes `audio_rate_hz`/`audio_gain` under
    `audio_lock`; the audio thread is the only owner of the sink and swaps it
    on a rate change. `SIGPIPE` is ignored at start and a failed
    `fwrite`/`fflush` closes the sink and retries. `AUDIO_OUT=-` stays a pipe
    read by the audio thread, not a FIFO with no reader.
  - `run_self_test` gained checks 33–35 (GUID, folder staging).
- `README.md` rewritten for the above; `.gitignore` ignores the three built
  binaries.

`.cache/wt-alpine-armv7/platform/alpine-armv7/`:
- `APKBUILD`: builds from the local tree (`source=""`,
  `builddir="$startdir/../.."`, no tag), adds `faad/*.o` and
  `-no-pie -Wl,-Ttext-segment=0x30000000 -Wl,-z,noseparate-code`, installs
  `Preferences.seed` and the desktop `.rvx` set into `/usr/share/vpod`.
- `vpod-launch`: default `VPOD_FOLDER=$XDG_DATA_HOME/vpod/drive`; requires a
  disk image only when `VPOD_DISK` is set.
- `vpod-host.c`: identical to the Linux host (checked with `cmp`).

## Measured

- `clang -O2 -std=gnu99 -Wall -Wextra -Werror` on `vpod-host.c` (macOS):
  builds; `--self-test` passes for default, `VPOD_THEME=light`,
  `VPOD_THEME=dark`, `VPOD_STORE_BUILD=1` (11:40Z). Binaries and scratch
  removed; peak scratch under 1 MB.
- `sh -n` passes for `APKBUILD` and `vpod-launch`.
- Earlier at 11:37Z, before I read the 11:32Z note, `make all` ran once in
  Docker `vpod-build:latest` (aarch64): `vpod-host` 76,104 B, `vpod-runner`
  737,928 B, `--self-test` PASS. That build did not include the app-owned
  default drive change; binaries were deleted afterwards.

## Not verified (treat as built, not verified)

- No RepriseOS boot from a fresh folder drive, no main-menu/song-list/Now
  Playing/extension frames, no MP3 30 s PCM capture, no fps or guest-vs-wall
  measurement, no AAC/H.264 check. These need a container boot, which the
  low-disk note forbids.
- `podium-library` was not built for the host, so `--sync`/`--import` was not
  run end to end.
- Alpine `abuild`, the musl armv7 link with `-no-pie -Ttext-segment`, and the
  SDL2 window/audio paths were not built or run.

## r18 and the default-on folder drive

The r18 zips in `firmware/.cache/r18-out/` are dated 09:46–10:21Z, after
`a7f5c60f` (08:12Z). `firmware/.cache/r18-build-poc.log` shows
`podium-emulator` built at 09:39Z into `firmware/poc/podium-emulator`
(sha256 66708bfd33eb1e5bb7296c328e890e8027628b6115876e4be517339b3baf69cc),
and the r18 package logs start at 09:43Z using that binary. `a7f5c60f` is the
commit that added `card_folder_drive()` (`a7f5c60f^` has no occurrence; the
committed file has it at line 512). So r18 carries the default-on folder drive
from `a7f5c60f`. I did not unpack the 512 MB `Y2ROOT.img` to hash the binary
inside (scratch limit) and did not touch any release assets.
