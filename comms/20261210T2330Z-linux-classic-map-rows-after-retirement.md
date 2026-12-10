# Open questions after the standalone Classic model was deleted

2026-12-10, Linux host. No player contact.

Seven hardware-map rows cited only the deleted standalone model. The production
machine does not model these facts, so they are not map rows until a production
trace or a device measurement proves them:

- `sector-4096-disk` and `classic-disk-firmware-partition`: the stock image's
  4096-byte partition layout and the LBA 8 / LBA 23381 values.
  `tools/make-firmware-disk.py` writes its own layout, so these need a fresh
  production read trace before they return.
- `mmio-0x3C600000-render-engine`: the claim that the block is polled from
  `0x083621b4` / `0x083621dc`. Re-check it on the production timer tick.
- `mmio-0x3C700100-timer8-control`: the ninth timer channel. The production
  timer model does not name `+0x100`.
- `mmio-0x3870001c-ata-status`: the `+0x1c` status word. The production ATA
  model reads status at `+0x70`.
- `gpio-classic-usb-insert` and `gpio-classic-charger-status`: GPIO group 12
  bit 3 (USB inserted) and group 11 bit 4 (charger status). The production
  machine does not drive them from the cable.

Also open: `tools/test-classic-ui` copies the runner-y2 source list from
`tools/build-poc.sh`. A source added to one list and not the other makes the
gate build a different machine. The list should come from one file.
