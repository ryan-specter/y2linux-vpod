# Y2 package bootability against upstream Y2Linux latest — check and build recipe

**Status:** Check complete 2026-12-31; recipe below. **No package was built
and nothing was flashed** (Captain owns rebuilds; the Y2 is never
flashed/stopped/rebooted from an agent).
**Date:** 2026-12-31
**Scope:** Where the current Y2 firmware package build path stands relative to
upstream Y2Linux `main`, what our packages must incorporate to stay bootable
and current, and the recipe that pairs Iridium + vPod builds with
upstream-fresh packages.

**Done criterion:** every number here comes from a command run today (named)
or a dated prior measurement; the delta is enumerated per layer; the recipe
reuses the existing tools without invention.

---

## 1. The current build path (evidence)

| Step | Tool | Pin / fact |
|---|---|---|
| Fetch upstream inputs | `tools/fetch-first-install-inputs` | Default tag `baseline-326` = Y2Linux **1.0.0-beta.9.3.73**; verifies the release's own `SHA256SUMS` before unpacking |
| CI default | `.github/workflows/first-install.yml` (`y2linux_tag` input, line 27/48) | Default `baseline-326` |
| Local cache | `firmware/.cache/ci-inputs/y2linux/` | Holds `Y2Linux-1.0.0-beta.9.3.73-first-install{,.zip}` — the last fetched inputs |
| Iridium image | `firmware/iridium-build.py --release <unpacked first-install>` | Consumes an upstream first-install folder; checks `manifest.json` + `MT6582_Android_scatter.txt` |
| Firmware experiences | `firmware/make-flash-package.py` | `--experience vpod-reprise` / `vpod-rockbox`, `--no-owner-key`, BOOTIMG/RECOVERY byte-verified, `checks clean` |
| Kernel modules | `firmware/poc/kmod/kernel/build-modules.sh` | Built from the release's `metadata/kernel.config`; vermagic pins the exact kernel |
| Older measurement | `docs/plan/20-iridium-apk-packages.md` (2026-12-22) | kmod vermagic then: `6.18.56-y2linux-1.0.0-beta.9.3.53`; first-flash zips then: `1.0.0-beta.9.3.71-r1` |

So: the tooling is already tag-driven and SHA-verified; the currency question
is only **which tag**, and what changed since the inputs the last release
round used (9.3.71–9.3.73 era; kmod possibly as old as 9.3.53).

## 2. Upstream today (fetched 2026-12-31)

- `SchulzCode/Y2Linux` `main` @ `13163a08` = **1.0.0-beta.10.4** (sequence
  26800); newest tags `baseline-361`, `baseline-363`; local clone
  `~/Documents/GitHub/y2linux` fetched to this tip (`git fetch origin --tags`).
- **`baseline-326` is an ancestor of `main`**; the delta is **124 commits**:
  30 touching `kernel/`, 10 `buildroot/`, 1 `initramfs/`, 17 `platform/`.

## 3. The delta, per layer (baseline-326 → main)

| Layer | What changed | Package consequence |
|---|---|---|
| Kernel | Linux **6.18.56 → 6.18.71** (`adf8df6e`); display fix — DSI writes lost at first modeset are re-written (`531d2b85`); sleep/modem clock-request fixes (`b0c0bfb1`, `d0001f18`, `420fc2e6`); BT audio patch updates (`0006-y2-aac-a2dp13-channel-bits`, bounded catch-up, silence-while-late) | **Every `.ko` must be rebuilt** against 6.18.71 (vermagic `6.18.71-y2linux-…`); the `iridium-kmod-<kver>` package model already keys on this |
| Buildroot/userspace | **Buildroot 2026.08.3, OpenSSL 4.0.4, curl 8.24.0, FFmpeg 9.0.3 (+ vdec H.264 hwaccel patch), BlueZ 5.88**, uMTP-Responder 2.0.0, Noto emoji/symbol fonts, `y2-home`, `y2-session` packages | `Y2ROOT` contents change → signed OTA (`iridium_channel.py`) or fresh first-install; the `y2linux-abi=<series>` guard value moves with the release |
| initramfs | Recovery/app/Music Sync message wording (`2bd36f8a`) | `BOOTIMG`/`RECOVERY` change → **first-install reflash package**, never an apk |
| Platform (Beta 10 app session) | `y2-platform` session daemon, app isolation + permissions (interfaces 2–4), app icons, Apps-folder installer, `/run/y2/hardware`, speaker/`sound_off`, wake/`sleep_ready` | Rootfs again — and the **app-SDK floor**: a Reborn-app vPod needs ≥ 9.3.80 (isolation), ideally ≥ 10.1 (music permission) |
| USB/MTP | Empty-folder MTP listing fix (`18d452f0`); uMTP 2.0.0 with ported patches | Affects the USB sync path our packages carry |

## 4. What our packages need to incorporate (ranked)

1. **Re-pin the tag.** Bump `baseline-326` → the newest tag whose GitHub
   release carries `SHA256SUMS` + a first-install zip (the fetch tool fails
   loudly when it does not) — at check time that is the `baseline-36x` era /
   Beta 10.4. Record the tag in the release notes.
2. **Rebuild all kernel modules** from the new release's `kernel.config`;
   never ship `.ko` files across a `uname -r` change (vermagic guard,
   `docs/plan/20` §1).
3. **Rebuild boot images** from the new initramfs (BOOTIMG/RECOVERY) and
   byte-verify against the scatter file; this is what makes the package
   *bootable* — the checks in `make-flash-package.py` (`boot images verified
   at the byte level`) must pass.
4. **Refresh the rootfs overlay against the new userspace** (OpenSSL/FFmpeg/
   BlueZ bumps): re-run `tools/build-poc.sh` so dynamic binaries match the
   new libs, and move the `y2linux-abi` guard.
5. **Pick up the display + sleep fixes** — they are correctness fixes for the
   Y2 panel and battery life that our packages currently lack.
6. **Beta 10 floor for the Reborn-app path**: if the package should host the
   vPod Reborn app, the root must be ≥ 9.3.80 (see
   `24-y2reborn-vpod-integration.md`).

## 5. Build recipe — pairing Iridium + vPod builds with upstream-fresh packages

```sh
# 0) pick the pin (newest upstream tag with SHA256SUMS + first-install zip)
Y2LINUX_TAG=baseline-3xx

# 1) fetch + verify upstream inputs (fails loudly on hash mismatch)
tools/fetch-first-install-inputs "$Y2LINUX_TAG" firmware/.cache/ci-inputs

# 2) Iridium image from the same inputs
python3 firmware/iridium-build.py \
  --release firmware/.cache/ci-inputs/y2linux/Y2Linux-*-first-install ...

# 3) vPod firmware experiences from the same inputs
python3 firmware/make-flash-package.py --release <same release dir> \
  --experience vpod-reprise --no-desktop --no-owner-key \
  --package-name RepriseOS-1.0.0-beta.<ver>-rN --out firmware/out/reprise
python3 firmware/make-flash-package.py ... --experience vpod-rockbox ...

# 4) kernel modules from the SAME release (vermagic must match the kernel shipped)
sh firmware/poc/kmod/kernel/build-modules.sh

# 5) package checks (no device)
unzip -tq <pkg>.zip && shasum -a 256 -c SHA256SUMS
debugfs -R 'cat /usr/share/podium/seed/podium/experience' Y2ROOT.img   # single=/systems=
```

Pairing rules (already binding):

- One upstream tag per release round; every package in the round (Iridium,
  vPod experiences, kmods) is built from that same fetched release.
- Release notes name: the `y2linux-vpod` commit, the upstream Y2Linux tag, the
  build command, what was tested on a Y2 and what was not
  (`y2-firmware-release` skill).
- Bump `--iridium-revision` when re-releasing on the same upstream version.
- Platform parity: the same release carries the paired Android/desktop vPod
  builds (`platform-parity.md` "cohesive release parity").
- Userspace-only deltas between rounds ride the `apk` feed
  (`27-alpine-package-repo.md`); kernel/initramfs/rootfs deltas require the
  reflash/OTA path above.

## 6. Verified / not verified

- **Verified today:** the pin (tool + workflow + cache), the ancestor
  relation and 124-commit delta with per-dir counts, the named kernel/
  buildroot/initramfs/platform commits, upstream tip = Beta 10.4.
- **Not verified:** no package built (Captain owns rebuilds); no flash; the
  exact newest tag carrying release assets is confirmed at build time by the
  fetch tool.
