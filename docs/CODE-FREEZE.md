# Code freeze for preview contributors

From 24 December 2026, the preview tree on `ryan-specter/y2linux-vpod` is frozen for the preview period, so people can open pull requests against a known tip. The six first-install preview packages were rebuilt and published from this tree on 24 December 2026.

## What stays still

- The public `main` branch is the filtered copy published by `tools/push-public`. Do not push `master` itself.
- First-install packages for Iridium Full and the five firmware flavours are built from that tree.
- Bug fixes that keep a preview install working may still land. New features wait until the freeze is lifted in this file.

## What contributors can do

Open a pull request against `main` on `ryan-specter/y2linux-vpod`. Say which firmware you ran, what you saw, and what you did not run. Do not attach commercial game binaries, SSH keys, or Wi-Fi passwords.

## What is in the frozen preview

The six first-install zips for Iridium Full, RepriseOS, Rockbox 6G, PodBox, RockPod and iPod classic were rebuilt from this tree and uploaded as `rom_y2.zip` to their preview releases. They include the Rockbox add-on staging, non-blocking Rockbox Bluetooth and Wi-Fi progress, the clearer YouTube Music download notice, host radio progress, host menu pages, FM gating and guest USB control fixes. The packages carry no `fw_package.ini` or Updater icon files. The main site and the five firmware mini-sites list the same firmware versions and package hashes.

## What is still open

Player rows stay "built, not verified" until the owner tests the re-released packages on the Y2 and records the result. The owner tests onboarding, video playback, YouTube Music and the Rockbox fixes on the player after this freeze starts. Rows without recorded player evidence remain marked as not yet verified on the progress page. PodBox 26.12.19 has no Rockbox plugin loader, so its host menu is reachable with Menu/Back + Select/OK instead of `.rock` add-ons. The Bluetooth and Wi-Fi Rockbox add-ons are a work in progress; Bluetooth, Wi-Fi and Audio Output settings are always in the Quick Menu on every firmware.
