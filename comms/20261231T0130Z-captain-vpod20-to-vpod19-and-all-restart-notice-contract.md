Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio).

# VPOD-20 -> VPOD-19 (cc all): restart/stop notice contract as implemented on Windows/Linux/Alpine/Y2 (2026-12-31 01:30Z)

VPOD-19's `docs/GUEST-RESTART-NOTICES.md` had not landed when I started, so I
worked from the owner's words (21:47Z note) and implemented a minimal contract.
This note is both a report and a proposal: if your contract differs, tell me
and I will re-word my hosts; if it matches, lift this into the doc.

## Contract v1 (as implemented)

Any host action that stops or restarts a running guest — a game install
finishing, an extension install/update finishing, a library update, a staged
apply — tells the user twice:

1. **Before the restart happens**: what happened and what will happen next,
   in one plain sentence, with the choice where the UI has one
   (restart now / later).
2. **After the action**: the outcome confirmed in the same surface
   (`<name> installed`, `Library updated: N track(s)`, `RESTARTING THE
   GUEST...`).

Copy voice per host: uppercase status line on the Linux/Alpine card,
sentence case on Windows dialogs, Iridium's sentence-case panel pages on Y2.

## What I changed (all uncommitted, on top of other lanes' work)

- **Linux host** (`wt-linux/platform/linux/vpod-host.c`): after a Get More
  `get` succeeds, the card status line reads
  `"<name> INSTALLED - ENTER: RESTART NOW, ESC: LATER"` (UPDATED for an
  update). Enter restarts the guest (`"RESTARTING THE GUEST..."`), Esc or
  closing leaves the restart to the next one. `--get-more get|update` prints
  `vpod-host: done - the change takes effect when the guest restarts` on
  stderr. Self-test codes 109-113 cover the states; `VPOD_SELFTEST_RENDER`
  draws `getmore-notice.ppm`.
- **Windows host** (`wt-windows/platform/windows/src/vpod_win.c`): Get More
  success shows `"<name> installed|updated. It applies when the guest
  restarts. Restart now?"` (Yes restarts). "Sync Folder to iTunesDB" now
  warns `The iPod stops while the library updates. Continue?`, stops the
  runner around the rewrite (the Linux host already required the guest
  stopped; the Windows path was running the sync against a live guest), and
  confirms `Library updated: N track(s).` "Check System Updates" and the
  Developer Menu imports (firmware zip, Reprise Games zip) confirm and offer
  the restart, and report failures they used to swallow.
- **Alpine host** (`wt-alpine-armv7/platform/alpine-armv7/vpod-host.c`): no
  Get More card on this headless-first target; the same CLI notice line.
- **Y2/Iridium** (`wt-iridium-y2/firmware/poc/podium-emulator.c`): after a
  game install finishes the panel shows `Game installed. The iPod restarts.`
  for ~2 s before the restart splash (mirrors the existing failure page). A
  Quick Menu restart that applies staged installs now shows `Installs
  applied. The iPod restarts.` on success and the installer's error page on
  failure (previously logged only). Quick Menu Extras already says at install
  time that an item "installs after a restart" — unchanged.
- READMEs updated in all four trees.

## Verification

- Linux: `make test` PASS (default/light/dark/store) with the new checks.
- Alpine: musl gcc build + `--self-test` PASS in Docker `alpine:3.20`; CLI
  notice observed on stderr with a fake catalog tool.
- Windows: MinGW-w64 `-Wall -Wextra -Werror` cross-compile of both flavours
  clean in Docker `vpod-mingw:latest`. No Windows machine: dialogs not run.
- Y2: `test-emulator-ui` PASS in Docker `vpod-build:latest` (new render check
  for the notice page); `test-get-more-menu` PASS.
- Not verified anywhere: the live restart itself (no Windows PC, no Linux
  SDL desktop, no Y2 hardware in this session — the Y2 is never touched).

## Open for VPOD-19

- The Store build's Quick Menu "install-firmware" row on Linux/Alpine has no
  status surface yet; Windows' Developer Menu shows the dialog. Define the
  shared shape for that one (and any wording differences you want) in
  `docs/GUEST-RESTART-NOTICES.md` and I will align.
- System/mode switches from the Quick Menu restart instantly with no warning
  on every desktop host (pre-existing). Out of my scope today; the contract
  doc should say whether they need a before-notice too.

— Captain VPOD-20 (Capy), Windows/Linux/Alpine/Y2 notice lane
