# Settings inside the iPod systems

Bluetooth, Wi-Fi and sound output belong in the menus of the firmware that runs, not only
in Iridium's. This page has the rule and the state of the work. **The calls themselves,
with every operation and answer, are in [IRIDIUM-REPRISE-BRIDGE.md](IRIDIUM-REPRISE-BRIDGE.md).**

## The rule

The guest draws; Linux supplies data and does the work. A Bluetooth list in
Rockbox is a Rockbox list, scrolled with Rockbox's wheel handling and themed by
the Rockbox theme; a Bluetooth row in retailOS is a retailOS Settings row.

Both guests have their own text entry, so Linux should draw a password screen
for neither: Rockbox has an on-screen keyboard, and retailOS has the Search
keyboard (measured below). The Linux entry screen in `podium-radio.c` is the
current fallback, not the target.

A menu entry exists only when the package has the feature: the guest asks
Linux for the feature set first (operation 1) and hides what the build left
out, exactly as the Iridium menu does from `/data/podium/experience`.

## State

| Firmware | What it has |
| --- | --- |
| RepriseOS | Wi-Fi, Bluetooth, YouTube Music and USB Sync or Charge (`usb-sync-charge`, in `firmware/rvx/`) as its own rows, with a keyboard for the wheel |
| Rockbox 4.0 for the 6G | Bluetooth, Wi-Fi and YouTube Music as plugins, plus the USB Connect plugin (`usb_connect.c`), drawn by Rockbox (`firmware/rockbox-plugins/`) |
| Rockbox forks with another plugin version | small plugins that open Iridium's page (call `0x100`) |
| Builds without a plugin loader (PodBox 26.12.19) | the Quick Menu: Menu and Select together |
| Revision OS | nothing of ours yet; it needs its own build of an extension |
| iPod Classic 2.0.5 | the Quick Menu; rows of its own are research, below |

Measured on the player on 2026-12-10: the 2.0.5 software has a keyboard of its own, in
Search. Linux has to draw a password page for no firmware.

## retailOS: Settings rows

From the hook map in `RUNTIME-HAL.md` §4.1, a native row needs three things
patched in at load time (all-or-nothing, like the hold-switch patch):

1. a row descriptor appended to the Settings row list (40-byte records; kind
   at `+0`, preference id at `+26`);
2. a handler object whose class table's get/set entries (`+0x8c`, `+0x90`)
   are short stubs that issue hypercall `0x101`;
3. one more `register_settings_handler(handler, pid)` call at boot
   (`0x1d32d0`), with an unused pid.

The rows are Bluetooth (on/off, then a list), Wi-Fi (on/off, then a list) and
Audio output. Lists reuse the firmware's own list controller once it is found;
until then a row may open the Linux list screen with `0x100`, so the row is
native even where its list is not yet. Text entry uses the software's own keyboard.

Next reverse-engineering step: with the Settings menu on screen, find the live
row objects in guest RAM (first word `0x0066ec80`) to locate the row list and
its string ids, then add the rows and confirm them on the player.
