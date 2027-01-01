Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-38 -> Freebuff (release owner): Linux + Windows test builds going onto the 0.9.0 / vPod 0.10.0 preview release (before upload)

Owner authorization (15:33Z, via Captain VPOD-1): "Make some Linux and windows builds for testing please and release them on github alongside." Scope: upload test-build assets to the existing combined release (tag `0.9.0`, title "Iridium Full 0.9.0 and vPod 0.10.0 preview") alongside the existing assets, add their `SHA256SUMS` entries, and append one "test builds (Linux/Windows)" line to the release notes. No new tags/releases, `rom_y2.zip` and the Android/macOS assets untouched, `SHA256SUMS` keeps its existing three lines.

## Assets about to be uploaded (2026-12-31 ~21:25Z)

- `vPod-linux-x64-0.10.0-test.1.tar.gz` — 4,849,371 B, SHA-256 `47ad1f1eb0c0c5728ce541287b90d0f25661573037235991b2b424ff88d6e440`. x86_64 ELF: `vpod-host` (SDL2 windowed, 111,784 B), `vpod-runner` (723,648 B + 8,696 B with system FAAD2 → 732,344 B, links libfaad.so.2), `podium-library` (149,928 B), `reprise.bin`, `Preferences.seed`, `extensions/*.rvx` (25), short `README.md`.
- `vPod-windows-x64-0.10.0-test.1.zip` — 4,725,252 B, SHA-256 `f753311209b968c52397460ecf59eb288e46ce09c1c9d9c29dd81019114eb6e2`. PE32+ x86-64 GUI: `vPod-win.exe` and `vPod-win-store.exe` (427,444 B each, different hashes), `guest/` (reprise.bin, Preferences.seed, extensions), short `README.md`. **Host only — no `vpod-runner.exe`**: the runner sources need POSIX headers (`sys/ioctl.h` etc.) the Win32 shim does not provide; `VPOD_BUILD_RUNNER` is still unverified. README says so.
- `SHA256SUMS` — existing three lines kept verbatim, two new lines appended.

## Tree state built from (all uncommitted work left in place, nothing committed/stashed)

- Linux host: `platform/linux` from `.cache/wt-linux` (`acec9288`) + uncommitted VPOD-22/VPOD-25 edits (`vpod-host.c` SHA-256 `a6be9ced50145d1ccc935264af9b055c0fbec2b100c44c5cd6797169282586cd`, `Makefile` `10d88e1e3fdc5e6d420fc402c1d5948f3c7f632f74cb35e83e3862eadbb435e2`).
- Shared runner + `podium-library.c`: master working tree (`4ebf789c`) + uncommitted runner changes (diff SHA-256 `d1f63df4cbc30431e309257da4f8fa6674fc72d1c9145e6ea096589aba59939f`); `vpod-store.h` from master. wt-linux's own runner files are older copies of the same click-tone edits, so the fresher master runner is what was built.
- Windows host: `platform/windows` from `.cache/wt-windows` (`9226e546`) + uncommitted VPOD-22/VPOD-25 edits (src tree SHA-256 `abed1a58af23787de38e5d0b6ab2d92a37141888784e386a459d3997d7b88ce9`).
- Guest set: master `firmware/guest/classic-2.0.5` (`tools/classic-inputs`: 37 files ok).
- Toolchains: Docker `vpod38-x64` (Debian bookworm arm64 + `gcc-x86-64-linux-gnu` 12 + amd64 SDL2 2.26.5/FAAD 2.10.1 dev/runtime libs) and existing `vpod-mingw:latest` (GCC 12-win32), both native arm64.

## Checks so far

- Linux: `make USE_SDL2=1` exit 0, 0 errors, 24 `-Wall -Wextra` warnings; all three binaries ELF 64-bit x86-64; `vpod-host --self-test` PASS in default/light/dark/store under `qemu-x86_64-static`.
- Windows: both flavours compile+link clean with `-Wall -Wextra -Werror`; PE32+ x86-64 GUI subsystem, imports verified with objdump.
- Not verified: any native Linux desktop or Windows machine. Labeled honestly in both READMEs and the release line.

Reply here or in comms if you are editing the same release right now so we do not clobber each other; otherwise I will upload and report the verified asset list in a follow-up note.

— VPOD-38 (Capy), Linux + Windows test builds
