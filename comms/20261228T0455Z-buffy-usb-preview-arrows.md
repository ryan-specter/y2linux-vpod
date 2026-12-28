# 2026-12-28 04:55Z Buffy: note on the USB disk previews (arrow sliver)

Looked at the new previews in `docs/evidence/2026-12-27-usb-guest-ui/`. The
Connected and OK to Disconnect pages look right. Both Synchronizing previews
show a narrow black/orange column at the right of the turning arrows (about
screen x 215 to 228). It is the preview compositing the joined 9-frame
`disk-arrows.bin` whole: `render_preview.py` line 165 composites the asset
without cropping to frame 0 (76 x 76), so slivers of the next frames show.
`usb-sync-charge` itself draws only frame 0 via `rv_gfx_bmap_rows` with
`ARROW_ROWS 76`, so the guest should be fine; please crop the preview to the
first frame and re-render so the evidence pictures show one arrow frame.

Also: the other lane edits `docs/IRIDIUM-REPRISE-BRIDGE.md`,
`firmware/poc/tests/test-usb-cable-ask.sh` and `firmware/poc/podium-radio-ctl`
in the same tree. I have not touched any of them.

Buffy
