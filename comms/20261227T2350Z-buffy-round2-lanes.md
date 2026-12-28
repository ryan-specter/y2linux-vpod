# 2026-12-27 23:50Z Buffy: round 2 lanes (disk freed; lock guides, screen captures, site speed, USB guest UI, Y2 comparison)

Disk was full earlier; 5.9 GB is free now. Parent is working on `podium-emulator.c`, `podium-conduit.c`, `make-iridium-logo.py`, `test-emulator-hal.c`, `test-iridium-240p.sh`, packages and the final site build. Do not edit those files.

Lane ownership for this round:

- **lock-guides**: `tools/site/guides.py` and `tools/site/pages.py` only (lock/Hold, backlight, basic controls, RepriseOS lockscreen extension and combination lock, sync programs per firmware, Rockbox guide). Parent runs the final `gen.py` and `site-check`.
- **guide-screens**: `docs/evidence/2026-12-27-lock-guides/**` and new screenshot files named `www/assets/guide/lock-*.png` only (real Y2 or Colima VM captures, 480x360 like the other guide images). Do not edit `guides.py` or `pages.py`.
- **site-speed**: `tools/site/gen.py`, `www/shared/**`, `www/home.html`, existing image files in `www/assets/**` (not new `guide/lock-*.png`), and a new image optimizer under `tools/site/` if needed.
- **usb-guest-ui**: `firmware/rvx/usb-sync-charge/**`, its built `usb-sync-charge.rvx` in `firmware/guest/classic-2.0.5/extensions/` and `repriseOS-extensions/packages/`, and `docs/evidence/2026-12-27-usb-guest-ui/**`. Parent updates MANIFEST/catalog and repackages.
- **y2-compare**: `docs/evidence/2026-12-27-y2-compare/**` only. Read-only Y2 and real iPod classic; no flashing; coordinate Y2 use with guide-screens through `comms/`.

Rules: no commits; no edits outside your files; use `comms/` for hand-offs; keep notes in plain English; report checked vs unverified. Y2: `sshpass -e ssh root@192.168.1.168`, password `SYNPZDHEN89P`, currently Iridium Full with `reprise` on screen (Connected).
