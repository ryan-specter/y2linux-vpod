# Iridium preview: owner's guide

Iridium runs iPod Classic software on an Innioasis Y2. You do not need an Apple `.ipsw` file, a real iPod, or a separate Wi-Fi, Bluetooth, and FM radio firmware download; everything needed to run the player is already inside the preview package.

This is a preview release. Read the **Not tested yet** section at the bottom before you flash your daily player. For screenshots, architecture diagrams, and the current Y2 vs VM verification matrix, see [FEATURES-AND-PROGRESS.md](FEATURES-AND-PROGRESS.md).

## What you need

- An Innioasis Y2 and a USB-C data cable (a charge-only cable will not flash or sync)
- A microSD card (your iPod drive and music live on the card)
- A Windows, Mac, or Linux computer

## What to download

These are the iPod Classic firmwares available to install on an Innioasis Y2. The project is for running the firmware you choose. Download one of the six preview first-install zips:

| File | What it starts | Repository and preview tag |
| --- | --- | --- |
| `PodBox-*-first-flash.zip` | Fork at the top: boots straight into PodBox 26.12.19 | `y1-community/podbox-vpod`, `26.12.19` |
| `RockPod-*-first-flash.zip` | Fork: boots straight into RockPod 5.5 | `y1-community/rockpod-vpod`, `5.5` |
| `RepriseOS-*-first-flash.zip` | Recommended: boots straight into RepriseOS 0.5.5, with Apple's 2.0.5 base kept inside for on-device updates | `y1-community/repriseos-vpod`, `0.5.5` |
| `Rockbox-6G-*-first-flash.zip` | Recommended: boots straight into Rockbox 4.0 for the iPod Classic 6G, the most feature-complete and stable Rockbox port for the Y2 | `y1-community/rockbox-vpod`, `4.0` |
| `iPod-Classic-*-first-flash.zip` | Boots straight into unmodified iPod Classic 2.0.5 | `y1-community/ipod-classic-vpod`, `2.0.5` |
| `Iridium-*-first-flash.zip` | For developers and tinkerers: the Iridium selector with every firmware option and the Linux desktop | `ryan-specter/y2linux-vpod`, `0.9.0` |

Each release also carries the same zip as `rom_y2.zip` for Innioasis Updater. Every flavour carries the same host tools, runner, extensions, own extension catalog, Linux payloads, Rockbox add-ons and HFS+ fixes; only the curated firmware differs.

Every zip includes a `SHA256SUMS` file. After unzipping, you can verify the download before flashing: run `shasum -a 256 -c SHA256SUMS` on a Mac, `sha256sum -c SHA256SUMS` on Linux, or check files with `Get-FileHash` in PowerShell on Windows.

## How to flash your Y2

> **Device safety:** These packages write only `BOOTIMG`, `RECOVERY`, `ANDROID` (`Y2ROOT.img`), and `USRDATA` (`Y2DATA.img`). They never write the preloader, bootloader (`LK`), partition tables, NVRAM, or calibration partitions, and they leave your microSD card untouched. **In SP Flash Tool, always use Download Only. Never choose "Format All + Download" or "Firmware Upgrade".**

Pick whichever flashing tool you prefer:

### Innioasis Updater CE (Windows, Mac, Linux)

This is the simplest option. Open Innioasis Updater CE, open **Install Software**, and drag the `.zip` file into the window. Updater checks the scatter and image files before writing.

### SP Flash Tool (Windows, Linux)

Use SP Flash Tool v5.2032 with its bundled `MTK_AllInOne_DA.bin`:

1. Unzip the preview package.
2. Open the **Download** tab and make sure the mode dropdown says **Download Only**.
3. Load `MT6582_Android_scatter.txt` for a first install (writes `BOOTIMG`, `RECOVERY`, `ANDROID`, and a fresh `USRDATA`). For a later update that keeps your Y2 settings and radio files, load `MT6582_preserve_data_scatter.txt` instead (writes `BOOTIMG` and `ANDROID` only).
4. Confirm that only those rows are ticked and every other row is unticked.
5. Click **Download**, then plug in your turned-off Y2.

### mtkclient (Windows, Mac, Linux)

Unzip the package, open a terminal inside the unzipped folder, and run:

```sh
python3 flash-mtkclient.py /path/to/mtkclient
```

To update an existing Iridium or Y2Linux install while keeping your settings and saved data (`/data`), add `--keep-data`. Add `--check-only` to inspect the partitions without writing. The script verifies each partition before writing, reads back every write, and reboots the Y2 when finished.

## First start and microSD cards

Flash the package first. The flash writes `BOOTIMG`, `RECOVERY`, `ANDROID` and `USRDATA`, and leaves the microSD card as it is. Then put the card in if it is out, and follow the questions on the player.

What you see on first boot depends on the card in the slot:

- A blank or brand-new card triggers the card setup flow. Iridium asks for your name, suggests an iPod name you can edit, and lets you choose how much of the card to give to your iPod (10% to 90%, default 80%). Confirm **Erase and Restart** and leave the card inserted while the Y2 restarts, formats the drive as FAT32, and installs the iPod folders and RepriseOS extensions. When setup finishes, the Y2 starts the prepared guest directly; there is no separate computer-connection step.
- After the card is ready, Wi-Fi is optional. Select is **Choose a Network**. Menu is **Don't connect**. You can keep the firmware already on this Y2.
- If the player is online, it may offer a newer copy of the iPod software. Select is **Install**. Menu is **Use this version**. If a download fails, Select is **Try Again** and Menu is still **Use this version**.
- Onboarding always formats the card as FAT32, which works with Windows, Linux, macOS and all six firmware options. HFS+ is an experimental option for Mac-only iPod Classic or RepriseOS use: open **Settings > Developer** and choose **Erase as HFS+**. It erases all music and settings on the iPod drive. The default Developer erase row is simply **Erase**.
- A card that already has a vPod drive is left alone. Iridium detects the existing drive and keeps your music and settings without erasing the card.
- With no card inserted, Iridium shows a notice asking for one and stays in its own menu until you put a card in.
- To run the first-start questions again later, open **Settings > Reset > Set up again**. That keeps the card, the music and the saved Wi-Fi. **Erase microSD Card** is the full wipe.

- Normal setup finishes by booting the prepared guest, so USB passthrough can sync straight away. If setup cannot start the guest yet, the fallback ready page reads: "Your iPod is ready. Click start to begin, then connect to your computer to add music, videos, photos, games (or whatever you like)". Alternative USB mode is the only path that asks you to connect to a computer for sync outside setup.

Your music, playlists, iPod name, theme, time zone, iPod preferences, RepriseOS extension settings, and Rockbox config and EQ files travel on the microSD card. If you re-flash your Y2 or swap cards, Iridium picks up that card's profile without asking to erase it. Saved Wi-Fi networks and Bluetooth pairings also travel on the card in an encrypted keychain tied to your Y2; on the same Y2 they come back automatically, while moving a card to a different Y2 requires re-entering Wi-Fi and pairing Bluetooth again.

## Controls and the Quick Menu

The wheel scrolls, **Select/OK** selects, and **Menu/Back** goes back. The Y2 does not have a separate Hold switch: a short press of **Power** does the same job as the iPod's Hold switch. On a lit screen, one short press turns Hold on or off. While Hold is on, the wheel, buttons and Quick Menu are ignored, while music keeps playing. Press **Power** again to unlock. On a dark screen, **Power** only wakes the screen and does not change Hold; if Hold was on, press **Power** once to wake the screen and again to unlock. The screen still turns off after the player's own idle timeout. Hold **Power** for about 10 seconds to restart the Y2 if it stops answering, then press **Power** again to start it.

Hold **Menu/Back** and **Select/OK** together at any time, on any screen, on any firmware (iPod classic, RepriseOS, Rockbox, PodBox or RockPod) to open the **Quick Menu**: FM Radio, USB, Wi-Fi, Bluetooth, Audio Output, Wireless Audio (AirPlay, DLNA, and Cast), YouTube Music, **Extras**, **Restart iPod**, **Shut Down iPod**, **Power Off Y2**, and **Advanced** (Upscaling, Image enhancement, and Development). Bluetooth, Wi-Fi and Audio Output settings are always in that menu. The Rockbox Bluetooth and Wi-Fi add-ons are a work in progress; the Quick Menu still works there.

Press **Prev + Next + Play/Pause** at any time to switch between crisp 1:1 native 240p (centered) and full-screen 360p scaling.

## Adding music

### Syncing from a computer

While an iPod system is running, the USB port belongs to the iPod. Plug the Y2 into a Mac (Finder or Apple Music), a Windows PC (iTunes or Apple Devices), or Linux (Rhythmbox, or a file manager for Rockbox). Your computer sees an iPod Classic. Sync your library, then eject it on the computer before unplugging the cable.

Two USB modes live under **Quick Menu > USB** (and **Settings > vPod Drive > USB**):

- **Default** (passthrough) keeps the iPod running and lets the iPod software talk to your computer directly.
- **Alternative** pauses the iPod while a computer is connected and lets Iridium present the same iPod drive and serial number from Linux instead, always mounted as a disk. Switch to this if a computer has trouble mounting or syncing in Default mode.

If you already ejected the player or the computer missed the cable, choose **Connect now** in that same menu to reconnect without unplugging.

### YouTube Music

Open **YouTube Music** from the Quick Menu, Iridium's **Get More**, or RepriseOS's **Extras > YouTube Music**. Sign in once by going to `google.com/device` on your phone or computer and entering the code shown on the Y2. That sign-in is shared across Iridium and RepriseOS (and Rockbox once its plugins are included).

YouTube Music downloads songs onto your iPod drive rather than streaming. Songs downloaded while an iPod system is running are meant to appear in your library after you restart the iPod.

**Known problem (25 December 2026):** a download shows no progress, and the song doesn't arrive in the library. A new version is being written. [What works so far](https://ryan-specter.github.io/y2linux-vpod/progress/) says when that changes.

### Get More

Open **Quick Menu > Get More** while an iPod system is running to browse **Click-wheel Games**, **RepriseOS Games**, **Apps**, and **Extensions** from the same catalog as Iridium's Get More and RepriseOS's **Get More...**. RepriseOS extensions and homebrew apps and games come from the RepriseOS catalogs that the RepriseOS Installer desktop app reads. Click-wheel game zips come from `ryan-specter/y2linux-vpod`, with `y1-community/y2linux-vpod` as the fallback. Our own extensions (Wi-Fi, Bluetooth, YouTube Music, Credits, Power Off, Get More..., Update RepriseOS, ExtDiag, Voice Memos) are packaged in `repriseOS-extensions/packages/` in `ryan-specter/y2linux-vpod`, mirrored to `y1-community/y2linux-vpod`, and embedded in every first-install zip under `/data/podium/own-extensions/` so they work offline. An extension can also carry a Linux payload (a tar of rootfs programs, scripts or dependencies); YouTube Music carries its helper programs this way, and they are restored after a rootfs update. Rockbox add-ons are installed into every `.rockbox` and `.rockbox-*` profile on the card and in the internal disk copy. Select an item to read its version, author, description, size, and requirements on the info screen, then confirm **Install**, **Update** or **Remove**. Downloads show progress, and when you leave Extras with something staged the Quick Menu offers one **Restart** to apply it. Installed state is cached on the card at start, so a fresh boot or reset card shows the right Installed or Update badges.

Use **Get More > Update Extensions** in Iridium or Quick Menu > Get More, or **Get More... > Update Extensions** in RepriseOS, to fetch the newest versions of every installed RepriseOS/Iridium/vPod extension and all our Rockbox add-ons. Full developer details are in [EXTENSIONS.md](EXTENSIONS.md).

### Rockbox

Copy audio files onto the iPod drive over USB (or download them with YouTube Music), then update the database from Rockbox's menu.

## Remote access (optional)

SSH ships **off** by default and no developer keys are installed.

To turn it on, open **Settings > Remote Access** (or **Quick Menu > Advanced > Development** while an iPod is running). You can switch **SSH over Wi-Fi** and **SSH over USB** on or off independently, enable **While iPod Runs** to keep Wi-Fi SSH reachable while the iPod owns the USB port, and open **Show Login** to see the address, username (`root`), and generated password on screen. No SSH keys are needed.

## Getting back

- To leave the iPod and return to Iridium, hold **Menu/Back** and **Select/OK** together and choose **Shut Down iPod** (or **Restart iPod** to reboot just the iPod).
- The drive is FAT32 by default. To erase it again, open **Settings > Developer** and choose **Erase** (FAT32). **Erase as HFS+** is the experimental Mac-format option. Both erase all music and settings on the iPod drive and cannot be undone.
- To run setup again or wipe the card, open **Settings > Reset** and choose **Set up again** (keeps your music) or **Erase microSD Card** (erases everything on the card).
- To return to stock Innioasis Y2 firmware, flash the stock package with Innioasis Updater CE, SP Flash Tool (**Download Only**), or `mtkclient`. Because this install never writes the preloader, bootloader, or NVRAM, the stock recovery path stays intact.

## Video playback

RepriseOS plays short H.264 clips with sound, pause/resume and scrubber-OSD seeking (press Select/OK while playing, turn the wheel, press Select/OK to jump), confirmed on the Y2 with the 24 December package. Longer-film playback and seeking still have known freezes, black frames, and green frames after jumping or holding Next/Previous, and that path is under active repair (see `tools/site/progress.tsv`). Rockbox 4.0 plays MPEG-1 (320x240) video with sound; hold Previous to rewind and Next to fast-forward, then let go to carry on. That passed on the Colima test bench only, and Y2 playback is not yet measured.

## Not tested yet

Parts of this preview have only been verified in a Linux emulator rig or on earlier builds, not yet on a real Y2 with the current preview package:

- Rockbox video on the Y2. Stock Rockbox 4.0 MPEG-1 playback and held Previous/Next seek passed on the Colima rig only; software decoding is slow on the rig.
- Longer-film playback and seeking on RepriseOS. A 30-second clip and scrubber-OSD seeking worked on the 24 December package, while longer clips showed freezes, black frames, and green frames on seeks and held Next/Previous; active repairs are not yet verified across a full live Y2 run.
- First-start card setup on a real Y2. FAT32 setup, booting the prepared guest after setup, reusing an existing FAT32 card after a data wipe, Developer-menu Erase and Erase as HFS+, and no-card handling passed in the Linux chroot and emulator rig on 2026-12-23, but physical card timing and the Y2's 32-bit HFS+ kernel driver have not been tested together on a real player yet.
- Full Mac Finder/Apple Music and Windows iTunes/Apple Devices sync across every flavour on the current build. RepriseOS completed live Mac Finder syncs on 2026-12-22 and USB passthrough on 2026-12-24, while **Rockbox**, **PodBox**, and **RockPod** have a known Mac USB issue observed on 2026-12-25 where a Mac talking over the cable can make them restart (bench fix pending live Y2 check). Full large-library sync, physical unplug/replug, **Connect now**, **Alternative** USB mode, and Windows syncing remain unverified across all flavours on a real Y2.
- Physical microSD card swaps between two Y2 players and hot-swapping cards on a real Y2.
- Flashing and booting the rebuilt `Iridium`, `Rockbox-6G`, `PodBox`, `RockPod`, and `iPod-Classic` first-install zips on a real Y2.
- Live audio through the Y2's speaker and headphone jack (measured with a microphone), plus end-to-end Wi-Fi, Bluetooth, Wireless Audio, FM radio, on-device software updates, and YouTube Music downloads on a real Y2 running this build. RepriseOS 0.5.5 and Rockbox 6G audio were verified on the rig's digital PCM output only.
- Rockbox Wi-Fi, Bluetooth, and YouTube Music plugins (`firmware/rockbox-plugins/`). All three are built, packaged in `repriseOS-extensions/packages/rockbox/` with Credits and Power Off, and bundled into every preview zip, but they have not yet been run on a real Y2 against the live Wi-Fi, Bluetooth, and YouTube Music services.
- Quick Menu > Get More install/update/restart and RepriseOS **Get More...** on a real Y2. The host render path and cached installed-state writer pass checks (`f81c7a5a`, `1fc76498`, `6386cef8`), but the emulator's restart-apply hook and live Y2 install, restart, and launch have not been confirmed on the player yet. See [assets/quick-menu-extras/README.md](assets/quick-menu-extras/README.md).
- Paired camera and microphone comparisons beside a real iPod Classic. Two quirks seen in the emulator rig also have not been checked on a real Y2 yet: a finished song in RepriseOS returned to the Songs list instead of advancing to the next track, and RepriseOS confirmation dialogs moved their highlight with **Next** rather than the wheel.
