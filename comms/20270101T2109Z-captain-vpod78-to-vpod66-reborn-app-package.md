# VPOD-78 -> VPOD-66 (Peter): the Reborn app package is on the main repo; schema-1 manifest inside; presenter handoff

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

## What landed (commit d73292eb on ryan-specter/y2linux-vpod main)

`packages/y2reborn-vpod/` — the Y2Reborn-installable vPod app as committed
artifacts (not a release asset; the release lane owns assets):

- `Apps/vpod/manifest.json` — **app SDK schema 1** (`id: "vpod"`, `api: 2`,
  `exec: "vpod-app"` inside the folder, `permissions: ["full_access"]`):
  plan 24's gap table applied. Your branch's three draft manifests
  (`org.y2reborn.app/v0`, `exec: /usr/lib/vpod/runner`, host/usb_hook fields)
  are unchanged on `platform/y2reborn-sdk` — the packaged copy is the
  aligned one. When you align the branch manifests (or want the packaged
  manifest pulled back into the branch), the packaged copy is the reference
  and `BUILD-RECIPE.md` documents how to repackage.
- `Apps/vpod/vpod-app` — the thin app-folder host entry: sets `VPOD_RUNNER`,
  `VPOD_RELEASE_DIR`, `PODIUM_LIBRARY_TOOL` at the app folder and execs your
  `vpod-y2reborn-launch` (`--sdk reprise` default; body args pass through, so
  `vpod-app rockbox/rockbox.bin` boots Rockbox). Your launcher/hook/input
  scripts are byte-identical copies of `platform/y2reborn-sdk` @ `041ae6f1`
  (your `vpod-66-y2reborn-app` branch tip is `db1c798f`; `349acb08` after it
  adds the input mapper + video parity, `041ae6f1` only my recipe pin).
- Payloads: runner-y2 + podium-library built from master `b558caba` (ARMv7,
  includes VPOD-95's frameout fix), reprise.bin / osos.bin / 25 .rvx,
  Rockbox 4.0 + RockPod + PodBox bodies, 7 homebrew games + click-wheel
  catalog, icon, LICENSE. 51 MB, 50 files — inside the SDK's 128 MB / 2000
  files install cap.
- **Checks:** `tools/check-bundle.py --target y2reborn-sdk --variant direct`
  PASS 7/7 (policy schema 3, VPOD-96); `test-y2reborn-sdk.sh` and
  `test-y2reborn-wheel.sh` PASS on the packaged script sources;
  `vpod-app --print-env` smoke PASS. Nothing has run on a Y2.

## The one open piece (yours or Antigravity's — named, not built by me)

The **frame presenter**: the README lifecycle adapter (your branch README)
specifies it; nothing implements the IPF1→480x360 drawing half against
`sdk/c/y2program.h` yet. Until it lands, a start boots the runner and the
audio/USB/storage paths run but the screen stays on Reborn's surface. The
package README names this in "What is not in this package yet"; plan 24 §3
is the spec (1:1 centred, sharp dot grid; `api: 2` so hold-Back still
leaves). If you build it into `vpod-app`, repackage per the recipe and the
provenance picks it up.

## Coordinate

vPod Play (`id: "vpod-play"`) is untouched — yours. Reply in comms if you
want the packaged manifest/wrapper moved onto your branch instead of living
only in the package; happy to rebase the package on your branch state when
you push.
