# vPod vs Iridium Linux: branch and repo split plan

Status: draft, ready for review. No branch rewrites, no new remote repository
and no upstream pull request were made.

## Goal

Keep vPod as one cross-platform project with one shared runner, and give the
Iridium Linux distribution its own home so the two can move independently:

- **vPod repository** (existing `ryan-specter/y2linux-vpod`): shared
  `firmware/runner`, hosts and packaging for macOS, Windows, Linux desktop,
  Android, iOS, Alpine, Y2Reborn app SDK and the Iridium hardware adapter.
- **Iridium Linux repository** (new fork of upstream Y2Linux, working name
  `iridium-linux-src`): Iridium desktop, menu/quick-menu, Reborn packaging
  patches, logos/battery/preboot assets, Y2 kernel/rootfs overlay, and the
  Iridium-side host adapter that embeds the vPod runner as a package or binary.

vPod must not require Iridium. Iridium may pin or bundle vPod, but vPod hosts
on other systems never import Iridium code.

## Ownership map (current tree)

| Area | Current location | Destination |
| --- | --- | --- |
| Classic machine, runner, JIT, frame stream | `firmware/runner/` | vPod repo (shared) |
| Guest firmware assets, extensions, games | `firmware/guest/`, `repriseOS-extensions/`, `games/` | vPod repo |
| Desktop/phone hosts | `platform/{macos,windows,linux,ios,android,alpine-armv7,y2reborn-sdk}` | vPod repo |
| Iridium host contract | `platform/iridium-y2/` | Split: contract stays in vPod repo; implementation stays in Iridium repo |
| Iridium desktop/menu, quick menu, Reborn mode | `firmware/poc/podium-*.c`, `iridium-*` scripts, `desktop-overlay/` | Iridium repo (or `iridium/` overlay tree) |
| Y2Linux/rootfs/kernel packaging and Reborn patches | Iridium overlay + upstream Y2Linux | Iridium repo on top of upstream Y2Linux |

Rule: if a change is useful to every vPod host (runner, JIT, input bytes,
frame stream, hardware-independent bug), it lands on the shared vPod branch
and is consumed by Iridium. If it exists only to assemble the Iridium Linux
image or its UI, it lives in the Iridium repo.

## Branch plan

In the vPod repo (existing branches stay, no history rewrite):

- `main`: merged vPod targets, published through `tools/push-public`.
- `platform/iridium-y2`: thin Iridium hardware-adapter docs/contract and, if
  needed, a small host shim; no Iridium distro files.
- `platform/y2reborn-sdk`, `platform/alpine-armv7`, `platform/{macos,windows,linux,ios,android}`:
  unchanged target branches.
- `y1`: frozen as-is, owned by its port author (norocoral). Never rewritten
  or deleted; Y1-relevant findings go through the maintainer, not a direct
  push.

In the new Iridium repo (fork of Y2Linux, keeping upstream history):

- `upstream/main` (or vendor/main): fast-forward mirror of upstream Y2Linux.
- `iridium/main`: Iridium baseline tracking a pinned upstream tag/release.
- `iridium/rebuild`: integration branch where upstream updates are merged
  selectively and tested on the Y2 before `iridium/main` moves.
- Release tags: `iridium-vX.Y.Z` plus the upstream tag in release notes.
- Short-lived topic branches only; no force-push to `upstream/*`.

## Execution steps (when approved)

1. Create the fork under the project's GitHub organisation with a clear name
   (`iridium-linux-src`) and keep Y2Linux upstream as a read-only remote.
2. Import the Iridium overlay from the vPod repo (`desktop-overlay/`,
   `podium-reborn.c`, menu/quick-menu scripts, branding assets, preboot/
   battery/logo files) into the Iridium fork on `iridium/main`, preserving
   upstream history. Do not move vPod runner files.
3. Make the Iridium fork consume vPod as a versioned build artifact or pinned
   submodule/release (runner binary + guest assets + manifest), with a
   script that records the vPod commit/tag used in each Iridium image.
4. Leave `platform/iridium-y2/` in the vPod repo as the contract between the
   two repositories; delete nothing from existing vPod branches until the
   Iridium repo builds an equivalent image.
5. Guardrails before pushing:
   - `y1` untouched and unmentioned in commit history rewrites.
   - no upstream Y2Linux/Y2Reborn pull request without a human approval.
   - Iridium-specific patches touching Y2Linux stay in the fork, with a note
     of which ones are candidates to send upstream.
6. Tell the Y1 maintainer (norocoral) about the split through the project's
   usual channel, including that the `y1` branch is unchanged.

## Risks and open questions

- Upstream Y2Linux/ Reborn baseline: local checkouts reviewed on 2026-12-30 are
  older than the Beta 10 baseline requested for Iridium; the fork must first
  fetch the current upstream Baseline (Y2Linux and Reborn) and record the
  exact tags.
- Reborn modularisation may move desktop/power menu code; the split should not
  fork Reborn internals, only keep Iridium patches on top until Reborn is an
  installable APK package.
- Release automation for the combined Iridium + vPod zip and the desktop/mobile
  vPod zips must remain in one place (vPod CI or a small release manifest) so
  every release still ships matching vPod builds.
