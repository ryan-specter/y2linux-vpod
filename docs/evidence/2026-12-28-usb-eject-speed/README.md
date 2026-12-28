# USB eject and speed live run (2026-12-28 12:35–12:46Z)

Captured during the USB lane's first live Y2 pass before the follow-up
verification. The raw files in this directory are the original logs and panel
frames:

- `usb-test.txt` — Mac `dd` 32 MiB write to `/Volumes/RYAN'S Y2` at 7.77 MB/s
  (old baseline 1.54 MB/s), then `diskutil eject` (`rc=0`) and the runner
  bridge's `CBW op 0x1b` / `START STOP UNIT` log lines.
- `eject-fixed-usbd.txt`, `eject-fixed-snapshot.txt`,
  `eject-with-new-usbd.txt` — repeated `diskutil eject` runs while developing
  `podium-usbd`; the final run (`eject-fixed-snapshot.txt`, `podium-usbd`
  `75bab6cb...`) shows the volume gone within 2 s and the guest keeping the
  port (`computer ejected the disk; the guest keeps the port until the cable
  is replugged`).
- `panel-before-eject2.png`, `panel-after-eject-fixed2-menu.png`,
  `panel-after-key-q.png` — panel frames around the eject (Connected screen
  before; iPod menu after, showing the guest stayed usable). No camera frame
  of the Y2 is in this directory; the camera saw the desk.

Follow-up measurements, cold-read test and Alternative-mode run are in
[`../2026-12-28-usb-verify/README.md`](../2026-12-28-usb-verify/README.md).
