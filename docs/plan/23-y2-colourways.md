# Y2 colourways: pick your Y2 colour and show it as the volume icon

**Status:** Converter and drive helper built and tested on the host
(`tools/y2-colourways`, `firmware/poc/iridium-colourway`,
`firmware/poc/tests/test-y2-colourways.sh` PASS). No colourway renders
are in the repository yet; the Iridium menu page and the Windows/macOS
volume icons have not been tried on a device or computer.  
**Date:** 2026-12-26.  
**Request:** Owner, 26 December 2026: add an interface in the Iridium
Menu using front-facing renders of the Innioasis Y2 in every colourway,
with no white background (transparent PNG, like the renders on the
GitHub pages site for Iridium and vPod). Convert them to `.ico` and
`.icns` files so the owner can select their Y2's colour on the device and
have the volume icons on Windows and Mac show their actual device.

**Related:** `docs/plan/21-iridium-extras.md` (the picker as an Extra
menu page), `www/assets/y2.webp` and `www/assets/y2-611.webp` (existing
website renders, owned by the website helper).

## 1. What the owner gets

1. **Iridium menu row**: **Settings > Y2 colour** (or **Y2 colour and
   volume icon**), with the front render of the Y2 in each colourway.
   Turning the wheel or pressing Left/Right changes the colour; the
   picture changes with it; Play saves.
2. **Saved on the device**: the chosen colourway name is saved in
   `/data/iridium/y2-colour` (world-readable text, survives a rootfs
   update and a reboot). It is also shown in About.
3. **Volume icons on the computer**: when the Y2 is connected over USB,
   the vPod drive shows the chosen colour's icon in Windows Explorer
   (through `autorun.inf` and `Y2.ico` on the drive) and in Finder on
   macOS (through `.VolumeIcon.icns`), instead of the generic drive
   icon.
4. **No wrong claims**: if a colourway has no transparent render, it is
   not offered. The list is exactly the colourways the owner sells and
   the website helper can provide.

## 2. Renders and colourways

The source images are **transparent, front-facing PNG renders of the
Y2**, one per colourway, 1024x1024 (or any square at least 512x512),
with an alpha channel and no white background.

- They live in `firmware/y2-colourways/<name>.png` in this repository,
  together with `catalog.tsv` (columns: `name`, `label`, `png`, `ico`,
  `icns`, `accent` hex colour).
- `<name>` is lowercase letters, digits and `-` (`black`, `white`,
  `blue`, ...). The human label is the name Innioasis uses on its shop
  and site.
- The **exact colourway list and images** are requested from the website
  helper in `comms/2026...-buffy-to-website-helper.md`; the website
  already has Y2 renders under `www/assets/` (owner-provided). Do not
  invent colourways or recolor one render to fake another; a recoloured
  image cannot show the real buttons, wheel ring or back colour.
- Each colourway has one accent colour (the body or wheel ring colour)
  used for the selection highlight in the picker. It is picked by hand
  from the render, not guessed.

If a colourway cannot be sourced as a transparent PNG, the picker lists
the colourways that can; the catalog's `catalog.tsv` is the authority.

## 3. Formats: `.ico` and `.icns`

`tools/y2-colourways` (pure Python, no Pillow, same style as
`tools/fetch-rockbox-themes`) reads the PNGs and writes the icon files
into `firmware/y2-colourways/`:

- **ICO** (Windows): one file with images at 16, 32, 48, 64, 128 and
  256 pixels square. Images 64 and up are PNG-compressed inside the ICO;
  16–48 are 32-bit BMP DIBs (with alpha) for older Windows shell code.
  Each is a downscale of the square render, transparent outside the
  device.
- **ICNS** (macOS): PNG chunks `icp4` (16), `icp5` (32), `icp6` (64),
  `ic07` (128), `ic08` (256), `ic09` (512), `ic10` (1024) and the
  corresponding `@2x` types where they apply, so Finder and the volume
  icon look sharp on Retina screens. The ICNS header is
  `icns` + big-endian total length.
- The converter is deterministic: the same PNG gives the same bytes.
  `catalog.tsv` records the SHA-256 of each output.
- Tests: parse the generated ICO and ICNS headers and entries, check
  sizes and that every entry decodes back to the expected dimensions;
  test on synthetic transparent PNGs in the test (no copyrighted images
  in the test fixtures). One real check on Windows Explorer and one on
  macOS Finder is listed as not done until the owner tries it.

## 4. Device side

### 4.1 `iridium-colourway` helper (Linux, POSIX shell)

Reads/writes the selected colour and builds the drive icons:

```
iridium-colourway list             name, label, selected (for the picker)
iridium-colourway get              selected name
iridium-colourway set NAME         save to /data/iridium/y2-colour
iridium-colourway apply [ROOT]     write Y2.ico, autorun.inf, .VolumeIcon.icns
iridium-colourway clear [ROOT]     remove the files it wrote
```

`apply` writes to the vPod FAT32 volume root (the mounted iPod disk, or
ROOT for tests):

- `Y2.ico` — the chosen `.ico`;
- `autorun.inf` — `[autorun]` / `icon=Y2.ico` / `label=Y2` (Windows uses
  it for the drive icon; the drive label itself is left alone because
  volume labels can affect the iPod firmware);
- `.VolumeIcon.icns` — the chosen `.icns`. If macOS needs the custom-icon
  flag for a FAT32 volume, the plan records that as a test item; the
  fallback is a one-time `SetFile -a C /Volumes/<name>` on the Mac, and
  the help page says so rather than claiming it works everywhere.

`apply` never overwrites an unrelated owner file of the same name unless
the file is byte-for-byte one of our generated icons (tracked by
`catalog.tsv` hashes). It writes files atomically (`*.new` then rename)
and does nothing when the card is read-only or the vPod disk is not
mounted.

The helper is shipped at `/usr/bin/iridium-colourway` and the icon files
at `/usr/share/iridium/y2-colourways/<name>/{Y2.ico,Y2.icns}` by
`install-vpod.py`. The picker is an Iridium Extra (`kind: linux-app,
menu-page`; see plan 21) so it can be turned off by feature flag
`extras.y2-colour`.

### 4.2 Picker page

The picker draws on the Iridium desktop screen (320x240, RGB565):

- left side: the selected colour's render scaled to fit the page using a
  nearest-neighbour or area scale (small sizes only; the full PNG is not
  decoded on the device, the picker uses a pre-scaled 160x160 RGB565
  bitmap generated by `tools/y2-colourways` and shipped in
  `/usr/share/iridium/y2-colourways/<name>/picker.bin`);
- bottom: colourway label and `Play: use this colour   Menu: back`;
- Left/Right or wheel: change selection, redraw;
- Play: `iridium-colourway set <name>`, then `iridium-colourway apply`
  if the vPod disk is mounted; show "Saved. Reconnect the USB cable to
  update the icon." or a clear failure sentence;
- no colourway is saved until Play is pressed; leaving with Menu keeps
  the old one.

The menu row and screen drawing live in `iridium-desktop` /
`podium-conduit` (Claude's working area). This plan defines the data and
command contract; the implementation is a separate change that should not
be mixed with other edits in those files. `tools/y2-colourways` and
`iridium-colourway` are already committed and their host test passes;
`install-vpod.py` ships the helper and stages any icons present in
`firmware/y2-colourways/` (it does nothing while the folder is absent).

## 5. Files and sizes

- PNG render, 1024x1024 RGBA: roughly 200–800 KB each (depends on the
  colourways count; say 8 colours ≈ 4 MB).
- `.ico`: ~180 KB; `.icns`: ~400 KB; picker bitmap 160x160 RGB565:
  51,200 bytes. Ten colourways, all formats: about 11 MB in the package.
  If the package budget matters, the picker bitmap can be generated on
  the device or the PNGs kept out of the image (the icons are small);
  the plan prefers shipping `.ico` and `.icns` only on the device and
  keeping the PNGs in the repository for regeneration.
- These files are static data in the image, not downloads; the card
  reserve rules are not at risk.

## 6. Delivery phases

**Phase 1 — assets and conversion.**
- Website helper delivers the transparent PNGs and the colourway list
  into `firmware/y2-colourways/` (or a path both helpers agree on).
- `tools/y2-colourways` converts to `.ico`, `.icns`, a 160x160 picker
  bitmap (`picker.bin`, RGB565) and writes `catalog.tsv` with hashes.
- Host tests parse and round-trip the outputs; view one `.ico` in a
  Windows VM or on Windows and one `.icns` in Finder on a Mac (not done
  here).

**Phase 2 — `iridium-colourway` helper and staging.**
- Shell tool `list/get/set/apply/clear` with tests on a fake vPod folder
  (including file-conflict rule and read-only card).
- `install-vpod.py` ships the tool and `/usr/share/iridium/y2-colourways`.
- Manifest for the Extra menu page.

**Phase 3 — picker page and menu row.**
- Iridium Settings row "Y2 colour", wheel/Left/Right/Play/Menu, saved
  selection, status sentence.
- Apply on save and on USB reconnect; `iridium-colourway apply` is also
  safe when run by an init script for a card that was already set up.

**Phase 4 — verification.**
- Seat the Y2's real colour against the picker on the device.
- Windows 10/11 Explorer drive icon check with `autorun.inf` + `Y2.ico`.
- macOS Finder check with `.VolumeIcon.icns`; record whether the custom
  icon flag is needed on FAT32 and document the fallback.
- Test a card that already has an owner `autorun.inf`: helper keeps the
  owner's file and reports "Kept your existing autorun.inf"; the picker
  still saves the colour.

## 7. Open questions

1. Which colourways does Innioasis sell for the Y2 today, and what are
   their official names? (Website helper answers from the site/shop and
   the owner's renders.)
2. Do the existing `www/assets/y2.webp` / `y2-611.webp` renders have a
   transparent background and one colour each, or is there only one
   shared render? The website helper checks.
3. Does Windows show `autorun.inf` drive icons for removable FAT32
   volumes on current Windows, or is the `Y2.ico` only seen in the
   "Change icon" dialog? Verify on a Windows machine; if Explorer ignores
   it, the help page says the icon is for the drive properties/autoplay
   only.
4. Does macOS show `.VolumeIcon.icns` on a FAT32 volume without the
   custom-icon bit? Verify; if not, provide a small macOS helper command
   for the owner and state it in the guide.
5. Should the colour choice also change the Iridium desktop accent
   colour, or only the picture and the volume icon? The request says the
   colour is selected and shown as the volume icon; accent theming is a
   possible follow-up if the owner wants it.
6. Can the `.icns` include legacy 1-bit masks for very old Mac OS X?
   Not needed for current macOS; omit unless a test needs it.
