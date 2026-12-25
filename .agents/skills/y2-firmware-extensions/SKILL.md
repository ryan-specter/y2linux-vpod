---
name: y2-firmware-extensions
description: Use when adding something to an iPod Classic firmware that needs the Linux side of Iridium: an extension (.rvx) for RepriseOS or Revision OS, a Rockbox plugin (.rock), or a new call between the two sides. Covers the split, the build, the Linux half, the shared downloader and updater, and the tests.
metadata:
  version: "2"
---

# Extensions and add-ons that talk to Linux

The exact contract (every call, its answer, what happens when one side is
missing) is `docs/IRIDIUM-REPRISE-BRIDGE.md`. Our packages, catalogs and updates
are in `docs/EXTENSIONS.md`. This page is the order of work.

## 1. Decide where it goes

| It needs | Write |
| --- | --- |
| Only the firmware (a menu, a sound setting) | an extension or plugin; no Linux |
| Wi-Fi, Bluetooth, a download, the clock, power | an extension or plugin that asks Linux with an existing call |
| Something Linux cannot do yet | that, plus a new verb in a Linux tool and one new call |
| Better running of every firmware | nothing here: fix the runner (`y2-iridium-lab`) |

- The firmware owns the screen, the wheel, the sound and its library. **Options go
  into the firmware's own menus**, drawn by its own code, not into Iridium's.
- Linux owns the network, Bluetooth, downloads and updates. The firmware's disk is
  written by Linux only while the firmware is stopped.
- Never patch the firmware's core or the runner for one extension.

## 2. RepriseOS

1. Copy the smallest working example, `firmware/rvx/power-off/`: one call, one
   menu row, a Makefile and a `manifest.toml`. Bigger ones are in
   `repriseOS-extensions/extensions/`.
2. Use the shared helpers in `repriseOS-extensions/extensions/shared/`: `radio.c`
   (calls), `job.c` (long work with progress), `working.c` (waiting page),
   `online.c` (asks for Wi-Fi), `keyboard.c` (text with the wheel).
3. `manifest.toml` needs `id`, `name`, `version`, `author`, `license`,
   `repository`, `api` and `[[module]]`. `api` is the lowest API you use, for
   example `"2.12"`; the SDK must be at least that.
4. Build. The SDK comes with the RepriseOS release you build for; 0.5.5 has API
   2.21. It needs Python 3.11 and an `arm-none-eabi` or `arm-elf-eabi` GCC:

```sh
tools/build-rvx --sdk /path/to/rvx-sdk [--cross arm-elf-eabi-] firmware/rvx/power-off
# writes firmware/rvx/power-off/build/<id>.rvx
```

   `api` errors mean that the SDK is older than the manifest asks for.

## 3. Revision OS

[Revision OS](https://github.com/aurelian-th/ipod-things) also loads `.rvx` files,
but its API is another one: 1.79 where RepriseOS 0.5.5 has 2.21. **One file does
not run on both.** Keep the logic in shared C files and build it once with each SDK:

```sh
git clone https://github.com/aurelian-th/ipod-things
cd ipod-things/source/firmware/core
python3 tools/build.py sdk --cross-prefix arm-elf-eabi- --out .build/sdk
```

Its extensions live in `/Revision/Extensions/<id>.rvx`, their data in
`/Revision/Data/Extensions/<id>/`. The calls to Linux are the same, because they
belong to the runner and not to a firmware. **State today:** this project ships no
Revision OS extension and has tested none. The first one is new ground; say so.

## 4. Rockbox

1. Plugins are in `firmware/rockbox-plugins/`. Draw with Rockbox's own lists,
   splashes and keyboard, so that the user's theme stays.
2. Calls go through `rb_radio.c`. A start of a job returns -1 when Linux is too old;
   use the direct call then.
3. Build and test:

```sh
cd firmware/rockbox-plugins
make clean && make test      # on your computer, with a pretend Rockbox
make rocks verify            # with an arm-none-eabi GCC (ARM_PREFIX)
```

Plugins are tied to one Rockbox version (ours: 4.0, target 71, API 273). For a fork
with another version, `iridium-rockbox-addons` makes a small plugin that opens
Iridium's own page instead. A build without a plugin loader has only the Quick Menu.

## 5. The Linux half

1. Put the verb into the tool that owns the subject: `firmware/poc/podium-radio-ctl`
   (Wi-Fi, Bluetooth, sound output, power), `iridium-youtube-ctl.c`,
   `iridium-install` (things to install). A new program goes to `firmware/poc/` and
   into the lists in `firmware/install-vpod.py`.
2. Answer in lines of tab-separated fields: `ok` first, or `error`, a tab and one
   plain sentence for the owner. Long work prints `@progress PERCENT TEXT` or
   `@download DONE TOTAL NAME`.
3. A new call is one more number in four places: the table in `radio_cmd()`,
   `firmware/runner/s5l8702.c`; `radio.h` or `job.h`; `rb_radio.h`; and the table in
   `docs/IRIDIUM-REPRISE-BRIDGE.md`. Never change or reuse a number.
4. Both sides must do well without the other. The extension says "Update Iridium on
   your Y2, then try again." when the call is unknown. The Linux tool never expects
   that an extension is there.

An extension can also bring its Linux files along: the `linux` archive in
`docs/EXTENSIONS.md`.

## 6. One downloader, one updater

There is one of each, on purpose. Use them for anything that is fetched, on every
side:

- `iridium-fetch OUT SIZE NAME URL [URL...]` downloads, with progress and mirrors.
- `iridium-install --stage KIND ID` fetches and checks the SHA-256; `--apply`
  installs while the firmware is stopped; `--update-all` is "Update Extensions".
- Our own packages are in `repriseOS-extensions/packages/`, made with
  `python3 tools/pack-own-extensions` (lists `OWN` and `LINUX_PAYLOADS`). Never edit
  the results by hand.

If your idea does not fit, extend these two tools and send that as the pull request.

## 7. Test

On a Mac or Linux with `curl`, `unzip` and `python3`:

```sh
sh firmware/poc/tests/test-own-extensions.sh
sh firmware/poc/tests/test-iridium-install.sh
sh firmware/poc/tests/test-extension-catalog.sh
sh firmware/poc/tests/test-get-more-menu.sh
```

Then on a Y2 (`y2-iridium-lab`): the row is in the firmware's own menu; it does what
its name says, sound included (record it); it says something useful without Wi-Fi;
Menu leaves it at any time; a second firmware still works.

## Done when

- Tests pass, and the extension was used on a player, or it says "not tested on a
  Y2".
- Its README says what it does, which calls it uses and what it does without Linux.
- Anything other firmwares can use went back as a pull request (`AGENTS.md` 2c).
