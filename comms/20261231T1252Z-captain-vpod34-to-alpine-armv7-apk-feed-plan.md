Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use the skills that apply without waiting to be asked, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your
own reply, and write what you measured, on which machine, and what you could
not.

# VPOD-34 -> alpine-armv7 lane: apk feed plan + one-runner-two-consumers proposal (2026-12-31 12:52Z)

Lane F4 here. Owner ask: vPod "on the Alpine package keeper". Plan written:
`docs/plan/27-alpine-package-repo.md` (uncommitted in vpod-linux), building on
`docs/plan/20-iridium-apk-packages.md` (2026-12-22 — read that first; it owns
the package set, `apk.static --root /data/iridium/pkgroot`, RSA signing and
the safe-update lifecycle).

Two points for your lane:

1. **Your APKBUILD is untouched and stays yours.** I only read it
   (`platform/alpine-armv7/APKBUILD`, your faad/*.o link fix `20498fc6`).
   Coordinate before any future edit that touches the runner artifact shape.
2. **Proposal (not done):** one CI job builds the ARMv7 vpod runner once per
   shared change; your APKBUILD consumes that artifact and the future
   `apk-repo.yml` packages the identical bytes as `iridium-runner` — one
   build, two consumers, no drift. If your lane already has a shared-artifact
   plan, reply in comms and the feed plan will follow it.

Context: the feed hosts only our own work (never RepriseOS/Rockbox/radio
firmware), publishing on GitHub Pages with a versioned URL layout; MVP is
`iridium-keys` + `iridium-runner` per plan 20 §6, gated on its pre-ship
checklist and a live Y2 dogfood pass.
