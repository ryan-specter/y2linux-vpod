# Third-party material

Code and files in this repository that come from other people's work, who
wrote them and the licence each one carries. A file derived from another
project also carries its own copyright header; that header is a licence notice
and stays with the file.

| File | Authors and origin | Licence |
|---|---|---|
| `firmware/runner/` — `armemu.c/.h`, `cpu.c`, `dev.h`, `dev_backlight.c`, `dev_bcm.c`, `dev_dma.c`, `dev_gpio.c`, `dev_i2c.c`, `dev_i2s.c`, `dev_ide.c`, `dev_soc.c`, `frameout.c/.h`, `hostprof.c/.h`, `identify_data.h`, `interp.c/.h`, `jit.c/.h`, `machine.c/.h`, `main.c`, `prio.h`, `privtrap.c/.h`, `pv.c/.h`, `runner.h`, `timeconv.h`, `vcpu.c/.h`, `vdisk.c/.h` (35 files) | Derived from the native runner (`native-runner/src`) of retailos-y1, Copyright (c) spirk0, https://github.com/spirk0/retailos-y1. Imported 2026-12-01 and modified since; the changes and their dates are in this repository's history. | GPL-2.0 (`licenses/GPL-2.0.txt`). The runner program built from these files (`runner-y2`) is distributed under GPL-2.0 as a whole. |
| `firmware/runner/dev_bcm.c` (VideoCore mailbox offsets and gencmd name table) | The same table appears in the iPod Video VideoCore model of qemu-ipod-classic (`hw/arm/ipod_video/ipod_video_vc.c`). | GPL-2.0 |
| `firmware/runner/raw_gadget.h` | Linux kernel UAPI header, the Linux kernel authors | GPL-2.0 WITH Linux-syscall-note |
| `firmware/runner/minimp3.h` | minimp3, unmodified (`licenses/minimp3.LICENSE`, file sha256 `5fb296a790734772b65a5514438cc06d14f24e539c13475ff2a7f737681c82c0`) | CC0 1.0 |
| `firmware/runner/faad/*.o` | FAAD2 AAC decoder objects, built for ARM EABI5 hard-float by nugget-y1 (Copyright (c) 2026 norocoral, MIT build wrapper); vendored from `nugget-y1-main/video/faad_objs` on 2026-12-12. FAAD2 is Copyright (C) 2003-2005 M. Bakker and contributors, https://github.com/knik0/faad2. | GPL-2.0 (`licenses/GPL-2.0.txt`) |
| `firmware/poc/stb_image.h` | stb_image v2.34, Copyright (c) 2017 Sean Barrett, unmodified (`licenses/stb_image.LICENSE`) | MIT or public domain, at the user's choice |
| `firmware/poc/podium-ui-font.h`, `assets/fonts/source-sans-3-*.woff2` | Source Sans 3, Adobe; tables rendered by `make-ui-font.py` | SIL Open Font License 1.1 |
| `firmware/poc/podium-font.h` | Bitmaps rendered from an OFL monospace font; notice in the file | SIL Open Font License 1.1 |
| `repriseOS-extensions/` | RepriseOS extensions, Copyright (C) lgreitis and RepriseOS contributors. `repriseOS-extensions/NOTICE` credits each extension's authors (lgreitis, Alex Ball, brilliant-alien, RaduTek, kayboll) and the Rockbox DSP authors whose files it ports (Thom Johansen, Bertrik Sikken, Michael Sevakis, Jeffrey Goode, Chiwen Chang). The extension and theme sources are also distributed in RevisionOS, Copyright (C) 0xAu and contributors, which credits RevolaOS for the extension loader, theme compiler and first-party extensions. Extensions added here (Bluetooth and Wi-Fi) are this project's own and share the folder's licence. | GPL-3.0-only (`repriseOS-extensions/COPYING`); files ported from Rockbox stay GPL-2.0-or-later |
| `firmware/guest/classic-2.0.5/reprise.bin`, `firmware/guest/classic-2.0.5/extensions/*.rvx` (except `bluetooth.rvx` and `reprise-update.rvx`, built here) | RepriseOS v0.5.3, Copyright (C) lgreitis and RepriseOS contributors; the body is Apple's 2.0.5 OS with RepriseOS's patches, so its Apple parts stay Apple's | GPL-3.0-only for the RepriseOS parts; source in the RepriseOS repository |
| `firmware/guest/classic-2.0.5/osos.bin` | iPod classic OS 2.0.5, Copyright Apple Inc. | Apple's |
| `games/reprise/*.zip` | RepriseOS homebrew releases; each package carries its own licence files (Doom includes the Freedoom campaigns) | As stated in each package |
| `games/clickwheel/` | iPod click wheel game executables, Copyright Apple Inc. and each game's original developer and publisher | Theirs. No licence to redistribute them is recorded here. |
| `.agents/skills/ponytail*` and their mirrors | ponytail, Copyright (c) 2026 DietrichGebert (`licenses/ponytail-MIT.txt`) | MIT |

The release package (`rom_y2.zip`) additionally contains, unmodified except
for unpacking:

- the iPod Video firmware (from an Apple .ipsw), copyright Apple Inc.;
- the iPod classic 2.0.5 OS and RepriseOS (see the rows above);
- Rockbox builds for the iPod Video and the iPod classic, copyright the
  Rockbox contributors, GPL-2.0-or-later;
- Wi-Fi, Bluetooth, FM and modem firmware for the MT6582 from the stock
  Innioasis Y2 system image, copyright MediaTek Inc. and Innioasis;
- the Y2Linux release it extends, including its Linux kernel (copyright Linus
  Torvalds and the kernel authors, GPL-2.0), under that release's licences.

These files are installed on the player in `/usr/share/podium/licenses/`, and
Settings > About this player points there.
