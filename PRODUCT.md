# Product

<!-- impeccable:product-schema 1 -->

## Platform

embedded: Innioasis Y2 music player running Y2Linux. The UI draws straight to
a 480x360 framebuffer (32 bpp) from static C programs. Input is the Y2's
click wheel (turn = up/down detents, fast turn = page detents), its Center,
Menu (Back), Left, Right and Play buttons, and Power. No touch, no pointer.

## Users

Enthusiasts who flash Iridium to use and test iPod systems on the Y2:
the iPod's own software (retailOS), stock Rockbox and Rockbox forks
(PodBox, RockPod, more over time), and Y2Linux itself. They switch between
systems often, try new builds, and need the device's tools (Wi-Fi,
Bluetooth, drive formatting, updates) and rescue combinations close at hand.
Everyday listeners are served by auto-start into the last system.

## Product Purpose

Run iPod operating systems on the Y2 as if the Y2 were an iPod: unmodified
or lightly patched retailOS and Rockbox builds run natively, with Linux
underneath doing the heavy lifting (disk, audio, Bluetooth, Wi-Fi, USB). The
home screen (the boot selector) is where the owner picks a system, manages
the device and finds help. Success: a system starts in one press; nothing
the owner needs to recover the device is more than two presses away.

## Positioning

One player, several iPod experiences, all sharing one iPod drive and one
music library, with Linux's radios and services reachable from inside them.
A click-wheel game and Rockbox preservation platform as well as a player.

## Interaction

- The home screen should feel like part of the iPod: an iPod-style menu
  (title bar, full-width rows, highlighted selection, wheel scrolls, Center
  opens, Menu goes back). No Apple logos, trademarks or copied assets.
- Rescue paths must always be documented on the device: Menu + Select opens
  the Iridium Quick Menu, whose Advanced > Shut down iPod returns here; Power
  toggles the iPod hold switch.

## Content

- Systems: iPod (retailOS), Rockbox (stock 4.0), installed Rockbox builds,
  Reborn (the Y2's own player) and Desktop (LXDE-style, with a login). A
  Mac-formatted (HFS+) iPod drive is mounted by Linux through a loadable HFS+
  module; Rockbox plays it through a read-only generated FAT view, while
  FAT32 is still required for Rockbox writes.
- Tools: Wi-Fi, Bluetooth, wireless audio, format the iPod drive (Windows
  FAT32; Mac HFS+ with Disk Utility), rebuild the music library, update
  Rockbox builds over Wi-Fi.
- Settings: brightness, click, auto-start, SSH, remote desktop, passwords,
  library rebuild.
- Help: button combinations, rescue, what each system is.
