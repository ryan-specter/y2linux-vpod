# Code freeze for preview contributors

From 23 December 2026, the preview tree on `ryan-specter/y2linux-vpod` is frozen so people can open pull requests against a known tip.

## What stays still

- The public `main` branch is the filtered copy published by `tools/push-public`. Do not push `master` itself.
- First-install packages for Iridium Full and the five firmware flavours are built from that tree.
- Bug fixes that keep a preview install working may still land. New features wait until the freeze is lifted in this file.

## What contributors can do

Open a pull request against `main` on `ryan-specter/y2linux-vpod`. Say which firmware you ran, what you saw, and what you did not run. Do not attach commercial game binaries, SSH keys, or Wi-Fi passwords.

## What is still open

The Y2 player was unreachable while this freeze was written (lab SSH to 192.168.1.197 did not succeed). Player rows stay "built, not verified" until someone films them. Colima first-install boots of the 18:41Z zips reached Rockbox, PodBox, RockPod and RepriseOS menus. The microSD card confirm hang has a host proof and is not yet a player proof.
