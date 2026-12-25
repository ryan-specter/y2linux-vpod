---
name: y2-firmware-release
description: Use when a tested iPod Classic firmware for the Innioasis Y2 is to be published. Covers the final single-firmware build, the last checks, the release on the developer's own repository as rom_y2.zip, and the optional listing in Innioasis Updater.
metadata:
  version: "2"
---

# Publish your firmware for the Y2

You publish one file, `rom_y2.zip`, on your own repository. It is built from
`ryan-specter/y2linux-vpod`; you keep no copy of that tree. Build it first with
`y2-ipod-firmware`.

## 1. Before the last build

- Shared fixes you made are merged, or are in an open pull request. Build from a
  commit that has them. A package with a private runner cannot be repaired by
  anybody else.
- You may distribute everything that is inside. The base holds Apple's 2.0.5
  software, Rockbox builds and radio firmware by the decision of this project's
  owner; your own additions are your responsibility.
- Build with `--no-owner-key` and without `--ssh-on`. A package for owners has SSH
  off; they can turn it on under Settings > Remote Access.
- `--fw-description` and `--updater-icon` are accepted but write nothing today. The
  icon for the listing is a separate file in your release (step 4).
- Publishing a second build on the same Y2Linux release? Raise
  `--iridium-revision`, or players will not see it as newer.

## 2. Check it

Do step 4 of `y2-ipod-firmware` on the unpacked package, then compare the zip:

```sh
cp firmware/out/myfork/MyFork-1.0.zip rom_y2.zip
unzip -tq rom_y2.zip                     # No errors detected
shasum -a 256 rom_y2.zip > SHA256SUMS
```

With a Y2: flash exactly this file once and use it as an owner. Without one, the
release notes say **"Built and checked on a computer. Not tested on a Y2."** and
name what to try first: does it start, the wheel, a song, USB.

## 3. Release it on your repository

One repository for one firmware. Tag it with the firmware's version. Attach:

- `rom_y2.zip` (this exact name) and `SHA256SUMS`;
- `updater.png`, a square icon, if you want one in Innioasis Updater.

In the notes and the README: what it is; the y2linux-vpod commit it was built
from; the build command; what was tested, on what, and what was not; the licence
and the people whose work you use; and these lines:

> Installing this erases the data on the player. Use Innioasis Updater CE, or SP
> Flash Tool with "Download Only". Never use "Format All" or "Firmware Upgrade".

```sh
gh release create 1.0 rom_y2.zip SHA256SUMS --title "MyFork 1.0" --notes-file NOTES.md
```

This makes it public, so the developer gives the word for it, not an agent.
`tools/publish-flavour-roms.sh` is for this project's own flavours, not for yours.

## 4. List it in Innioasis Updater (optional, recommended)

Owners then find and install it with one click. The process belongs to the
Updater and is written down at <https://innioasis.app/developers.html>. In short:

1. Your repository is public and has a release with `rom_y2.zip`.
2. Fork <https://github.com/ryan-specter/updater-ce-neo> and add one line before
   `</slidia>` in `slidia_manifest.xml`:

```xml
<package name="MyFork" brand="Innioasis" repo="you/myfork" device="Y2" url="https://github.com/you/myfork" type="img" handler="Custom Firmware" />
```

3. `python3 -c "from xml.etree import ElementTree as ET; ET.parse('slidia_manifest.xml'); print('manifest ok')"`,
   then start the Updater from your checkout and look for your entry.
4. Open the pull request: the release's address, the tag, the file names, and the
   players you tested on.

That page asks for an install tested on the real player. So list a build only after
it ran on a Y2. It appears when the pull request is merged.

## Done when

- `rom_y2.zip` and `SHA256SUMS` are on a public release and the checksum fits a
  fresh download.
- The notes say honestly what was tested on a Y2 and what was not.
- No key, password or private address is in the package, the notes or the pictures.
