# Iridium preview: owner's guide

Iridium runs iPod Classic software on an Innioasis Y2. You do not need an Apple `.ipsw` file, a real iPod, or a separate Wi-Fi, Bluetooth, and FM radio firmware download; everything needed to run the player is already inside the preview package.

This is a preview release, and you are testing a brand new emulator. vPod is a new iPod classic emulator, and Iridium is the Linux distribution that runs it on the Innioasis Y2. The software is still in development and can have bugs. Read **What works, and what does not yet** at the bottom before you flash your daily player. Report an issue on [GitHub](https://github.com/ryan-specter/y2linux-vpod/issues/new), or join the [Discord](https://discord.gg/zHrT2zrcek) and send a message. For screenshots, architecture diagrams, and the current Y2 vs VM verification matrix, see [FEATURES-AND-PROGRESS.md](FEATURES-AND-PROGRESS.md).

## What you need

- An Innioasis Y2 and a USB-C data cable (a charge-only cable will not flash or sync)
- A microSD card (your iPod drive and music live on the card). Take it out of the player before you install; it goes in last
- A Windows, Mac, or Linux computer

## What to download

These are the iPod Classic firmwares available to install on an Innioasis Y2. The project is for running the firmware you choose. Download one of the six preview first-install zips:

| File | What it starts | Repository and preview tag |
| --- | --- | --- |
| `PodBox-*-first-flash.zip` | Fork at the top: boots straight into PodBox 26.12.19 | `y1-community/podbox-vpod`, `26.12.19` |
| `RockPod-*-first-flash.zip` | Fork: boots straight into RockPod 5.5 | `y1-community/rockpod-vpod`, `5.5` |
| `RepriseOS-*-first-flash.zip` | Recommended: boots straight into RepriseOS 0.5.5, with Apple's 2.0.5 base kept inside for on-device updates | `y1-community/repriseos-vpod`, `0.5.5` |
| `Rockbox-6G-*-first-flash.zip` | Recommended: boots straight into Rockbox 4.0 for the iPod Classic 6G, the most feature-complete and stable Rockbox port for the Y2 | `ryan-specter/Y2-Rockbox`, `4.0` |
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

**The card goes in last.** Take it out before you install. When the player has started, it asks for the card. Before you put it in, copy the files you want to keep off it: a new card is erased and divided in two.

- One part belongs to your iPod: music, films, photos and games.
- The other belongs to the player's own Linux system. The programs behind Rockbox plugins, RepriseOS extensions and Iridium's own extras are installed there, and it leaves room for later ones. It takes at least 8 GB on cards bigger than 16 GB, about 4 GB on a 16 GB card, and about 2 GB on cards of 8 GB or less.

The questions on the player are in English only for now. The iPod itself asks for its language when it starts for the first time, after the set-up.

**Date and time.** You can set the clock inside the firmware's own settings (Settings > Time & Date in Rockbox, PodBox and RockPod; Settings > General > Date & Time in RepriseOS and iPod classic). A new time sets the Y2 system clock, is saved to the player's hardware RTC, and network time corrects it again when the Y2 is online. You can set the time without Wi-Fi.

Start-up screens use a logo with a moving white segmented loading spinner (OS X / iPod classic style): the Iridium logo while Linux starts, the Apple logo while the emulator starts and when the guest starts. Screens that cannot animate show the logo with a centred "...". Text is shown only for errors.

What you see on first boot depends on the card in the slot:

- A blank or brand-new card triggers the card setup flow. Iridium asks for your name, suggests an iPod name you can edit, and lets you give your iPod its share of the card. Confirm **Erase and Restart** and leave the card inserted while the Y2 restarts, formats the drive as FAT32, and installs the iPod folders and RepriseOS extensions. When setup finishes, the Y2 starts the prepared guest directly; there is no separate computer-connection step. An iPod system then asks for its language, and its main menu opens.
- After the card is ready, Wi-Fi is optional. Select is **Choose a Network**. Menu is **Don't connect**. You can keep the firmware already on this Y2.
- If the player is online, it may offer a newer copy of the iPod software. Select is **Install**. Menu is **Use this version**. If a download fails, Select is **Try Again** and Menu is still **Use this version**.
- Onboarding always formats the card as FAT32, which works with Windows, Linux, macOS and all six firmware options. HFS+ is an experimental option for Mac-only iPod Classic or RepriseOS use: open **Settings > Developer** and choose **Erase as HFS+**. It erases all music and settings on the iPod drive. The default Developer erase row is simply **Erase**.
- A card that already has a vPod drive is left alone. Iridium detects the existing drive and keeps your music and settings without erasing the card.
- With the computer and phone apps, pick a **dedicated** vPod folder or card as the drive — not your Music library folder. The chosen folder is the iPod drive (vPod keeps its bookkeeping in `.vpod-store` inside it); older `.vpod-store/drive` locations keep working. Add music with **Import** or the bundled RepriseOS **Folder Sync** extension; iTunes Wi-Fi sync is planned, not shipped.
- With no card inserted, Iridium shows a notice asking for one and stays in its own menu until you put a card in.
- To run the first-start questions again later, open **Settings > Reset > Set up again**. That keeps the card, the music and the saved Wi-Fi. **Erase microSD Card** is the full wipe.

- Normal setup finishes by booting the prepared guest, so USB passthrough can sync straight away. If setup cannot start the guest yet, the fallback ready page reads: "Your iPod is ready. Click start to begin, then connect to your computer to add music, videos, photos, games (or whatever you like)". Alternative USB mode is the only path that asks you to connect to a computer for sync outside setup.

Your music, playlists, iPod name, theme, time zone, iPod preferences, RepriseOS extension settings, and Rockbox config and EQ files travel on the microSD card. If you re-flash your Y2 or swap cards, Iridium picks up that card's profile without asking to erase it. Saved Wi-Fi networks and Bluetooth pairings also travel on the card in an encrypted keychain tied to your Y2; on the same Y2 they come back automatically, while moving a card to a different Y2 requires re-entering Wi-Fi and pairing Bluetooth again.

## Controls and the Quick Menu

The wheel scrolls, **Select/OK** selects, and **Menu/Back** goes back. To turn the Y2 on from off, hold **Power** down for at least 1.5 seconds (about two seconds in practice). The player starts while Power is still down or when you release it after that hold; a short tap does not start it. The Y2 does not have a separate Hold switch: a short press of **Power** does the same job as the iPod's Hold switch. On a lit screen, one short press turns Hold on or off. While Hold is on, the wheel and front buttons are ignored (pocket-safe), while holding **Power** for 0.5 seconds opens the Quick Menu with an **Unlock** row at the top (if you opted out, **Menu/Back + Select/OK** stays ignored while Hold is on). Music keeps playing. Press **Power** again to unlock. On a dark screen, **Power** only wakes the screen and does not change Hold; if Hold was on, press **Power** once to wake the screen and again to unlock. The screen still turns off after the player's own idle timeout. Hold **Power** for about 10 seconds to restart the Y2 if it stops answering, then hold **Power** again for about two seconds to start it.

Hold **Power** for 0.5 seconds (with or without releasing) at any time, on any screen, on any firmware (iPod classic, RepriseOS, Rockbox, PodBox or RockPod) to open the **Quick Menu** (default on; opt out in **Quick Menu > Advanced > Hold Power for Quick Menu** to restore **Menu/Back + Select/OK**). When opened while Hold is on, an **Unlock** row appears at the top. The Quick Menu holds: **FM Radio** (**Off**, **On** native Radio screen, **Alt** Classic Radio player, and **Online Station Info**; requires 3.5 mm headphones as the antenna), USB, Wi-Fi, Bluetooth, Audio Output, Wireless Audio (AirPlay, DLNA, and Cast), YouTube Music, **Get More**, **Restart iPod**, **Shut Down iPod**, **Power Off Y2**, and **Advanced** (Upscaling, Image enhancement, Video playback on Linux, Hold Power for Quick Menu, and Development). Iridium's desktop settings also have a **Video** tab with the same playback choice. Bluetooth, Wi-Fi and Audio Output settings are always in that menu. The Rockbox Bluetooth and Wi-Fi add-ons are a work in progress; the Quick Menu still works there.

Press **Prev + Next + Play/Pause** at any time to switch between crisp 1:1 native 240p (centered) and full-screen 360p scaling.

## Adding music

### Syncing from a computer

While an iPod system is running, the USB port belongs to the iPod. Plug the Y2 into a Mac (Finder or Apple Music), a Windows PC (iTunes or Apple Devices), or Linux (Rhythmbox, or a file manager for Rockbox). Your computer sees an iPod Classic. Sync your library, then eject it on the computer before unplugging the cable.

Two USB modes live under **Quick Menu > USB** (and **Settings > vPod Drive > USB**):

- **Default** (passthrough) keeps the iPod running and lets the iPod software talk to your computer directly.
- **Alternative** asks the iPod **Charge** or **Sync** when a computer is connected, then on Sync pauses the iPod and lets Iridium present the same iPod drive and serial number from Linux instead, always mounted as a disk. Switch to this if a computer has trouble mounting or syncing in Default mode. RepriseOS shows the prompt through its bundled USB extension; on Rockbox, open **Plugins > Applications > USB Connect** before you plug in. A guest without the prompt enters disk mode by itself after a short wait.

If you already ejected the player or the computer missed the cable, choose **Connect now** in that same menu to reconnect without unplugging.

### YouTube Music

Open **YouTube Music** from the Quick Menu, Iridium's **Get More**, or RepriseOS's **Extras > YouTube Music**. Sign in once by going to `google.com/device` on your phone or computer and entering the code shown on the Y2. That sign-in is shared across Iridium and RepriseOS (and Rockbox once its plugins are included).

YouTube Music downloads songs onto your iPod drive rather than streaming. The player shows how much has arrived, and the songs are in your library with their covers after it adds them to Music. Liked Music doesn't show every song you liked yet, and **Update Library** can lose covers. [What works so far](https://ryan-specter.github.io/y2linux-vpod/progress/) says when that changes.

### Get More

Open **Quick Menu > Get More** while an iPod system is running to browse **Click-wheel Games**, **RepriseOS Games**, **Apps**, and **Extensions** from the same catalog as Iridium's Get More and RepriseOS's **Get More...**. RepriseOS extensions and homebrew apps and games come from the RepriseOS catalogs that the RepriseOS Installer desktop app reads. Click-wheel game zips come from `ryan-specter/y2linux-vpod`, with `y1-community/y2linux-vpod` as the fallback. Our own extensions (Wi-Fi, Bluetooth, YouTube Music, Credits, Power Off, Get More..., Update RepriseOS, ExtDiag, Voice Memos, Better Keyboard, FM Radio, USB Sync & Charge) are packaged in `repriseOS-extensions/packages/` in `ryan-specter/y2linux-vpod`, mirrored to `y1-community/y2linux-vpod`, and embedded in every first-install zip under `/data/podium/own-extensions/` so they work offline. An extension can also carry a Linux payload (a tar of rootfs programs, scripts or dependencies); YouTube Music carries its helper programs this way, and they are restored after a rootfs update. Rockbox add-ons are installed into every `.rockbox` and `.rockbox-*` profile on the card and in the internal disk copy; they include **USB Connect**, the Rockbox Charge or Connect prompt for Alternative USB mode. Select an item to read its version, author, description, size, and requirements on the info screen, then confirm **Install**, **Update** or **Remove**. Downloads show progress, and when you leave Extras with something staged the Quick Menu offers one **Restart** to apply it. Installed state is cached on the card at start, so a fresh boot or reset card shows the right Installed or Update badges.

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

## Films

- **Rockbox and RockPod** play MPEG films (`.mpg`, 320x240) smoothly on the Y2, with picture and sound. PodBox comes without a film player.
- **RepriseOS** opens a film, but the picture stutters, and jumping to another place goes wrong.
- **Jumping inside a film** is not confirmed on a player yet, in any firmware.

## What works, and what does not yet

[What works so far](https://ryan-specter.github.io/y2linux-vpod/progress/) has one line for every feature, with the day it was last tried on a player and how we know. The list is long, so here is the short form of 26 December 2026.

**Used on a real Y2:** RepriseOS and Rockbox start, music plays with the equalizer, iTunes and Finder sync, YouTube Music brings songs and whole playlists into RepriseOS, Iridium and Rockbox, Cover Flow, the on-screen keyboard, Get More, and click-wheel games.

**Known problems:**

- Bluetooth doesn't always switch on or find earphones.
- Rockbox, PodBox and RockPod can restart over and over while a computer is on the cable. A repair is built and has not been tried with a cable yet.
- After Spore Origins or Asphalt 4 the music can sound like static. **Quick Menu > Restart iPod** brings it back.
- The iPod asks for its language again after some restarts.
- **Folder Sync** is bundled and enabled by default in RepriseOS again; report a card or folder where it still fails. **Alternative** USB mode does not work reliably.
- Rockbox builds before r15 kept a second copy of `/Music` in `.iridium-originals/`, so Rockbox's database showed every song twice. This build removes those copies without touching `/Music`; after updating, run **Database > Update Now**.
- The Y2's own speaker stays silent. Use earphones.

**Reported and fixed on a computer only:** syncing RepriseOS or iPod classic with iTunes for Windows (the Store version) can lose songs downloaded on the player from the Music list (owner report, 27 December 2026; four songs). The library now merges player downloads into the Windows database layout and fails safely instead of losing them. This has not been tried on a Windows PC yet.

**Nobody has reported it yet:** a card in Mac format (HFS+), anything with Linux on the computer, moving a card between two players, and Wireless Audio.
