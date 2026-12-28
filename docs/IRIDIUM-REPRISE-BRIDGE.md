# The contract between a firmware and Linux

An extension for RepriseOS or Revision OS, or a Rockbox plugin, can ask the Linux side
of the Y2 for things an iPod never had: Wi-Fi, Bluetooth, downloads, power off. This is
the one place where those calls are written down. It was read from the code on
2026-12-25; section 9 names the files. Where this page and the code differ, the code is
right and this page needs a fix.

The calls belong to the runner, not to a firmware. Every firmware uses the same ones.

## 1. Who does what

- **The firmware** owns the screen, the wheel, the sound and its library. Your options
  are in its own menus, drawn by its own code.
- **Linux** owns Wi-Fi, Bluetooth, downloads and updates. It writes the firmware's disk
  only while the firmware is stopped.
- One Linux tool answers a question for everybody: the extension, the plugin and
  Iridium's own menus run the same program.

## 2. The three calls

All calls use one trap word, the ARM instruction `0xe7f600f5`. Issue it in ARM state
(in the RVX SDK: a function marked `RV_ARM`), with the call in `r0` and its argument in
`r1`. The result comes back in `r0`.

| Call | Argument | What happens |
| --- | --- | --- |
| `0x100` page | `0` Quick Menu, `1` Bluetooth, `2` Wi-Fi, `3` Wi-Fi set-up, `4` Audio Output, `5` YouTube Music | Iridium's own page opens over the firmware, which runs on beneath it. Returns 0 at once. |
| `0x101` data | address of the block in section 3 | Linux answers with text. iPod Classic machine only; the Video machine returns -1. |
| `0x102` install | 0 | The firmware is stopped, everything staged is installed, the library is updated, the firmware starts again. Without internet, the Wi-Fi page comes first. |

`0x100` and `0x102` do nothing while Hold is on. Prefer `0x101`: the user then stays in
the firmware's own look.

## 3. The data call

`r1` points at six 32-bit words:

| Offset | Meaning |
| --- | --- |
| 0 | operation, from section 4 |
| 4 | address of the request text, or 0 |
| 8 | its length (the runner reads up to the closing zero byte, 1023 bytes at most) |
| 12 | address of the reply buffer |
| 16 | size of the reply buffer |
| 20 | reserved |

| Returned | Meaning |
| --- | --- |
| 0 | answered; the text is in the buffer, always with a closing zero byte |
| -1 | the Linux program could not be started, or this machine has no data call |
| -2 | unknown operation, a missing buffer, the program failed, or the operation exists only as a job |
| -3 | the time limit passed |

- The text can be there on -2 as well: read it for the `error` line before you invent a
  sentence of your own.
- Request and answer are lines of fields, separated by tabs. A reply that does not fit
  is cut after its last whole line. The answer is at most 8 KB.
- **The firmware stands still until the call returns.** Call it when a page opens or a
  row is chosen, never while drawing. For anything that can take longer than a blink,
  use a job (section 5).
- Fields become separate arguments of the program, no shell sees them. A Wi-Fi password
  goes in through standard input and never appears in the list of processes.

## 4. The operations

"Limit" is how long the firmware can be held. As a job, a program may be silent for
twice that time.

| Op | Request | Answer | Limit |
| --- | --- | --- | --- |
| 1 features | | `remote`, `wireless`, `youtube`, each with `yes` or `no` | 3 s |
| 2 Bluetooth state | | `power` `on` or `off` | 3 s |
| 3 Bluetooth scan | seconds (default 8) | `ok`; then ask 13 | 10 s |
| 4 | | nothing answers it today; 5 pairs by itself | |
| 5 connect | address | `ok` or `error`; pairs first, then moves the sound there | 35 s |
| 6 forget | address | `ok` or `error` | 3 s |
| 7 Wi-Fi state | | state (`COMPLETED` when joined), name, address | 3 s |
| 8 Wi-Fi scan | | per network: BSSID, signal, `1` if it needs a password, name; strongest first | 10 s |
| 9 join | name, password | `ok` or `error` | 25 s |
| 10 sound outputs | | per output: id, name, `1` if in use | 3 s |
| 11 choose output | id | `ok` or `error` | 3 s |
| 12 | | an empty text; kept so that the number stays taken | |
| 13 Bluetooth list | | per device: address, flags (`P` paired, `C` connected, `T` trusted, `-` none), `audio` or `other`, name | 3 s |
| 14 disconnect | address | `ok` or `error` | 3 s |
| 15, 16 Bluetooth, Wi-Fi power | `on` or `off` | `ok` or `error` | 3 s, 10 s |
| 17 known networks | | per network: number, name, flags | 3 s |
| 18 forget network | number | `ok` or `error` | 3 s |
| 19 YouTube account | | `signed_in`, `0` or `1`, name, handle | 3 s |
| 20 sign in | | `code`, the code, the address, seconds between tries, seconds it is valid | 20 s |
| 21 signed in yet? | | `pending`, `slow_down`, `ok` with name and handle, or `error` | 20 s |
| 22 sign out | | `ok` | 3 s |
| 23 liked songs | | per song: id, seconds, title, artist, album, picture | 20 s |
| 24 playlists | | per list: id, number of songs, title | 20 s |
| 25 one playlist | id, optional `brief` | songs, as 23; `brief` leaves the picture out | 20 s |
| 26 download a song | id, title, artist | called directly: `ok` `queued`, the work goes on; as a job: a file (section 5) | 30 s |
| 27 search | words, optional `brief` | songs, as 23 | 20 s |
| 28 | | opens Iridium's Wi-Fi page (its password screen joins) | |
| 29 to 33 | | jobs, section 5 | |
| 34 list | kind | per item: kind, id, name, version, bytes, state | 10 s |
| 35 details | kind, id | lines of name and value | 10 s |
| 36 fetch | kind, id | only as a job | 300 s |
| 37 remove | kind, id | takes effect with 33 | 10 s |
| 38 get online | | only as a job: Wi-Fi on, waits for a known network | 15 s |
| 39 power off | | `ok`; stops the firmware, unmounts, switches the Y2 off | 5 s |
| 40 update all | | extensions and our Rockbox plugins; use it as a job | 300 s |
| 49 USB cable state | | `ask` `0` or `1`, `pref` `linux` or `guest`, `answer` `sync`, `charge` or empty, `phase` `idle`, `connected`, `syncing` or `ejecting`, `progress` `0` to `100`, `battery` `0` to `100` or `-1` | 3 s |
| 50 USB cable answer | `shown`, `charge` or `sync` | `ok` or `error`; marks the guest's prompt on screen, or writes its answer for the USB daemon | 3 s |

Operations 49 and 50 are the USB cable prompt (`usb-sync-charge` extension and
the Rockbox USB Connect plugin). In Alternative USB mode `podium-usbd` writes
`/run/podium/usb-cable-ask`; the guest reads it with 49, marks its dialog on
screen with 50 `shown` (the host falls back to disk mode if no prompt appears
within five seconds), and answers with 50 `charge` or `sync`.

Operation 49's `phase` and `progress` come from `/run/podium/usb-guest-phase`
and `/run/podium/usb-guest-progress`, which `podium-usbd` writes while Linux
lends the card to a computer (the RepriseOS `usb-sync-charge` extension draws
the stock Connected, Synchronizing and OK to Disconnect pages from them).
`battery` is the host gauge's percent from `/run/y2/power.json` (`-1` when
unknown), used for the OK to Disconnect bottom bar.

Kinds: `clickwheel`, `game`, `app`, `extension`, `rockbox`. States: `installed`,
`update`, `staged`, `-`. The next free number is 51. (Operations 46 to 48 are the FM
radio broker, in use by the FM work.)

## 5. Jobs: long work while the firmware runs on

| Op | Request | Answer |
| --- | --- | --- |
| 29 start | the operation, then its request | `ok` and the job's number, or `error` and a sentence |
| 30 look | job | while it runs: `run`, percent, bytes done, bytes in all, bytes a second, seconds left, text (`-1` means not known). After that, the program's own lines |
| 31 stop | job | `ok`; also removes what the job made |
| 32 read | job, offset | bytes of the file the job made; here the call returns their number, 0 at the end |
| 33 finish | | `ok`; the same as call `0x102` |

A few times a second is often enough to look. Four jobs can exist at once; stop each one
when you have its answer. A job ends by itself when its program says nothing for twice
the limit. A job that made a file ends with `ok`, its name and its size. A failed one
always has a line `error`, a tab and a sentence for the owner; a third field `offline`
means there is no internet.

The bar comes from lines the Linux program prints: `@progress PERCENT TEXT` and
`@download DONE TOTAL NAME`.

## 6. Files

Linux mounts the firmware's disk with `iridium-vpod mount DIR rw`, and only while the
firmware is stopped. Never try to write it from both sides.

- `/Reprise/Extensions/*.rvx` are the installed extensions,
  `/Reprise/Data/Extensions/<id>/` is what an extension may write itself. Revision OS
  has the same under `/Revision/`.
- Fetched items wait in `/data/iridium/staged/`, outside the firmware's disk, until 33
  or `0x102`.
- An older way still in use: `reprise-update` leaves a file `request` in its data
  folder, and the updater reads it at the next stop. Use a call for new work.

## 7. When the other side is missing

- **Linux is older than your extension.** An unknown operation returns -2 and changes
  nothing. The shared `job_start()` then says "Update Iridium on your Y2, then try
  again."; the Rockbox helper `rb_radio_job_start()` returns -1, and the plugin uses the
  direct call.
- **A feature is not in this package.** Ask operation 1 first and leave out the rows
  that say `no`.
- **No internet.** `online.c` starts operation 38 and offers the Wi-Fi page. The rest of
  your extension goes on working.
- **No Y2 at all.** On a real iPod the trap word is an undefined instruction: the
  firmware stops with an error. Nothing can test for it safely. So an extension that
  makes these calls is for the Y2 only. Say so in its description, and do not call
  anything at load time: call when the user opens your page.
- **Linux with an old extension, or none.** The Linux tools never expect an extension.
  Numbers and answers do not change; new fields are added at the end of a line.

## 8. Adding a call

1. Write the verb in the Linux tool that owns the subject and try it in a shell on the
   player. `ok` or data on success; `error`, a tab and one plain sentence on failure.
2. Take the next number. Add it to the table in `radio_cmd()`
   (`firmware/runner/s5l8702.c`), with the shortest limit that works.
3. Add it to `radio.h` or `job.h`
   (`repriseOS-extensions/extensions/shared/`) and to
   `firmware/rockbox-plugins/rb_radio.h`.
4. Add it to section 4 here.
5. Test without a player: build your model with `RADIO_HOST_TEST` and a pretend trap, as
   `test_job.c` does, once with an answer, once with `error`, once with -2.
6. Test on a player with two firmwares.

Never change the meaning of a number, and never use one again. If it needs the disk, it
stages and lets 33 finish the work. Check ids and paths on the Linux side.

## 9. Where it is in the code

| Part | File |
| --- | --- |
| The trap and the three calls | `env_semihost()`, `firmware/runner/cpu.c` |
| The data call and its table | `s5l8702_radio_data()`, `radio_cmd()`, `radio_job()`, `firmware/runner/s5l8702.c` |
| Jobs | `firmware/runner/jobs.c`, `jobs.h` |
| Pages and install | `hal_event()`, `firmware/poc/podium-emulator.c` |
| Wi-Fi, Bluetooth, sound, power | `firmware/poc/podium-radio-ctl` |
| YouTube Music | `firmware/poc/iridium-youtube-ctl.c` |
| Lists, installs, updates | `firmware/poc/iridium-install`; every download goes through `iridium-fetch` |
| RVX side | `repriseOS-extensions/extensions/shared/`: `radio`, `job`, `working`, `online`, `keyboard` |
| Rockbox side | `firmware/rockbox-plugins/rb_radio.c`, `rb_radio.h` |

The smallest complete example is `firmware/rvx/power-off/`: one row, one call. Bigger
ones are `wifi`, `bluetooth` and `youtube-music` in `repriseOS-extensions/extensions/`
and `firmware/rvx/extension-manager/`. How packages, catalogs and updates work is in
[EXTENSIONS.md](EXTENSIONS.md); RepriseOS's own USB debugging channel is in
[REPRISE-USB-DEBUG.md](REPRISE-USB-DEBUG.md).
