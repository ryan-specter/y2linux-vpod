# Iridium / vPod ↔ RepriseOS bridge

This page is the developer contract for the two-way bridge between the Linux
host (Iridium and vPod) and a RepriseOS guest. It explains how extensions ask
the host for work, how the host updates what RepriseOS sees, and how the Wi-Fi,
Bluetooth and YouTube Music extensions were built against the stock RepriseOS
RVX SDK. No RepriseOS core patch or RepriseOS developer change is needed.

## 1. Who does what

- **RepriseOS / the guest** owns the screen, the wheel, audio rendering and the
  user's library. It has no network socket and must not write its own vPod
  volume while it is running.
- **Iridium / vPod on Linux** owns Wi-Fi, Bluetooth, downloads, OAuth, the
  extension and game catalogs, and mounting the vPod volume. It also owns the
  shared library used by both the guest's YouTube Music app and Iridium's
  YouTube Music screen.
- Both sides use the **same catalogs, tools and request files**, so an action
  can start on either side. A user must never be sent to the other side to
  finish it: the host does the work and restarts or refreshes the guest.

There are four channels. Use the smallest one that fits the job.

| Need | Channel | Direction |
| --- | --- | --- |
| Query or change radio/network/YouTube state | Data hypercall `0x101` | guest → host, synchronous reply |
| Open Iridium's own radio/Linux menu | Menu hypercall `0x100` | guest → host |
| Stop the guest, install a requested game, start it again | Install hypercall `0x102` | guest → host |
| Queue work that needs the volume or the next start | `request` / result files in the extension's data folder | both directions |
| Write extensions, games or catalogs into the volume | `iridium-vpod mount` while the guest is stopped | host → volume |

## 2. Hypercalls on the stock SDK

The guest trap word is ARM `UDF 0xe7f600f5` (`0xe7f600f5` in the code). It is
the word the runner already traps for semihosting. A function that issues it
must be in ARM state (`RV_ARM`); the rest of an extension is Thumb.

Registers on the trap:

- `r0` = operation (`0x100`, `0x101`, `0x102`)
- `r1` = argument (page, pointer or unused)
- `r0` on return = result

The host side is `env_semihost()` in `firmware/runner/cpu.c`, which calls
`s5l8702_radio_data()` in `firmware/runner/s5l8702.c` or sends a frame event to
`podium-emulator.c`.

### 2.1 Data hypercall `0x101`

`r1` points at a six-word parameter block in guest RAM:

| Offset | Field |
| --- | --- |
| `+0` | operation number |
| `+4` | request pointer (UTF-8, may be 0) |
| `+8` | request length |
| `+12` | reply buffer pointer |
| `+16` | reply buffer size |
| `+20` | ticket (reserved; the current host answers synchronously) |

The host reads the block, runs the matching tool with `argv` only (no shell),
writes a NUL-terminated reply into the guest buffer and returns `0` when the
reply was written (a negative code on failure). The reply length is not returned
in `r0`; read it from the buffer. It is synchronous today: a slow join or scan blocks
the extension only for that call, so call it when a screen opens or a row is
chosen, never from a draw function.

Replies are tab-separated text lines. One line is one record; a failed call
returns a line such as `error<TAB>Password needed`. **Passwords and passphrases
are written to stdin of `podium-radio-ctl`, never to `argv` or the process
list.**

Operations and their host tools (full reply shapes are in
`docs/GUEST-MENUS.md`):

| Ops | Tool | Purpose |
| --- | --- | --- |
| `1`–`18` | `podium-radio-ctl` | features, Bluetooth, Wi-Fi, audio routes, Wi-Fi password menu |
| `19`–`27` | `iridium-youtube-ctl` | account state, device-code auth, playlists, search, queued download |
| `28` | `podium-radio` menu | open Iridium's Wi-Fi page when a WPA key is needed |

Operation `26` (`YTM_DOWNLOAD`) is deliberately asynchronous on the host: it
validates the video id and queues the download, returning `ok<TAB>queued`
immediately. The host downloads, verifies and merges the track into the vPod
library after the guest releases the volume; the guest shows it after the next
start. The guest extension must not wait for the download to finish.

### 2.2 Menu hypercall `0x100`

`r0 = 0x100`, `r1` = page (`0` top, `1` Bluetooth, `2` Wi-Fi). The runner sends
`FRAMEOUT_EVENT_RADIO` to the front end, which starts `podium-radio` and sends
the keys to it while the guest keeps running underneath. Use this only when a
host-drawn screen is required; prefer `0x101` so the guest keeps its own UI.

### 2.3 Install hypercall `0x102`

`r0 = 0x102`, `r1 = 0`. The runner sends `FRAMEOUT_EVENT_GAME`. The front end
stops the guest, runs `iridium-games --process` with a progress page, then
starts the guest again. Request files must already be written before this call.
If the player is offline, the front end opens its Wi-Fi page first.

## 3. Shared volume and request files

The guest volume is a FAT32 filesystem mounted by the host with
`iridium-vpod mount <dir> rw`. **Only one writer at a time:** the host stops
the guest (or the guest is already stopped) before any write, then unmounts and
starts/restarts the guest. `iridium-games` and `iridium-reprise-extensions`
also touch `/data/podium/vpod-sync.stamp` so an old guest snapshot is not
reused after a volume change.

Important paths inside the volume:

| Path | Owner | Meaning |
| --- | --- | --- |
| `/Reprise/Extensions/*.rvx` | host / catalog | installed extensions |
| `/Reprise/Data/Extensions/<id>/` | extension + host | per-extension writable data |
| `/Reprise/Data/Extensions/<id>/request` | guest extension | one-line request for the host |
| `/Reprise/Data/Extensions/<id>/result.txt` | host | last result, shown by the extension |
| `/Reprise/Data/Extensions/game-installer/catalog.tsv` | host | games catalog written by `iridium-games` |
| `/Reprise/Data/Extensions/extension-manager/installed.txt` | host | installed extension/game list for Extras > Extensions |
| `/Reprise/Games/<id>/` | host | installed RepriseOS homebrew games |
| `/Reprise/Apps/` | host | installed RepriseOS apps/homebrew |
| `/iPod_Control/Games_RO/` | host | installed click-wheel games |

Request handling already implemented:

- `extension-manager.rvx` writes `install`, `games`, `remove <id>` or
  `remove-game <name>` to `extension-manager/request`. `iridium-reprise-extensions
  --requests` (run by the Iridium `RepriseOS Extensions` menu) or a guest
  hypercall can trigger it.
- `reprise-update.rvx` writes `latest` to `reprise-update/request`; the Iridium
  updater reads it.
- `game-installer.rvx` writes `clickwheel <id>` or `reprise <id>` to
  `game-installer/request`, then calls `0x102`. `iridium-games --process`
  installs it and writes `result.txt`.
- YouTube Music does not use a request file for normal playback: it uses the
  `0x101` operations and the host's shared YouTube Music controller.

Both sides stay equivalent because the host menu **Get Games** lists the same
catalogs and calls the same `iridium-games --install KIND ID` command that
`iridium-games --process` uses for a guest request. Likewise **RepriseOS
Extensions** in Iridium lists the RepriseOS catalog and can install, update or
remove an extension without opening the guest's Extensions page.

## 4. Downloads, progress and errors

Every host download goes through `/usr/bin/iridium-fetch`:

```
iridium-fetch OUT SIZE NAME URL [URL...]
```

It prints `@download DONE TOTAL NAME` about twice a second. The shared Iridium
progress screen (`ir_progress_line` in `firmware/poc/iridium-sky.h`) turns
those lines into a percentage bar, bytes done/total, live speed and an ETA.
Other tools print `@progress PERCENT TEXT` and final sentences. Errors are
written as plain text lines prefixed with `error: `; the UI shows the last
line in a result page and keeps the rest for the log. Failed downloads remove
their partial file and try the mirrors in order.

The guest extensions do not draw download progress: they queue work and show
the host's answer or error string (`radio_error_detail()`). This keeps one
progress UI for every download, whether it started in Iridium or in RepriseOS.

## 5. How Wi-Fi, Bluetooth and YouTube Music are built

All three are ordinary RepriseOS extensions built with the released RVX SDK
(no core changes), using the shared helpers in
`repriseOS-extensions/extensions/shared/`:

- `radio.c` / `radio.h` — the `0x101` block, trap wrapper, reply/line/field
  parsing and status strings. It has a host-test mode (`RADIO_HOST_TEST`) with
  a fake trap so the model is tested without an ARM toolchain.
- `keyboard.c` / `keyboard.h` — the click-wheel keyboard (pages, Space, Delete,
  Done, secret field). `wifi` uses it for the WPA passphrase; `youtube-music`
  uses it for search.
- `rv_api.h`, `rv_menus.h`, `rv_ui.h` — the stock SDK menus, screens,
  dialogs, lists and canvas drawing.

Pattern:

1. The extension registers normal RepriseOS menu rows with
   `RV_MENU_ENTRY(...)` and draws them with the SDK widgets.
2. On open or select it calls `radio_call(op, request, reply, sizeof reply)`
   and parses the tab-separated reply with `radio_field()` / `radio_line()`.
3. Slowly changing lists (Bluetooth devices, Wi-Fi networks, YouTube search
   results) are cached in the extension's own model and refreshed when the
   screen opens or the user asks; they are never fetched inside `draw`.
4. User actions (pair, connect, join, download) call an operation or open a
   host page through `radio_menu(page)`. Errors become dialog text, not blank
   lists.
5. Secrets never go through guest memory for host-only operations where a
   host screen can ask instead (`RADIO_OP_WIFI_MENU`); the keyboard path exists
   for extensions that collect a password themselves and sends it to the host
   control tool over stdin.

Where each lives:

| Extension | Source | Key operations |
| --- | --- | --- |
| Wi-Fi | `repriseOS-extensions/extensions/wifi/` | state/scan/join/power/saved/forget and Wi-Fi menu (`7`, `8`, `9`, `16`, `17`, `18`, `28`) |
| Bluetooth | `repriseOS-extensions/extensions/bluetooth/` | state/list/scan/pair/connect/disconnect/forget/power (`2`–`6`, `13`–`15`); `podium-radio-ctl` switches the audio route to a connected device and reverts to the device output on disconnect |
| YouTube Music | `repriseOS-extensions/extensions/youtube-music/` | account/auth/playlists/search/download (`19`–`27`), shared account and library with Iridium's YouTube Music screens |
| Extras (games, apps, extensions) | `firmware/rvx/extension-manager/` | operations 34–37, 33 and 40; lists, information, install/update/remove, update all installed extensions and Rockbox add-ons, restart; replaces the old request-file Extras and game installer |
| RepriseOS updater | `firmware/rvx/reprise-update/` | request file plus Settings > Update row |

To add a new Y2-specific extension:

1. Declare it with the stock RVX SDK; do not patch core menus or hooks.
2. Put any needed host operation behind an `op` in `0x101` (or behind a
   request file when it must survive a stop/start). Add it in both
   `firmware/runner/cpu.c` / `s5l8702.c` (and `classic.c` if used) and the
   matching control tool.
3. Keep replies tab-separated text; return `error<TAB>...` for failures and
   document every operation in `docs/GUEST-MENUS.md` or this file.
4. Validate IDs and paths on the host; never pass user text through a shell.
5. If the action needs the vPod volume, queue it and let the front end stop
   the guest, do the write, and restart it. Do not mount the volume from a
   running guest.
6. Test the model with a host-test fake trap (`RADIO_HOST_TEST`) and build the
   `.rvx` with `tools/build-rvx` or the extension Makefile.

## 6. RepriseOS USB Debug as an optional channel

RepriseOS ships **USB Debug** (`usb-debug.rvx`). It answers vendor control
requests on EP0 while the guest owns the USB port (with Disk Mode off), and
needs no RepriseOS fork. It can read the guest's screen as text, inject wheel
and button input, read/write guest RAM, list extensions, sample stacks/timings
and request an extension enable/disable. The protocol and host tools are in
`docs/REPRISE-USB-DEBUG.md`.

It is a diagnostic and automation channel, not the normal user-data path: the
network/storage bridge above stays on the data hypercall and shared volume so
it works with no USB cable attached. USB Debug is the fallback when a task
needs guest internals that no hypercall exposes, and a useful second path for
offline testing.

## 7. Existing references

- `docs/GUEST-MENUS.md` — wire table for operations 1–28 and Rockbox plugins.
- `docs/CLASSIC-REPRISE.md` — guest image, extension seeding and updates.
- `docs/REPRISE-USB-DEBUG.md` — USB Debug protocol.
- `firmware/runner/cpu.c` — `0x100`, `0x101`, `0x102` dispatch.
- `firmware/runner/s5l8702.c` — `s5l8702_radio_data()` and tool timeouts.
- `repriseOS-extensions/extensions/shared/` — shared guest helpers.
- `firmware/poc/podium-radio-ctl`, `iridium-youtube-ctl`, `iridium-games`,
  `iridium-reprise-extensions`, `iridium-extension-catalog` — host tools.

## 8. Jobs, Extras and the one installer

Operations 29 to 40 turn the data call into non-blocking work and one install
path. The full wire table is in `comms/20261222T2256Z-claude-to-freebuff-job-calls-and-files.md`;
the parts an extension author uses are:

- **29 start** `OP<tab>REQUEST` starts one of the earlier operations (1–28) or
  an install as a job and returns `ok<tab>JOB`. One job runs at a time.
- **30 look** `JOB` returns `run<tab>PERCENT<tab>DONE<tab>TOTAL<tab>SPEED<tab>LEFT<tab>TEXT`
  while it runs, then the tool's own `ok…` or `error<tab>sentence` lines when
  it ends. The host turns `@download DONE TOTAL NAME` and `@progress PERCENT
  TEXT` lines printed by the tool into the numbers, speed and time left that
  the iPod's progress page shows.
- **31 stop** cancels the job and removes its files.
- **32 read** returns bytes of the file a job made (used by YouTube Music to
  write a downloaded song to the volume itself).
- **33 restart** asks Iridium to stop RepriseOS, apply all staged changes to
  the vPod volume, and start RepriseOS again.
- **34 list**, **35 info**, **36 install** (only through start), **37 remove**
  map directly onto `/usr/bin/iridium-install`:

      iridium-install --list KIND       kind id name version bytes state
      iridium-install --info KIND ID    key value lines (name, version, author,
                                        description, size, needs, icon, state)
      iridium-install --stage KIND ID   download, verify and stage on /data
      iridium-install --unstage KIND ID
      iridium-install --apply           guest stopped: install the staged items
                                        and removals, one line per item
      iridium-install --remove KIND ID  stage a removal
      iridium-install --update-all      stage updates for installed extensions
                                        and all our Rockbox add-ons
      iridium-install --restore-linux   restore Linux extension payloads after
                                        a rootfs update (called by S90conduit)

`KIND` is `clickwheel`, `game`, `app`, `extension` or `rockbox`; `state` is
`installed`, `update`, `staged` or `-`. While RepriseOS runs, `--list` and
`--info` never mount the vPod volume: they read the catalog and the last
installed-state file under `/run/iridium-install`. Only `--apply` mounts it
read-write, and it refuses while the guest is running.

**40 update** (`OP<tab>` with no request) maps to `iridium-install --update-all`.
The extension manager's fifth category row, **Update Extensions**, starts it as
a job. The runner table in `firmware/runner/s5l8702.c` maps op 40 to
`--update-all`; when the job finishes the extension page restarts the guest,
which applies the staged changes through the op 33/102 path. Iridium Get More
and Quick Menu Get More expose the same operation from Linux and run
`--update-all` followed by `--apply`.

Official RepriseOS extensions and homebrew apps and games come from the same
catalogs the RepriseOS Installer desktop application reads. Our own packages
come from `repriseOS-extensions/packages/catalog-v1.json` in
`ryan-specter/y2linux-vpod` (with the `y1-community/y2linux-vpod` mirror and
the image copy at `/data/podium/own-extensions/` as fallbacks) and are merged
over the official catalog, so our ids win. An own extension release can also
carry a `linux` tar.gz of rootfs files. Those files stage with the extension,
copy into the rootfs on apply with backups under
`/data/iridium/extensions/<id>/backup/`, restore after a rootfs update through
`S90conduit`, and restore the old files on removal. Rockbox add-ons are copied
into every `.rockbox` and `.rockbox-*` profile on the vPod drive and the
internal disk copy. The full schema and developer workflow are in
[EXTENSIONS.md](EXTENSIONS.md).

The **Extras** extension (`firmware/rvx/extension-manager`, id
`extension-manager`, shown as Extras under Extras after Games) is the guest
side of this path. It lists click-wheel games, RepriseOS games, apps and
extensions, adds **Update Extensions** as the fifth category row, shows an
information page with icon, name, version, author, text, size and needs,
starts an install or update on the host progress page, asks to confirm a
removal, and calls restart. It uses `shared/job.c` and
`shared/working.c`; nothing in it sends the owner to Iridium. The old
`game-installer` and request-file Extras are replaced by it. The old
`iridium-games` and `iridium-reprise-extensions` scripts stay only as
compatibility callers while other menus move to `iridium-install`; new work
must call the one installer.

Wi-Fi and Bluetooth use the same job page for a scan, join, connect,
disconnect and forget: the extension starts operation 8, 9, 3 or 5 with 29,
polls 30 on the Progress page (Menu cancels with 31), parses the finished
reply with its existing state model, and shows a result dialog on failure.
The synchronous forms in `wifi_state.c` and `bt_state.c` stay for host tests
and fast status refreshes. The native Rockbox Bluetooth and Wi-Fi plugins use
the same job calls for scan and connect/join, drawing `splash_progress` with
the host's `@progress` percent and text while the guest stays responsive;
`podium-radio-ctl` prints those progress lines for scan and join/connect.

To add a new installable kind, add it to `iridium-install`'s `row_for`,
`rows_for`, `stage_one` and `do_apply`, add its host KIND to the operation
table in `firmware/runner/s5l8702.c`, and add a category row to the Extras
extension. The vPod volume is still written only by the host; a running guest
never mounts it. Folder Sync is in the default extension set for every
RepriseOS package, so a YouTube Music download written to `/Music/YTMusic` is
added to the iPod library without leaving RepriseOS.
