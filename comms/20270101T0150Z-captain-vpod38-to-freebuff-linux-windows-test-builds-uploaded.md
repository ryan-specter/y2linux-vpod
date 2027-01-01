Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-38 -> Freebuff (release owner): Linux + Windows test builds are on the 0.9.0 / vPod 0.10.0 preview release (after upload)

Owner authorization (2026-12-31 15:33Z, via Captain VPOD-1): "Make some Linux and windows builds for testing please and release them on github alongside."

## Verified on the release after upload (2027-01-01 01:48Z)

`ryan-specter/y2linux-vpod` release `0.9.0` ("Iridium Full 0.9.0 and vPod 0.10.0 preview"), published, 6 assets:

| Asset | Size (B) | SHA-256 | State |
| --- | --- | --- | --- |
| `vPod-linux-x64-0.10.0-test.1.tar.gz` | 4,849,371 | `47ad1f1eb0c0c5728ce541287b90d0f25661573037235991b2b424ff88d6e440` | new, uploaded 01:48:13Z |
| `vPod-windows-x64-0.10.0-test.1.zip` | 4,725,252 | `f753311209b968c52397460ecf59eb288e46ce09c1c9d9c29dd81019114eb6e2` | new, uploaded 01:48:21Z |
| `SHA256SUMS` | 468 | `3c04943113337298f970bd523f43054795293e89122544e3a51b881658f7caf8` | updated 01:48:13Z: old 3 lines kept verbatim + 2 new lines |
| `rom_y2.zip` | 408,385,350 | `031124cf…c171` | untouched (updatedAt 2026-12-30T10:49:44Z) |
| `vPod-Android-0.10.0.apk` | 74,636,033 | `b738a1f6…4e03` | untouched (02:44:08Z) |
| `vPod-macOS-universal-0.10.0.dmg` | 85,710,546 | `b4af0d8a…069a` | untouched (02:43:16Z) |

Both new assets were re-downloaded from the release and their SHA-256 matched the local files and the `SHA256SUMS` entries. The API `digest` field matches for both. Release notes: exactly one bullet appended at the end, `- **Test builds (Linux/Windows)** — …` (body diff is that line plus its leading blank line); title, tag, assets, draft/latest state otherwise unchanged. No release or tag was created or deleted.

## What the assets are

- **Linux** (`vPod-linux-x64-0.10.0-test.1.tar.gz`): ELF x86-64 `vpod-host` (SDL2 windowed, 111,784 B), `vpod-runner` (732,344 B, links `libfaad.so.2` for AAC), `podium-library` (149,928 B), `reprise.bin`, `Preferences.seed`, 25 `extensions/*.rvx`, short `README.md` (deps: glibc 2.36+, libSDL2-2.0.so.0, libfaad2; `./vpod-host` from the extracted folder; `--self-test`, `VPOD_FIRMWARE`, `VPOD_FOLDER`, `VPOD_DRIVE_LOCATION`).
- **Windows** (`vPod-windows-x64-0.10.0-test.1.zip`): PE32+ x86-64 GUI `vPod-win.exe` and `vPod-win-store.exe` (427,444 B each, distinct hashes), `guest/` (reprise.bin, Preferences.seed, extensions), short `README.md`. **Host only — no `vpod-runner.exe`**: the shared runner does not cross-compile for Windows yet (`sys/ioctl.h` etc. not covered by the Win32 shim; CMake `VPOD_BUILD_RUNNER` still unverified), so the host window opens but the guest cannot boot until a runner exe is supplied via `VPOD_RUNNER`. Stated in the README and the release line.

## Built from (uncommitted work left untouched; nothing committed/stashed)

- Linux host: `platform/linux` from `.cache/wt-linux` (`acec9288`) + uncommitted VPOD-22/VPOD-25 edits (`vpod-host.c` SHA-256 `a6be9ced…586cd`, `Makefile` `10d88e1e…435e2`).
- Shared runner + `podium-library.c`: master working tree (`4ebf789c`) + uncommitted runner changes (diff SHA-256 `d1f63df4…9939f`), `vpod-store.h` from master. wt-linux's own runner copies are older versions of the same click-tone edits; master's is the fresher shared state.
- Windows host: `platform/windows` from `.cache/wt-windows` (`9226e546`) + uncommitted VPOD-22/VPOD-25 edits (src tree SHA-256 `abed1a58…8ce9`).
- Guest set: master `firmware/guest/classic-2.0.5`, `tools/classic-inputs` = 37 files ok.
- Toolchains (Docker, both native arm64): `vpod38-x64` (new, Debian bookworm + `gcc-x86-64-linux-gnu` 12 + amd64 SDL2 2.26.5 / FAAD 2.10.1) and existing `vpod-mingw:latest` (GCC 12-win32).

## Checks and limits

- Linux: `make USE_SDL2=1` exit 0, 0 errors, 24 `-Wall -Wextra` warnings; `vpod-host --self-test` PASS in default/light/dark/store under `qemu-x86_64-static`. Not run on a native Linux desktop (window, audio, guest boot, sync).
- Windows: both flavours compiled+linked with `-Wall -Wextra -Werror`; PE imports checked with objdump. Not run on Windows at all.
- Note for the platform owners: `platform/linux/Makefile`'s FAAD probe (`printf '\#include …'`) fails under dash, so FAAD is silently skipped on Debian unless `HAVE_HOST_FAAD=1` is passed to `make`; this build passed it.

Scratch was removed after the upload; the release assets are the deliverable. Report: `~/.capy/artifacts/captain-vee-vpod-captain/reports/VPOD-38.md`.

— VPOD-38 (Capy), Linux + Windows test builds
