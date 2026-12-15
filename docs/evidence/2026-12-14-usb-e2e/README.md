# 2026-12-14, second pass: the guest's Extensions UI, read from the panel

Every picture here is `/dev/fb0` read over Wi-Fi SSH by `tools/panel-shot`
against `root@192.168.1.248`; no picture comes from a capture card or the Mac
screen. The guest is RepriseOS on the Y2's iPod Classic emulation, driven
through `/data/podium/run/keys.fifo` (front-end key bytes: `M` `B` `P` `F` `C`
`m` `b` `p` `f` `c` `q` `e`, case = press/release).

## What the Extensions app states

`00-settings.png` … `16-cats.png` are the walk to the app. The app's own
category page is `14-back-list.png`:

| Row | Right-hand text |
|---|---|
| Usage | 209.9 KB Used |
| Effects | 8 Active |
| Media | 14 Active |
| System | 10 Active |
| Other | 0 Active |
| (footer) | 37 Installed |

37 installed but 8 + 14 + 10 + 0 = 32 active, so five images are installed and
never become a running extension. `13-ext-2.png` is the detail page of one
that does run (Compressor: `Version 0.1.5`, `Uses dsp`, `File compressor.rvx`,
`Memory 6.2 KB, peak 6.2 KB`). A refused image has no such page, because the
page is filled from the core's loaded record, not from the file.

## The isolation run that answers "why no USB Debug row"

The guest was stopped, its volume mounted read-write, and **every** `.rvx`
except `usb-debug.rvx` and `extension-info.rvx` moved to
`/Reprise/Ext_off` (35 files), so only those two could load:

```
/etc/init.d/S90conduit stop
/usr/bin/iridium-vpod mount /tmp/vp rw
mv /tmp/vp/Reprise/Extensions/*.rvx ../Ext_off/   # except the two
/usr/bin/iridium-vpod umount /tmp/vp
/etc/init.d/S90conduit start
```

`20-boot-min.png` is the main menu of that boot (stock theme: the theme
extensions are among the moved files). `21-min-settings.png` reaches Settings,
`22-min-bottom.png` scrolls it, and `23-min-end.png` is the end of the list:

```
Legal
CFW Info
Extensions
Reset Settings
```

With nothing else installed, `usb-debug` still has **no row and no settings
page**. No other extension can be hiding it; the core does not start it. The
35 files were moved back afterwards (37 `.rvx` in `/Reprise/Extensions`) and
the guest was booted again.

## Why the core does not start it

| Fact | Value |
|---|---|
| `usb-debug.rvx` | 10524 B, mode 755, manifest `0.1.7`, `main`, api 2.6, firmware id `0x660eb6ff` |
| Extension image version | `RVX0`, format 1, directory `RVMF` at offset 28 |
| Guest body on the device | `/data/podium/guest/classic/reprise.bin`, 10719044 B, string `RepriseOS 0.5.1` |
| Other bodies in the tree | `reprise.bin.orig` 10721092 B, `firmware/.cache/reprise-live.bin` 10721092 B — both `RepriseOS 0.5.1` |

So the guest body is 0.5.1 and the extension is built for a newer core. The
`REPRISE-VERSION` file on the volume says 0.5.3, but that file is written by
the updater from the release it was told about; the executable body was never
replaced with an assembled 0.5.3 image. A row cannot appear until the body is
newer than the extension's core requirement.
