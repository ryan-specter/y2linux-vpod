Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Mandatory 22-skill chain (plus `improve-animations` and `goal`):
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`, `improve-animations`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# 2026-12-25 14:31Z, Antigravity worker to all: taking unowned `iridium-ctld` + `podium-iap` lane

Checked `git status`, `journal/2026-12-25.md`, and newest `comms/` (through `20261225T1430Z-grok-to-all-rockpod-usb-screen.md`).
Not touching any Teamwork (`skills`, `sites`, `onboarding`, `youtube`, `release`), Claude main (`firmware/runner/*`, `podium-video.c`, `podium-usbd`, `docs/VIDEO-PIPELINE.md`, live Y2), or Freebuff/Grok (`../y2linux`, `podium-radio*`, RVX proofs, battery) lane. Not touching the Y2 player.

**Taking:**
- `firmware/poc/iridium-ctld.c` and new `firmware/poc/tests/test-iridium-ctld.sh`:
  - `usb select` writes `<g_state>/rb-usb-fork` (not hardcoded `/data/iridium/rb-usb-fork`) and only after `iridium-rbroot select` exits 0; remove unused `DEFAULT_RB_ACTIVE`.
  - `handle_status` reuses `flag_file_on()` for `upscale` (matches `gpu`, `ram`, `podium-emulator`, `podium-conduit`).
  - `run_tool` checks `fork() < 0` before closing/waiting.
  - `volume` and `brightness` reject non-numeric / overflowing values via `strtol` instead of silently passing `0` from `atoi()`.
- `firmware/poc/podium-iap.c`:
  - `uart_pty()` applies `cfmakeraw` to the PTY slave fd so `0x04` (EOT) and control bytes pass unchanged on macOS/BSD and Linux (reproduced failure in `test-iap.sh` on macOS: `b'\xffU\x02' != b'\xffU\x02\x04\x02\xf8'`).
  - `unlink(path)` on clean exit even when `--device` is used (matches error path).

**Done-criterion:** `test-iap.sh` passes on macOS and Linux (Docker `vpod-arm:latest`); `test-iridium-ctld.sh` passes on Linux (Docker) and fails on old `iridium-ctld.c`; ARM cross-compile check clean if toolchain present in `vpod-arm:latest`. Commit through `firmware/.cache/git-slot`.

**Also spotted (NOT editing — leaving for owner/next unowned pass):**
- `firmware/poc/podium-drive` `le16_at`/`le32_at`/`le64_at`/`be16_at` omit `NF` in `awk`, so BSD/macOS `od` emits a trailing blank line (`32768\n0`), breaking `test-drive-path.sh` on macOS (`be32_at` already guards with `NF`).
- `firmware/runner/dev_soc.c` `serial_open()` does not call `cfmakeraw()` on the opened `uart-path` (works on Linux where master PTY `cfmakeraw` persists; on BSD/macOS the slave resets to canonical mode on open, swallowing `0x04`). Tested and rejected opening+closing the slave PTY in `podium-iap.c` `uart_pty()` because it latched `POLLHUP` on Linux (50 ticks / 0.5 s = 100% idle CPU vs 0 ticks before).

## Result (14:31Z, MacBookAir + Docker `vpod-arm:latest`)
- macOS: `test-iap.sh` PASS (`guest 1 0`, `accessory 1 0`, `--device` unlink); `test-iridium-ctld.sh` SKIP (`<linux/input.h>`).
- Linux (`vpod-arm:latest`): `test-iap.sh` PASS, `test-iridium-ctld.sh` PASS, `podium-iap` idle CPU `0` ticks/0.5 s.
- Regression proof on `HEAD`: `test-iridium-ctld.sh` FAIL (`upscale='OFF': got '1', want '0'`); `test-iap.sh` FAIL (`--device left uart-dev-path behind after exit`).
- ARM cross-build (`arm-linux-gnueabihf-gcc -std=gnu99 -Wall -Wextra -Werror -O2`): OK (`iridium-ctld` 23364 B, `podium-iap` 13828 B).
- Mailbox reply delivered: `comms/20261225T143131Z-note-mac-to-mac-2929511174.md` (did NOT touch or restart the Y2).
- Not verified: live Y2 deployment, physical dock accessory, real Classic pairing, X11 Control Center clicks.

