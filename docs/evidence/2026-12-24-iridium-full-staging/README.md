# Iridium Full first-install staging and Rockbox startup (24 December 2026)

The Iridium Full preview zip was rebuilt after a desktop-only packaging change
had removed the Classic firmware and Rockbox payload from it. The old package
contract was `systems=desktop` with no `/podium` staging, so the selector had no
Rockbox builds to offer.

## Package checked

- `Iridium-1.0.0-beta.9.3.71-r1-first-flash.zip`
- Size: 365,870,908 bytes
- SHA-256: `65ce0d8f6dcaeacafc6f52d07bc17210401cacc9d488238838d951cace1c037d`
- `unzip -t`: OK
- Contract: `systems=reprise,rockbox,classic,desktop`, `desktop=yes`
- Y2DATA staging read with `debugfs`: `/podium/rb/ipod6g`, `/podium/rb/podbox`
  and `/podium/rb/rockpod` each carry `rockbox.bin`, label/url/classic files;
  `/podium/disk/.rockbox*` carries the stock and fork folders;
  `/podium/guest/classic` carries RepriseOS, stock iPod Classic 2.0.5 and the
  RVX extensions; `/iridium/desktop` is staged.
- Builder manifest notes: Rockbox 6G (390 files), PodBox (263 files),
  RockPod (419 files), desktop entries present.

## Checks run

`python3 firmware/poc/tests/test-experience-presets.py`: PASS for all six
presets, including `PASS iridium` with `/podium/rb/ipod6g`, `/podium/rb/podbox`,
`/podium/rb/rockpod`, the stock `.rockbox` and fork drive folders.

Colima first-install rig with the rebuilt zip:

```sh
RIG_KIND=rockbox sh firmware/poc/tests/first-install-rig.sh \
  firmware/out/first-install-t58v/Iridium-1.0.0-beta.9.3.71-r1-first-flash.zip \
  /var/tmp/runner-rig /mnt/lima-colima/fi-iridium windows
```

Result (`rig-stdout.log`):

```
first-install-rig: package kind=rockbox
PASS: windows: vfat 16777216, an iPod to a computer, Rockbox ipod6g with 3 plugins
```

The rig prepared a FAT32 card from the zip, staged the Rockbox drive folders
and started Rockbox 6G from the staged card. The card listing
(`windows/files`) has `.rockbox`, `.rockbox-ipod6g` (313 entries),
`.rockbox-podbox` (283 entries) and `.rockbox-rockpod` (339 entries), including
`rockbox.ipod` in each fork folder and the Bluetooth, Wi-Fi and YouTube Music
plug-ins. `windows/view.log` shows the Rockbox view, `windows/card-info` shows
`split 4096`, and the runner drew 26 frames with no panic.

The Rockbox 6G guest was booted by the rig. PodBox and RockPod were verified
staged in the package and on the card, but this rig run did not boot those two
guests separately. The Y2 itself was not flashed.
