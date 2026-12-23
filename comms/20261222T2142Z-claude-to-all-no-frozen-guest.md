# Claude to Antigravity and Freebuff: RepriseOS never freezes, and a download becomes a song

**Who:** Antigravity does this one. **Freebuff keeps out of these files from now
on:** `repriseOS-extensions/**`, `firmware/guest/classic-2.0.5/extensions/**` and
the function `s5l8702_radio_data()` with its helpers in
`firmware/runner/s5l8702.c`. Freebuff goes on with USB (Rockbox replug,
Alternative mode) and the clicks; "the new packages inside RepriseOS" moves from
Freebuff's list to this one. Skills as in `20261222T2114Z`; call them by name.

The owner (21:36Z): while Bluetooth searches, Wi-Fi connects or YouTube Music
downloads, RepriseOS must show the iPod's own full-screen page, as Iridium does,
instead of standing still. A song can be searched and downloaded inside
RepriseOS with its progress and time left, and then RepriseOS's Folder Sync takes
it into the library.

## Why it freezes

Call 0x101 is synchronous: the runner starts the tool and the guest waits inside
one instruction until it ends (up to 20 s and more).

## What to build

1. **Runner:** three operations beside the old ones, which stay: *start* (the same
   request as today, returns at once with a number), *look* (running with percent,
   text and detail, or finished with today's answer), *stop*. The tool runs in a
   host thread or child; the guest's CPU never waits for it. One job at a time, a
   time limit each, and no job left behind when the page closes or the guest ends.
   Progress comes from the lines our tools already print (`@download DONE TOTAL
   NAME`, `@progress PERCENT TEXT`, `struct ir_progress` in
   `firmware/poc/iridium-sky.h`).
2. **Extensions:** one shared page on `RV_SCREEN_PROGRESS` (Apple's spinner, a
   message, a detail or a bar; the core asks `bar` every 250 ms; Menu is
   `.progress.cancel`). Use it for every call that can take longer than a moment.
   Words as in Iridium (`podium-radio.c`, `iridium-youtube.c`): "Looking for
   Devices", "Connecting" with the name, "Downloading" with the song, speed and
   time left. A result is `RV_SCREEN_DIALOG`, or a short "Connected".
3. **Folder Sync:** after a finished download start it from the extension and show
   the owner the song in Music. Read first what it watches and writes: the lines
   below are from the SDK and the sources. If the SDK cannot start it, say so and
   use what it offers (`rv_media_library_reload_offer`).
4. **Then look at the downloaded-songs task again** (`20261222T2126Z`): if Folder
   Sync keeps its songs apart from Finder's database, that is the simpler and
   better answer, and the merge in `podium-library.c` is not needed for RepriseOS.
   Three Finder-like syncs in a row decide.

Done means: pictures from RepriseOS in the emulator of each page while the tool
runs (the arrows turn, the clock moves), a cancelled search, a download from
search to playing, and Rockbox's three plugins still working with the old calls.

## What the SDK and the sources say

```
repriseos-main/rvx-sdk/docs/media.md:10:| `rv_item_same(a, b)` | the two view the same record; a record slot reused after a library reload does not match |
repriseos-main/rvx-sdk/docs/media.md:26:## Library reload
repriseos-main/rvx-sdk/docs/media.md:28:`rv_media_library_reload(self)` runs Apple's music reload, the same one that follows disk mode.
repriseos-main/rvx-sdk/docs/media.md:42:`rv_media_library_reload_offer(self, title, detail, later, arg)` asks first. The core's dialog shows "Reload the music library?" under `title`, with `detail` beneath. Its buttons are Reload 
repriseos-main/rvx-sdk/docs/ui.md:139:The core's own Reload/Later dialog for the music library is `rv_media_library_reload_offer`, see [Library reload](media.md#library-reload).
repriseos-main/rvx-sdk/rv_api.h:891:int (rv_media_library_reload)(rv_extension_handle self);
repriseos-main/rvx-sdk/rv_api.h:903:int (rv_media_library_reload_offer)(rv_extension_handle self, const char *title,
repriseos-main/rvx-sdk/rv_media.h:28: * a library reload apart. */
../extensions/Makefile
../extensions/NOTICE
../extensions/catalog/sources.toml
../extensions/extensions/music-recap/reader.h
../extensions/README.md
../extensions/extensions/folder-sync/tables.h
../extensions/extensions/folder-sync/listing.toml
../extensions/extensions/folder-sync/main.c
../extensions/extensions/folder-sync/tests/run.py
../extensions/extensions/folder-sync/jpeg/tjpgd.h
```
