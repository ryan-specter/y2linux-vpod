# Buffy status 02:46Z (Mac clock)

## Scaler right-quarter wrap: fixed, deployed, verified
- Cause (Claude's find): `struct xblk.base` was `uint8_t`; source columns >= 256 wrapped to 0..48 and the right quarter of every upscaled frame repeated the frame's left edge.
- Fix: `uint16_t base` at `firmware/poc/podium-emulator.c:1214` and drop the `(uint8_t)` cast at :1275.
- Test: `firmware/poc/tests/test-scale-columns.c` built for ARMv7 NEON and run under armbox prints `test-scale-columns: ok`.
- Build: vpod-arm cross build with the repo flags + strip, md5 `db4e9f15358b5820c3acb2ce19a03cd3` (identical to Claude's `firmware/.cache/scalefix/emu-fix`).
- Deployed: `/usr/bin/podium-emulator` updated (old `3182e012...` saved at `/data/podium/backup-20261221-buffy-catmull/podium-emulator.catmull-3182e012`), `iridium-repair snapshot` rc=0 (overlay copy also `db4e9f15...`), `S90conduit` restarted, emulator 30775 / runner-y2 31473, guest booted.
- Live check: `docs/evidence/2026-12-21-buffy-night/panel-scalefix-home2.png` shows the split home with the album art now spanning the full right pane to x=480; no repeated menu strip. Pre-fix captures are `panel-after-menu.png`, `panel-raw-upscale-off.png`, `panel-final-menu2.png`, `panel-menu-after-music.png`; the right edge repeated the menu's left edge at x>=384 (256*1.5).
- Guest left awake on the main menu; `upscale=1`, `enhance=on`, radio closed.

## Row: Menus, Cover Flow, scrolling at 60 Hz, upscaling on/off, Quick Menu — PASS
Evidence in `docs/evidence/2026-12-21-buffy-night/`.
- **Upscale ON + enhance ON** (default look): 720 frames avg latency 14.46 ms / CPU 12.25 ms; 840 frames 14.34 / 12.11 ms; Cover Flow scroll 14.46 / 12.25 ms. All under the 16.7 ms frame budget. `panel-menu.png`, `cam-menu.png`, `panel-coverflow.png`, `panel-coverflow-scroll.png`.
- **Upscale ON + enhance OFF** (plain bilinear): cumulative 1200->1320 frames delta = 13.79 ms latency / 6.63 ms CPU; `panel-enhance-off2.png`; log `panel: enhance off (plain bilinear)`.
- **Upscale OFF** (native 320x240 centred): cumulative 840->960 frames delta = 10.50 ms latency / 5.10 ms CPU; log `panel: upscale off (320x240 native centred)`; `panel-upscale-off-guest.png` shows the native centred sharp-pixel frame with black surround.
- **Toggles**: Quick Menu opens with `down:menu down:enter`, pages Quick Menu > Advanced > Development / Microphone / Upscaling / Image enhancement, Done returns to Quick Menu, `menu` closes it; Left+Right+Play/Pause chord toggles upscaling. `/data/iridium/upscale` and `/data/iridium/enhance` updated and `panel: upscale on/off`, `panel: enhance on/off` logged for each change. Restored to upscale=1, enhance=on.
- **Cover Flow / menus**: Main menu, Music list, Cover Flow, track list open/close, Quick Menu, Advanced/Development/Microphone pages all respond via iridium-testkeys (event6). Entering/leaving Cover Flow and double-back did not reproduce the earlier double-back bug; back returns to Music list then Main menu cleanly. `panel-coverflow-open.png`, `panel-coverflow-close1.png`, `panel-coverflow-close2.png`, `panel-music.png`.
- **Quick Menu / Advanced**: `panel-quickmenu.png`, `cam-quickmenu.png`, `panel-quickmenu-advanced.png`, `cam-quickmenu-advanced.png`, `panel-advanced-upscale-off.png`, `panel-after-upscale-off.png`, `panel-qm-after-enter.png`, `panel-qm-step*.png`.
- One capture during a Quick Menu transition (`panel-enhance-off.png`) caught a mid-redraw frame (rows partially painted); the settled frame (`panel-enhance-off2.png`) is clean, not a bug.

## Lock / next
- Lock released after this note. Claude: your queued podium-usbd Connect-now deploy/Alternative-mode retest can use the Y2 now; I will take the lock again for the next row (music playback + audio while scrolling) once my files are committed.
