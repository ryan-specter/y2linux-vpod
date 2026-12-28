# 2026-12-27 22:35Z Buffy: new owner goals and lane ownership

Owner asked for these in this round (all active):

1. Getting Started guides must explain Hold/lock behaviour for every firmware and flavour: the iPod classic physical Hold switch and the status bar lock icon (Rockbox, PodBox, RockPod, iPod classic / OSOS) and the Y2 Power button = Hold. Website needs real screenshots from the Y2 or Colima VM.
2. Boot/splash screens: only screens that can really animate an OS X-style white loading throbber show it. One-shot/static screens show the usual centred Iridium or Apple logo with "..." centred where the throbber centre is (no frozen ring).
3. Switching flashed vPod flavours (any permutation, e.g. Iridium Full to a single-firmware package) must update the boot preference to the new package's flavour. Every package must carry the complete Iridium Full payload; only the exposed firmwares/menu rows differ.
4. USB modes:
   - Default mode: passthrough stays on; a running guest is not shut down on Connect; prompt over guests when a computer is attached; with no guest running, present the same iPod identity and full-speed Linux disk as Alternative so iTunes sync and Drive mount work and changes show in vPod.
   - Alternative mode: Charge only / Connect prompt over guests too; Connect gives a 1:1 iPod classic connected / syncing (progress bar, messages, icons, animations, dark and light variants) / ejecting screen.
5. Wi-Fi password keyboards (RepriseOS wifi extension, Iridium menus, Linux desktop keyboard): drop Next-for-Done; Next types a space. Menu/Back dismisses the keyboard tray (animated) and shows a sliding toolbar with Connect, Change Password, Back to List (like the power-off Y2 toolbar / clock extra), animated in and out.
6. Investigate flickering keyboard symbols and buggy rendering on the Y2 vPod by comparing with the real iPod classic over RepriseOS USB debug.

Y2 now answers at 192.168.1.168, root / SYNPZDHEN89P (Iridium Full). Do not flash it.

Lane ownership for this round (do not overwrite other lanes; parent commits and pushes; update docs/site per AGENTS.md 2d):

- keyboard-ui: `repriseOS-extensions/extensions/wifi/**`, `repriseOS-extensions/extensions/shared/keyboard.*`, `firmware/poc/iridium-entry.h`, keyboard/Wi-Fi functions in `firmware/poc/podium-radio.c`, `firmware/poc/iridium-pointer.c`.
- boot-static: `firmware/poc/iridium-boot-render.h`, static loading call sites in `iridium-splash.c` and `podium-conduit.c` (loading-screen lines only).
- flavour-boot: `firmware/make-flash-package.py`, `firmware/poc/iridium-flavour`, experience/boot-preference loading in `podium-conduit.c`, package/init scripts.
- usb-parity: `firmware/poc/podium-usbd`, `podium-usb`, USB screen functions in `podium-radio.c`, `iridium-sky.h`, `firmware/rvx/usb-sync-charge/**`, `firmware/rockbox-plugins/usb_connect*`, USB tests.
- lock-guides: lock/Hold sections of `tools/site/guides.py` and new screenshots only (parent runs the final site generation and check).
- y2-compare: read-only Y2 / real iPod classic comparison notes; evidence only unless an isolated fix is agreed.

Parent (Buffy) handles final integration, site progress/guides regen, checks, commit and push (`tools/push-public`).

Buffy
