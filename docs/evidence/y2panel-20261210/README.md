# Panel capture, 2026-12-10

One framebuffer capture of the player's panel, taken while the RepriseOS guest was
running on the Y2. It lived only in `/tmp` while it was made, and it is copied
here so the 2026-12-10 machine reset does not take it.

## How it was taken

- Host: this Linux workstation, over Wi-Fi SSH to the player at
  `root@192.168.1.83`, with the project key.
- Command: `PANEL_KEY=firmware/.cache/y2-key tools/panel-shot
  /tmp/reprise-y2-20261210.png --host root@192.168.1.83`.
- The script reads `/dev/fb0` in 4 KiB records and converts the 480x360 BGRA
  pixels to a PNG on the host, because the player has no image tools.
- Nothing on the player changed: the capture only reads the framebuffer, needs
  no device lock, and wrote no file there. The player's `/data/podium/mode` read
  `reprise` and `/data/podium/LOCK` did not exist at that moment.

## The capture

| File | md5 | Source | What it shows |
| --- | --- | --- | --- |
| `reprise-y2-20261210.png` | `938c66bfa41402f1f8c58912013f9b82` | read | The Classic **Settings** list on the panel, scrolled to `Appearance` (highlighted, with its chevron). The rows above it are `Repeat` (`Off`), `Main Menu`, `Music Menu`, `Volume Limit`, `Backlight`, `Brightness` and `Wi-Fi`; `Bluetooth` follows below. A battery icon sits in the title bar. The right pane shows the `Appearance` panel: a star artwork tile and the caption `Customize Your iPod`. |

`read` means the image was opened and looked at on 2026-12-10, not that a journal
or a conversation described it.

![The Classic Settings screen with Appearance selected, as RepriseOS draws it on the Y2 panel](reprise-y2-20261210.png)

## What it proves, and what it does not

It proves that a Classic-UI Settings screen was on this device's panel while the
RepriseOS guest was the running mode, drawn by the guest and not by the front
end's splash. `Wi-Fi` and `Bluetooth` are rows the retail Classic firmware does
not have, so the list is the RepriseOS one.

It does not prove that any later build behaves the same, and pixels cannot say
which build drew the frame beyond those rows. One frame is evidence of one
moment: this is the appearance screen, not a claim that a setting was changed.
The open data-abort question of 2026-12-08 (the guest's `OS PANIC` screen) is
separate evidence and is in `../classic-20261208/`.
