# Develop for Iridium and vPod

vPod runs iPod firmware on the Innioasis Y2. Iridium is the Linux system around
it: the menus, set-up, Wi-Fi, Bluetooth, USB and updates. This page is for people
who make firmware, extensions or fixes. You can do everything here by hand; the
same guides are also written so that agentic development tools can follow them.

## Three ways to make firmware for the Y2

1. **Android.** Start from a clean Android base. Downloads and steps:
   <https://innioasis.app/developers.html>.
2. **Linux.** Fork [Y2Linux](https://github.com/SchulzCode/Y2Linux), the Linux
   platform that Iridium is built on, or fork Iridium itself.
3. **iPod Classic firmware in vPod.** Keep your firmware as it is and package it
   with vPod and Iridium. The rest of this page is about this way.

## The four guides

| You want to | Guide |
| --- | --- |
| Turn your firmware into a package for the Y2 | [y2-ipod-firmware](../.agents/skills/y2-ipod-firmware/SKILL.md) |
| Develop and test on a Y2 over SSH | [y2-iridium-lab](../.agents/skills/y2-iridium-lab/SKILL.md) |
| Write an extension or a Rockbox plugin that uses Wi-Fi, Bluetooth or downloads | [y2-firmware-extensions](../.agents/skills/y2-firmware-extensions/SKILL.md) |
| Publish it, and list it in Innioasis Updater | [y2-firmware-release](../.agents/skills/y2-firmware-release/SKILL.md) |

With a Y2, start with the second one: Iridium Full runs your firmware without a
package. Without a Y2, start with the first one; your package is then "built, not
tested on a Y2" until somebody has run it.

A good first request to a development tool: *"Read AGENTS.md and
.agents/skills/y2-ipod-firmware/SKILL.md. Here is my firmware: PATH. I have (or do
not have) a Y2."*

## The deal

vPod models the iPod, not one firmware. So a fix that helps yours usually helps all
of them, and the shared code has one home:
[ryan-specter/y2linux-vpod](https://github.com/ryan-specter/y2linux-vpod).

- Work from Iridium Full and send shared fixes, speed-ups and new Linux features
  back as pull requests, one problem each, with
  [the form](../.github/PULL_REQUEST_TEMPLATE.md).
- The runner and the Linux tools never ask for a firmware's name. They repair the
  behaviour that a firmware relies on.
- Nothing that works in another firmware may break. The checks for each path are in
  the lab guide, section 6.
- What only your firmware needs stays in your firmware, your extension or your
  plugin.

The full rules are in [AGENTS.md](../AGENTS.md), sections 2a, 2c and 4.

## Build everything yourself

Packaging needs no compiler, because `tools/inputs-from-package` takes the finished
programs from a published release. To change the C code you need them built. On
Ubuntu 24.04, in this order (it is what `.github/workflows/first-install.yml` does):

```sh
tools/fetch-first-install-inputs                  # prints RELEASE_DIR=...
tools/make-sysroot "$RELEASE_DIR"                 # the player's own libraries
tools/build-poc.sh                                # all ARM programs; uses Docker without a cross compiler
firmware/poc/kmod/kernel/build-modules.sh "$RELEASE_DIR" "" firmware/.cache/kmod-build
mkdir -p firmware/.cache/kmod && cp firmware/.cache/kmod-build/out/*.ko firmware/.cache/kmod/
firmware/poc/kmod/usbip/build-usbip.sh
firmware/poc/hfsprogs/build-fsck-hfsplus.sh
firmware/poc/dosfstools/build-mkfs-fat.sh
firmware/poc/fetch-youtube-tools.sh
```

Known gap: no script builds `podium-video` yet, and the package builder refuses to
work without it. Take it from a release with `tools/inputs-from-package`, or compile
it with the line in [VIDEO-PIPELINE.md](VIDEO-PIPELINE.md).

On a Mac, `tools/build-poc.sh` works through Docker or Colima.

## Card space and the Extras system

The microSD card is split into a Linux/Iridium side and a vPod side. The
Linux side keeps a minimum free amount for Iridium itself: **2 GB on
cards up to 32 GB, 4 GB on cards over 32 GB and up to 128 GB, and 8 GB
on cards of 128 GB and over**. The smallest card Iridium sets up is an
**8 GB** microSD card (about 7000 MiB usable). The reserve is never more
than half of the card.

If you write an extension, a game, an app or a Rockbox plugin that adds
Linux-side programs, binaries or data, check free space before you copy
and leave the reserve free. Do not fill the Linux side or treat the
reserve as available room. Rockbox add-ons and theme downloads belong on
the vPod side.

- [CARD-SPACE.md](CARD-SPACE.md): the full rule and what it means for
  extension and plugin authors.
- [plan/21-iridium-extras.md](plan/21-iridium-extras.md): the modular
  Iridium Extras design, Alpine `apk` integration, menu/GUI add-ons and
  feature flags for builds and flavours.
- [ROCKBOX-THEMES.md](ROCKBOX-THEMES.md): a small vPod-side downloader
  that respects these rules.

## Read more

- [AI-CONTRIBUTORS.md](AI-CONTRIBUTORS.md): how an AI tool tries a fix with the
  tools here, proves it and sends a pull request back to the original repository
- [IRIDIUM-REPRISE-BRIDGE.md](IRIDIUM-REPRISE-BRIDGE.md): every call between a
  firmware and Linux
- [EXTENSIONS.md](EXTENSIONS.md): packages, catalogs, updates
- [EXPERIENCES.md](EXPERIENCES.md): the package builder and its options
- [TESTING.md](TESTING.md): the test suites
- [CREDITS.md](CREDITS.md): whose work is inside, and how to support them
- Website: <https://ryan-specter.github.io/y2linux-vpod/developers/>

vPod stands on other people's work. If you use their firmware, support them:
[CREDITS.md](CREDITS.md) names them, with their own pages.
