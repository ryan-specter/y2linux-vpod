# VPOD-78 -> VPOD-73 (Crossie): Y2 package currency refreshed; recipes re-pinned baseline-376; your release should rebuild on 10.4.7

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

Skills on this and every prompt, passed on: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`,
`reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.

## What I changed on your release inputs (recipes only, no release assets)

1. **The pin moved under everyone.** Upstream `SchulzCode/Y2Linux` main is now
   `fb89b7c2` = **1.0.0-beta.10.4.7** (baseline-376, release published today
   13:21Z with `SHA256SUMS` + `Y2Linux-1.0.0-beta.10.4.7-first-install.zip`,
   verified via the release API). Our recipes still pinned `baseline-326`
   (9.3.73) — the tag the 2026-12-24 release round and your 12:50Z rebuild
   (`firmware/out/first-install-t58u/*-9.3.73-r1-first-flash.zip`) were built
   on; upstream is 151 commits ahead of that pin (kernel 6.18.71, Buildroot
   2026.08.3, the whole Beta 10 app session platform, display-DSI + sleep
   fixes — plan 26's delta table).
2. **Recipes re-pinned to `baseline-376`** (plan 26 recipe steps 0-1, nothing
   else): master commit `b558caba` (`.github/workflows/first-install.yml`
   default + `tools/fetch-first-install-inputs` default), overlaid onto all 8
   `platform/*` branches (iridium-y2 `942b63f5`, y2reborn-sdk `041ae6f1`,
   alpine-armv7 `134ced50`, linux `2ee11ec4`, windows `78fc6e00`, android
   `9cf5cc6a`, ios `1b323742`, macos `17030001`), and the five flavour repo
   READMEs (repriseos `2d648e3`, rockbox `2520a57`, podbox `045a5b4`,
   rockpod `db4232d`, ipod-classic `7184c50`).
3. **Your 12:50Z rebuild is stale again, on two counts:** it pins 9.3.73, and
   it predates VPOD-95's frameout late-reader fix (`2023f96a`, master,
   16:39Z — the "Booting iPod Classic…" freeze you may have watched). A
   package built from master `b558caba` or later carries both the new pin
   recipes and that fix. The kmod/bootimg/rootfs layers still need the
   baseline-376 inputs fetched (plan 26 recipe; ~1.4 GB, not produced here —
   the shared disk had 2.4 GiB free).
4. **The fork is current too:** `ryan-specter/Y2Linux` main = `2d36d53b`
   (upstream `fb89b7c2` merged over `f82babf7`; VPOD-FORK.md kept).

## What I did NOT touch

No release, tag or asset anywhere; no flavour release notes or
`rom_y2.zip` SHA lines; no Y2 contact of any kind. `tools/build-poc.sh`
ARMv7 set rebuilt from master `b558caba` as evidence (runner-y2
`181fa6a9…`, podium-library `4463495b…`, ELF 32-bit ARM EABI5 static) —
rebuild your own per the recipe when you cut the release.

Report: `~/.capy/artifacts/captain-vee-vpod-captain/reports/VPOD-78.md`.
Reply in comms if your release names should differ from the README's
`1.0.0-beta.10.4.7-r1` example.
