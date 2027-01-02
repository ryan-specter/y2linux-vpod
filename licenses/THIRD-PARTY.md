# Third-party material

Code and files in this repository that come from other people's work, who
wrote them and the licence each one carries. A file derived from another
project also carries its own copyright header; that header is a licence notice
and stays with the file.

| File | Authors and origin | Licence |
|---|---|---|
| `firmware/runner/` — `armemu.c/.h`, `cpu.c`, `dev.h`, `dev_backlight.c`, `dev_bcm.c`, `dev_dma.c`, `dev_gpio.c`, `dev_i2c.c`, `dev_i2s.c`, `dev_ide.c`, `dev_soc.c`, `frameout.c/.h`, `hostprof.c/.h`, `identify_data.h`, `interp.c/.h`, `jit.c/.h`, `machine.c/.h`, `main.c`, `prio.h`, `privtrap.c/.h`, `pv.c/.h`, `runner.h`, `timeconv.h`, `vcpu.c/.h`, `vdisk.c/.h` (35 files) | Derived from the native runner (`native-runner/src`) of retailos-y1, Copyright (c) spirk0, https://github.com/spirk0/retailos-y1. Imported 2026-12-01 and modified since; the changes and their dates are in this repository's history. | GPL-2.0 (`licenses/GPL-2.0.txt`). The runner program built from these files (`runner-y2`) is distributed under GPL-2.0 as a whole. |
| `firmware/runner/dev_bcm.c` (VideoCore mailbox offsets and gencmd name table) | The same table appears in the iPod Video VideoCore model of qemu-ipod-classic (`hw/arm/ipod_video/ipod_video_vc.c`). | GPL-2.0 |
| Hardware & runtime research (no source files copied into `firmware/runner/` except as listed above) | vPod builds on the research and findings of **qemu-ipod-classic** (David Montero Crespo, https://github.com/davidmonterocrespo24/qemu-ipod-classic, GPL-2.0), **retailos-y1** (spirk0, https://github.com/spirk0/retailos-y1, GPL-2.0), **fliwheel** (xXJSONDeruloXx, https://github.com/xXJSONDeruloXx/fliwheel, GPL-3.0 — click-wheel game runtime research), and **clicky** (daniel5151, https://github.com/daniel5151/clicky — PP502x iPod emulator research; no licence file declared in repo root), **Chikuma** (manz, https://chikuma.ringum.net — clean-room documentation of iPod classic hardware and firmware, with x17 and sosumi), and **Hemant Kumar** (https://terminalbytes.com/reverse-engineering-ipod-classic-mikey-chip — reverse engineering of the Mikey headphone remote and microphone chip at I2C 0x72 and the Rockbox `mikey-6g.c` driver). | Reference/research only; derived runner files carry their own licences above. |
| `firmware/runner/raw_gadget.h` | Linux kernel UAPI header, the Linux kernel authors | GPL-2.0 WITH Linux-syscall-note |
| `firmware/runner/minimp3.h` | minimp3, unmodified (`licenses/minimp3.LICENSE`, file sha256 `5fb296a790734772b65a5514438cc06d14f24e539c13475ff2a7f737681c82c0`) | CC0 1.0 |
| `firmware/runner/alac.c`, `alac.h`, `ALACAudioTypes.h`, `ALACBitUtilities.h`, `aglib.h`, `dplib.h`, `matrixlib.h` | Apple's ALAC (Apple Lossless) reference decoder, Copyright (c) 2011 Apple Inc. The packet decoder is derived from the reference decoder's `ALACDecoder`; its bit reader, adaptive Golomb, predictor and matrix unmix routines are included in `alac.c` under their original names. Modified for the runner (16-bit PCM output, no CoreAudio types). | Apache-2.0 (`licenses/ALAC-APACHE-2.0.txt`); the file keeps Apple's Apache licence header |
| `firmware/runner/faad/*.o` | FAAD2 AAC decoder objects, built for ARM EABI5 hard-float by nugget-y1 (Copyright (c) 2026 norocoral, MIT build wrapper); vendored from `nugget-y1-main/video/faad_objs` on 2026-12-12. FAAD2 is Copyright (C) 2003-2005 M. Bakker and contributors, https://github.com/knik0/faad2. | GPL-2.0 (`licenses/GPL-2.0.txt`) |
| `firmware/poc/stb_image.h` | stb_image v2.34, Copyright (c) 2017 Sean Barrett, unmodified (`licenses/stb_image.LICENSE`) | MIT or public domain, at the user's choice |
| `firmware/poc/podium-ui-font.h`, `assets/fonts/source-sans-3-*.woff2` | Source Sans 3, Adobe; tables rendered by `make-ui-font.py` | SIL Open Font License 1.1 |
| `firmware/poc/podium-font.h` | Bitmaps rendered from an OFL monospace font; notice in the file | SIL Open Font License 1.1 |
| `repriseOS-extensions/` | RepriseOS extensions, Copyright (C) lgreitis and RepriseOS contributors. `repriseOS-extensions/NOTICE` credits each extension's authors (lgreitis, Alex Ball, brilliant-alien, RaduTek, kayboll) and the Rockbox DSP authors whose files it ports (Thom Johansen, Bertrik Sikken, Michael Sevakis, Jeffrey Goode, Chiwen Chang). The extension and theme sources are also distributed in RevisionOS, Copyright (C) 0xAu and contributors, which credits RevolaOS for the extension loader, theme compiler and first-party extensions. Extensions added here (Bluetooth and Wi-Fi) are this project's own and share the folder's licence. | GPL-3.0-only (`repriseOS-extensions/COPYING`); files ported from Rockbox stay GPL-2.0-or-later |
| `www/assets/y2.webp`, `www/assets/y2-611.webp` (the four symbols on the click wheel) and the round OK sign of our menus and extensions | Solar, the y1-community and its contributors; `github.com/y1-community/solar`, commit `f46ff96`, `app/src/main/assets/y1/btn_*.png`, scaled and recoloured (`licenses/solar.LICENSE`) | Apache-2.0 |
| `www/assets/y2.webp`, `www/assets/y2-611.webp` (the silver player itself) | Product picture of the Y2, Copyright Innioasis; cut out, its screen emptied and its wheel symbols replaced (`tools/site/y2.py`). Shown to identify the player; not covered by this project's licence | Innioasis' |
| `firmware/guest/classic-2.0.5/reprise.bin`, `firmware/guest/classic-2.0.5/extensions/*.rvx` (except `bluetooth.rvx` and `reprise-update.rvx`, built here) | RepriseOS v0.5.3, Copyright (C) lgreitis and RepriseOS contributors; the body is Apple's 2.0.5 OS with RepriseOS's patches, so its Apple parts stay Apple's | GPL-3.0-only for the RepriseOS parts; source in the RepriseOS repository |
| `firmware/guest/classic-2.0.5/osos.bin` | iPod classic OS 2.0.5, Copyright Apple Inc. | Apple's |
| `games/reprise/*.zip` | RepriseOS homebrew releases; each package carries its own licence files (Doom includes the Freedoom campaigns) | As stated in each package |
| `games/clickwheel/` | iPod click wheel game executables, Copyright Apple Inc. and each game's original developer and publisher | Theirs. No licence to redistribute them is recorded here. |
| `.agents/skills/ponytail/`, `.agents/skills/ponytail-audit/`, `.agents/skills/ponytail-debt/`, `.agents/skills/ponytail-gain/`, `.agents/skills/ponytail-help/`, `.agents/skills/ponytail-review/` | ponytail skill set, Copyright (c) 2026 DietrichGebert; `github.com/DietrichGebert/ponytail` @ `ca88b4f377fd94f780ac9035808dc4dc54e7a9cf` (installed before the `ponytail-task-to-pr` release); `LICENSE` copied from `licenses/ponytail-MIT.txt` into each folder | MIT |
| `.agents/skills/embedded-systems/` | Embedded Systems skill, Copyright (c) 2025 Jeffallan; `github.com/Jeffallan/claude-skills`, path `plugin/skills/embedded-systems`, commit `06f89ecb6b66044e720cc2d8c082546ee1c1e038`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/impeccable/` | Impeccable, Copyright (c) Paul Bakaus and contributors; `github.com/pbakaus/impeccable`, path `.agents/skills/impeccable`, tag `skill-v4.13.8`, commit `246123e2cff965b81ae1faafcacd793fb3fea470`; `LICENSE` and `NOTICE.md` copied into the folder; two comment lines in `scripts/engine-checksums.txt` reworded because the upstream release scripts are outside the skill folder | Apache-2.0 (`LICENSE` in the folder) |
| `.agents/skills/reverse-engineer-anything/` | REA (Reverse Engineer Anything) skill, version 63, Copyright (c) 2026 morluto; `github.com/morluto/rea`, path `.agents/skills/reverse-engineer-anything`; installed from an earlier upstream version (the repository's current tree is version 64); `LICENSE` copied into the folder | MIT |
| `.agents/skills/hallmark/` | Hallmark, Copyright (c) 2026 Hallmark contributors; `github.com/nutlope/hallmark`, path `skills/hallmark`, commit `04977e15f3dfd6ee4b74c887dac3eb52665d6c92`; upstream `scripts/*.test.mjs` and `scripts/fixtures/` dropped; `LICENSE` in the folder | MIT |
| `.agents/skills/ui-ux-pro-max/` | UI UX Pro Max, Copyright (c) 2024 Next Level Builder; `github.com/nextlevelbuilder/ui-ux-pro-max-skill`, path `.claude/skills/ui-ux-pro-max`, commit `9488abeb7a5cb1c24b645e9bb1bc7a6c5cc59ac1`; upstream `scripts/tests/` dropped; `LICENSE` copied into the folder | MIT |
| `.agents/skills/make-interfaces-feel-better/` | Make Interfaces Feel Better, Copyright (c) 2026 Jakub Krehel; `github.com/jakubkrehel/make-interfaces-feel-better`, path `skills/make-interfaces-feel-better`, commit `10f53d8368fdb7c28c3116ce33dc337d29a3e034`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/apple-design/` | Apple Design skill, Copyright (c) 2026 Emil Kowalski; `github.com/emilkowalski/skills`, path `skills/apple-design`, commit `2f93ed7588b98677c9c7906ff60f9691dc4dd50a`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/emil-design-eng/` | Design engineering skill, Copyright (c) 2026 Emil Kowalski; `github.com/emilkowalski/skills`, path `skills/emil-design-eng`, commit `2f93ed7588b98677c9c7906ff60f9691dc4dd50a`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/animation-performance/` | Animation performance skill, Copyright (c) 2026 Emil Kowalski; `github.com/emilkowalski/skills`, path `skills/animation-performance`, commit `2f93ed7588b98677c9c7906ff60f9691dc4dd50a`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/review-animations/` | Review animations skill, Copyright (c) 2026 Emil Kowalski; `github.com/emilkowalski/skills`, path `skills/review-animations`, commit `2f93ed7588b98677c9c7906ff60f9691dc4dd50a`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/improve-animations/` | Improve animations skill, Copyright (c) 2026 Emil Kowalski; `github.com/emilkowalski/skills`, path `skills/improve-animations`, commit `2f93ed7588b98677c9c7906ff60f9691dc4dd50a`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/gestures/` | Gestures skill, Copyright (c) 2026 Emil Kowalski; `github.com/emilkowalski/skills`, path `skills/gestures`, commit `2f93ed7588b98677c9c7906ff60f9691dc4dd50a`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/animate/` | Animate skill, Copyright (c) 2026 Emil Kowalski; `github.com/emilkowalski/skills`, path `skills/animate`, commit `2f93ed7588b98677c9c7906ff60f9691dc4dd50a`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/choreograph/` | Choreograph skill, Copyright (c) 2026 Emil Kowalski; `github.com/emilkowalski/skills`, path `skills/choreograph`, commit `2f93ed7588b98677c9c7906ff60f9691dc4dd50a`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/pick-ui-library/` | Pick UI library skill, Copyright (c) 2026 Emil Kowalski; `github.com/emilkowalski/skills`, path `skills/pick-ui-library`, commit `2f93ed7588b98677c9c7906ff60f9691dc4dd50a`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/deslopify/` | Deslopify, Copyright (c) 2026 Axel Sooriah; `github.com/axel-pm/deslopify`, path `skills/deslopify`, commit `9b6892240ef4278d4668e8fbc38a2f9f932f17c8`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/antislop/` | Anti Slop core skill, Copyright (c) 2026 Miqdad Badjuber; `github.com/miqdadbadjuber/anti-slop`, path `skills/antislop`, commit `823aa67efe896817bc6699769dd778f0dea04059`; `LICENSE` copied into the folder; one reference to the uninstalled optional copywriting skill reworded | MIT |
| `.agents/skills/antislop-ui/` | Anti Slop UI skill, Copyright (c) 2026 Miqdad Badjuber; `github.com/miqdadbadjuber/anti-slop`, path `skills/antislop-ui` plus the root `antislop.md` copied into the folder, commit `823aa67efe896817bc6699769dd778f0dea04059`; `references/` and `LICENSE-web-quality-skills` include material derived from web-quality-skills, Copyright (c) 2026 Addy Osmani; `LICENSE` copied into the folder; references to optional uninstalled sibling skills reworded | MIT |
| `.agents/skills/humanizer/` | Humanizer, Copyright (c) 2025 Siqi Chen; `github.com/blader/humanizer`, path `skills/humanizer`, commit `a7d8ee075f06e624024beac0d4485b179a5e16ab`; `LICENSE` copied into the folder | MIT |
| `.agents/skills/i-have-adhd/` | i-have-adhd, Copyright (c) 2026 Ayoub Ghriss; `github.com/ayghri/i-have-adhd`, path `skills/i-have-adhd`, commit `658a9d0ff51e087300d864d8fa3569426337f997`; `LICENSE` copied into the folder | MIT |

`.agents/skills/vpod-mission/`, `.agents/skills/ipod-hardware/` and the four
developer guides `.agents/skills/y2-*/` are this project's own work; each carries a
copy of `licenses/GPL-2.0.txt`.
Third-party skills installed only in the user-level mirrors and not in this
repository: `~/.agents/skills/find-skills` from `github.com/vercel-labs/skills`
(MIT) and the six REA companion skills (`rea-analysis-optimization`,
`rea-artifact-format`, `rea-bug-fix`, `rea-changelog-update`,
`rea-ci-tests-audit`, `rea-tool-design`) from `github.com/morluto/rea` @
`55cb9c0754c6847b8d9aa288ef7737d5c4a881e4` (MIT); each carries a `LICENSE` copy.

The release package (`rom_y2.zip`) additionally contains, unmodified except
for unpacking:

- the iPod Video firmware (from an Apple .ipsw), copyright Apple Inc.;
- the iPod classic 2.0.5 OS and RepriseOS (see the rows above);
- Rockbox builds for the iPod Video and the iPod classic, copyright the
  Rockbox contributors, GPL-2.0-or-later, and the iPod classic Rockbox forks
  PodBox (Anthony Fletcher, github.com/anthonyfletcher/podbox) and RockPod
  (nuxcodes, github.com/nuxcodes/rockpod), GPL-2.0;
- Wi-Fi, Bluetooth, FM and modem firmware for the MT6582 from the stock
  Innioasis Y2 system image, copyright MediaTek Inc. and Innioasis;
- the Y2Linux release it extends, including its Linux kernel (copyright Linus
  Torvalds and the kernel authors, GPL-2.0), under that release's licences.

These files are installed on the player in `/usr/share/podium/licenses/`, and
Settings > About this player points there.
