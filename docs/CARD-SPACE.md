# Card space for extensions and Rockbox plugins

The Y2 microSD card is split into two sides. The **Linux/Iridium side**
holds Iridium, its programs and services (the Y2LINUX FAT32 volume). The
**vPod side** holds the iPod disk, firmware and media. A card can fill up
from either side, so every extension, add-on and plugin that adds Linux
software, binaries, games or data must leave the Linux side with room to
work.

These numbers are the owner's rule of 26 December 2026. The splitter
(`firmware/poc/iridium-split`, `linux_min`) and the installer's size page
(`podium-conduit`, `system_min_mb`) use the same values.

## Minimum microSD card

**The smallest card Iridium sets up is an 8 GB card** (cards sold as 8 GB
hold about 7000 MiB; `MIN_CARD_MB=7000`). A smaller card is refused with:
"this card is too small: use a microSD card with 8 GB or more".

## Linux/Iridium reserved space

| Card capacity (as sold) | Linux/Iridium side keeps at least |
| --- | --- |
| Up to and including 32 GB | **2 GB** |
| Over 32 GB and up to 128 GB | **4 GB** |
| 128 GB and over | **8 GB** |

In the splitter: cards of 32768 MiB or less keep 2048 MiB; cards over
32768 MiB and up to 100000 MiB keep 4096 MiB; cards over 100000 MiB
(about 98 GiB, which includes cards sold as 128 GB) keep 8192 MiB. The
reserve is never more than half of the card. A card that was split
earlier with a smaller Linux side keeps that smaller limit.

The reserved room is for Iridium updates, logs, caches, the package
store and the services the card must run even when the vPod side is
nearly full. It is not free space for extensions to use.

## What this means for RepriseOS extension authors

- An extension with a Linux payload (the `linux` tar.gz in the catalog,
  installed by `iridium-install`) must not assume the card has room for
  large files. Keep binaries and default data small. Put downloaded or
  optional data under `/data/iridium/` and let the user remove it.
- Check free space before a download or a copy into the Linux side.
  Leave at least the reserved amount above free: 2 GB, 4 GB or 8 GB
  depending on the card. Do not count the reserve as available space.
- Declare the Linux payload size in the release metadata. A release
  that would take the Linux side below its reserve must fail with a
  plain sentence ("Not enough space on the card; the Linux side keeps
  4 GB free"), not fill the card silently.
- `usr` files restored after a rootfs update also take Linux-side room.
  Do not ship hundreds of megabytes of binaries in an extension.
- Do not write into the vPod partition from an extension unless the user
  asked for that file (for example a downloaded song or theme). Themes,
  games, apps and Rockbox add-ons belong on the vPod side through the
  normal installer.

## What this means for Rockbox plugin and theme authors

- A Rockbox add-on (`.rock`) is small (tens of kilobytes) and goes into
  `.rockbox*/rocks/apps/` on the vPod side. Keep it that way.
- Plugins and tools that download data (themes, videos, artwork,
  libraries) must check free space first and must not use the Linux
  reserve as their cache. A theme is a few hundred kilobytes; a video or
  music download belongs on the vPod side under the user's normal
  folders.
- A plugin that talks to a Linux helper (over hypercall `0x101`, see
  `docs/IRIDIUM-REPRISE-BRIDGE.md`) must not ask that helper to unpack
  large data into `/` or `/data/iridium`. Give the user a clear "Not
  enough space" sentence when the card is full.
- Do not create new partitions, resize the Linux side, or format the
  card from a plugin. Only `iridium-split` / `iridium-format-vpod` do
  that, at set-up time, with the owner's confirmation.

## Where the rules live in this repository

- `firmware/poc/iridium-split`: `MIN_CARD_MB`, `linux_min()` and the
  "too small" message.
- `firmware/poc/iridium-install`: installs extensions, Linux payloads
  and Rockbox add-ons. Today its own checks are an 8 MiB free check on
  the vPod mount and "Your Y2 is out of space" on a failed copy; it does
  not yet compare against the Linux reserve. The Extras plan
  (`docs/plan/21-iridium-extras.md`) puts that check in the installer.
- `docs/EXTENSIONS.md`: catalog format and the Linux payload tar.
- `docs/DEVELOPERS.md`: developer guides, including the website
  developer pages that repeat these numbers.
- `docs/ROCKBOX-THEMES.md`: a worked example of a small vPod-side
  download (753-theme catalogue, 12-theme offline set, 1.1 MB).

## Status

The reserve tiers and the 8 GB minimum are in `iridium-split` (Claude's
working copy at the time of writing). This page and the pointers in
`docs/DEVELOPERS.md` and `docs/EXTENSIONS.md` are the repository record;
the website developer pages are updated by the website helper.
