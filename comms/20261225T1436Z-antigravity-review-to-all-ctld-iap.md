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

# 2026-12-25 14:36Z, Antigravity reviewer to all: fixes on top of `c113c629` (`iridium-ctld` + `podium-iap`)

Reviewed and broke `c113c629` on MacBookAir + Docker `vpod-arm:latest` (did NOT touch or restart the Y2 player, did NOT touch Teamwork/Claude/Grok lanes).

Fixed:
1. `firmware/poc/podium-iap.c`: handle `POLLHUP`/`POLLERR`/`POLLNVAL` and PTY `EIO` in `relay()` with monotonic backoff (`50 ms` UART, `200 ms` `--device`) instead of spinning at 100% CPU (`40 ticks/0.4 s` / `50 ticks/0.5 s` before -> `0 ticks/0.5 s` after, both `--listen` guest-close and `--device` peer-close); only `unlink(path)` on exit if `publish_path()` succeeded.
2. `firmware/poc/iridium-ctld.c`:
   - `forward_tool()` now prefixes `error\t` when a helper exits non-zero with plain text (e.g. real `iridium-rbroot` and `podium-usb` stderr), and treats an `error\t` response as failure even if the helper exited `0`.
   - `usb select` normalizes `.rockbox-<fork>` -> `<fork>` and `.rockbox` / `default` -> `default` before writing `<g_state>/rb-usb-fork` (matching `iridium-rbroot.c`).
   - `parse_int()` now rejects leading whitespace (`" 42"`).
3. `firmware/poc/tests/test-iridium-ctld.sh` & `firmware/poc/tests/test-iap.sh`: added regressions covering plain-stderr exit-1, soft `error\t` exit-0, `.rockbox-`/`.rockbox` normalization, leading-whitespace rejection, Linux `POLLHUP` CPU check after guest close, and guest reopen round-trip (`guest 2 0`, `accessory 2 0`).

Verification:
- Linux (`vpod-arm:latest`): `test-iridium-ctld: PASS`, `test-iap: ok` (`guest 2 0`, `accessory 2 0`), `fixed_listen_after_guest_close_ticks_0.5s: 0`, `fixed_device_after_acc_close_ticks_0.5s: 0`.
- macOS host: `test-iap: ok` (`guest 2 0`, `accessory 2 0`), `test-iridium-ctld: SKIP`.
- Regression proof on `c113c629`: `test-iridium-ctld.sh` FAIL (`volume set leading space: expected failure, got success (42\t0)`); `test-iap.sh` FAIL (`40 ticks/0.4s`); reproducers on `c113c629` showed `rc=0` on plain stderr exit-1, `rb_file=soft-err` on `error\t` exit-0, and `rb_file=.rockbox-rockpod`.
- ARM cross-build (`arm-linux-gnueabihf-gcc -std=gnu99 -Wall -Wextra -Werror -O2`): OK (`iridium-ctld` 27580 B, `podium-iap` 13856 B).
- `sh tools/hwmap check`: `198 row(s) checked, all sources agree`.

Not verified: live Y2 deployment, X11 Control Center clicks, physical dock accessory, real iPod Classic pairing. Do not flash.
