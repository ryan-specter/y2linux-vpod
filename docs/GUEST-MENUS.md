# Settings inside the iPod systems

For the wider host/guest contract (the shared volume, request files, game
installs and how the Wi-Fi, Bluetooth and YouTube Music extensions were built),
see `docs/IRIDIUM-REPRISE-BRIDGE.md`.

Most Iridium packages are sealed vPod players (`docs/EXPERIENCES.md`,
"Features"): no desktop, no Reborn, no SSH. On those players the only interface
is the guest's own, so Bluetooth audio, Wi-Fi and network audio streaming have
to be controlled from menus inside retailOS and Rockbox. This file is the
contract for those menus.

## The rule

The guest draws; Linux supplies data and does the work. A Bluetooth list in
Rockbox is a Rockbox list, scrolled with Rockbox's wheel handling and themed by
the Rockbox theme; a Bluetooth row in retailOS is a retailOS Settings row.

Both guests have their own text entry, so Linux should draw a password screen
for neither: Rockbox has an on-screen keyboard, and retailOS has the Search
keyboard (measured below). The Linux entry screen in `podium-radio.c` is the
current fallback, not the target.

A menu entry exists only when the package has the feature: the guest asks
Linux for the feature set first (`FEATURES` below) and hides what the build left
out, exactly as the Iridium menu does from `/data/podium/experience`.

## Status

| Piece | State |
| --- | --- |
| Rockbox plugins `bluetooth.rock`, `wi-fi.rock`, `wireless.rock` | shipped; each opens the Linux radio menu over Rockbox (hypercall `0x100`) |
| Linux side of every action (`podium-radio-ctl` verbs, `y2-radiod`) | shipped |
| Data hypercall `0x101` (below) | **shipped in the Classic machine** (`classic.c`,
  `s5l8702.c`): operations 1-11 and 13-27 answer from `podium-radio-ctl` or
  `iridium-youtube-ctl` through separate argv entries (no shell). A query gets
  3 s, a scan the seconds its request asks for plus 4 s, Wi-Fi join 20 s and
  YouTube playlists/search 20 s. A tool that fails without output answers
  `error<TAB>radio control failed`; one that outlasts its deadline is killed
  with its helpers and answers `...timed out`. Wi-Fi join passes the SSID as
  argv and the passphrase on stdin, so it never appears in the process list.
  Operation 12 returns an empty string on the native path. The call answers
  synchronously, so the `-2` ticket path is unused here. |
| RepriseOS Settings rows | `bluetooth.rvx`, `wifi.rvx` (with the click-wheel password keyboard) and `youtube-music.rvx` are in `firmware/guest/classic-2.0.5/extensions/` |
| Native Rockbox list plugin (`iridium.rock`) | specified here; needs the Rockbox 4.0 plugin headers |
| retailOS Settings rows | hook points known (`RUNTIME-HAL.md` §4.1); row list not yet located |

### Measured on the player, 2026-12-10

- **retailOS does have a keyboard**: the Search screen's text entry. An earlier
  version of this file said retailOS had no keyboard and made the Linux entry
  screen mandatory; that is wrong and the rule above is now corrected. The Wi-Fi
  password field is still the Linux `entry()` screen, because nothing yet calls
  the firmware's own entry.
- **The guest did not get far enough to reach it in that pass.** Run as
  `reprise` under the lock, driven through the real evdev path with
  `iridium-testkeys`, RevisionOS boots until its interrupts run and then wedges:
  the runner's last status lines are identical and the program counter sits in
  IRQ mode at `0x3080`. 32,193 guest frames arrived and all were empty, so the
  panel stayed on Iridium's splash. Evidence: `evidence/revision-20261210/`.
- **Two routes to the ask, both needing that boot fixed first.** (a) The front
  end opens the firmware's own Search screen with key events and reads the typed
  text out of guest RAM, which puts the passphrase in guest memory - the reason
  operation 9 and 12 of hypercall `0x101` are refused today. (b) The native route
  already described below: a retailOS Settings row whose text entry is the
  firmware's keyboard, called through the hook ABI, which needs the row list and
  the entry point located by decompile. (a) is smaller and works with the image
  as shipped; (b) is the design this file specifies.

## The data hypercall (`0x101`)

The existing call `0x100` only opens a Linux screen. Native menus need data
back, so the runtime gets a second semihosting call. It uses the same trap word
(`0xE7F600F5`), with `r0 = 0x101` and `r1` pointing at a parameter block in
guest RAM:

| Offset | Field |
| --- | --- |
| `+0` | operation (table below) |
| `+4` | request pointer (UTF-8, NUL-free, may be 0) |
| `+8` | request length |
| `+12` | reply buffer pointer |
| `+16` | reply buffer size |
| `+20` | ticket, written by the runtime |

`r0` on return is the reply length, `-1` for an unknown operation and `-2`
while the answer is pending. Every operation is asynchronous: the first call
starts the work on a runtime thread and returns `-2` with a ticket; the guest
calls again with the same block (ticket set) from its UI loop until it gets a
length. A guest thread is never blocked on a Bluetooth scan, so music and the
wheel keep running.

Replies are lines of tab-separated fields, which both guests can parse
without a JSON reader. The runtime answers by running the matching
`podium-radio-ctl` verb, so the Linux menu and the guest menus share one
implementation.

| Operation | Request | Reply lines |
| --- | --- | --- |
| `1 FEATURES` | — | `remote`, `wireless`, `youtube` with `yes`/`no` |
| `2 BT_STATE` | — | `power on\|off`, `connected <addr> <name>` |
| `3 BT_SCAN` | seconds | `<addr>\t<name>\t<paired 0\|1>\t<rssi>` per device |
| `4 BT_PAIR` / `5 BT_CONNECT` / `6 BT_FORGET` | address | `ok` or `error\t<text>` |
| `7 WIFI_STATE` | — | `ssid <name>`, `ip <addr>` |
| `8 WIFI_SCAN` | — | `<ssid>\t<security>\t<signal>\t<known 0\|1>` |
| `9 WIFI_JOIN` | `ssid\tpassword` | `ok` or `error\t<text>` |
| `10 AUDIO_ROUTES` | — | `<id>\t<label>\t<active 0\|1>`: speaker, headphones, each Bluetooth sink, each AirPlay/DLNA/Cast receiver |
| `11 AUDIO_ROUTE` | id | `ok` or `error\t<text>` |
| `12 ASK_TEXT` | prompt | the text typed on the Linux entry screen (retailOS only; the native path answers empty) |
| `19 YTM_STATE` | — | `signed_in\t<0|1>\t<name>\t<handle>` |
| `20 YTM_AUTH_BEGIN` | — | `code\t<user code>\t<url>\t<interval>\t<seconds>` or `error\t<text>` |
| `21 YTM_AUTH_POLL` | — | `pending` or `ok\t<name>\t<handle>` or `error\t<text>` |
| `22 YTM_LOGOUT` | — | `ok` |
| `23 YTM_LIKED` | — | tracks: `<id>\t<duration>\t<title>\t<artist>\t<album>\t<thumb>` then `ok` |
| `24 YTM_PLAYLISTS` | — | `<id>\t<count>\t<title>` lines then `ok` |
| `25 YTM_PLAYLIST` | playlist id | track lines as 23, then `ok` |
| `26 YTM_DOWNLOAD` | `id\ttitle\tartist` | `ok\tqueued` (the download runs in the background; the host uses the title and artist for the file name and tags) |
| `27 YTM_SEARCH` | query | track lines as 23, then `ok` |
| `39 SYSTEM_POWEROFF` | — | `ok`; the host stops the guest, unmounts, and powers the Y2 off |

`AUDIO_ROUTES` and `AUDIO_ROUTE` are absent when `wireless=no` (only speaker,
headphones and Bluetooth are listed). On a sealed build no operation reaches
SSH or VNC.

## Rockbox: `iridium.rock`

One plugin under `rocks/apps` (and in the Rockbox main menu through a
`.rockbox/menus` shortcut) with three lists: Bluetooth, Wi-Fi, Audio output.
It is written in C against the Rockbox 4.0 plugin API of the build it ships
with (`simplelist`/`gui_synclist` for lists, `kbd_input` for the Wi-Fi
password, `splash` for progress), compiled freestanding for the plugin load
address, and given the header of a plugin from the same build, as
`firmware/poc/rockbox_plugins.py` already does for the one-call plugins. A
fork without a plugin system (PodBox) keeps the Menu+Select chord to the Linux
menu.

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
native even where its list is not yet. Text entry always goes through
`ASK_TEXT`, because retailOS has no keyboard.

Next reverse-engineering step: with the Settings menu on screen, find the live
row objects in guest RAM (first word `0x0066ec80`) to locate the row list and
its string ids, then add the rows and confirm them on the player.
