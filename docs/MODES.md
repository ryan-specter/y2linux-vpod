# Device modes, boot selection and the host services behind them

The Y2 runs Y2Linux as its operating system. On top of it, exactly one
**foreground mode** owns the panel and the controls at a time:

| Mode | What the user sees | Who owns the panel |
|---|---|---|
| iPod | Apple's iPod Video software (retailOS 1.3, 5.5G) | the iPod front end (`podium-emulator`) |
| Rockbox | Rockbox for the iPod Video, in the same runtime | the iPod front end |
| Desktop | An X11 session (LXDE) or the pocket launcher | the X server |

Y2Linux services (power, storage, USB, Bluetooth, Wi-Fi, audio) run in every
mode. Modes never share the display: switching modes stops the owner and
starts the next one, so two sessions can never fight over DRM master or the
input devices.

## 1. Boot selector

The conduit (`podium-conduit`) is the first program that draws after
Y2Linux's platform services are up. It replaces the boot splash with a status
screen, then a selector:

```
  PODIUM                           status lines while services start:
  ─────────────────────────         "Starting storage…", "microSD ready",
  ▶ iPod                            "Battery 91 % charging"
    Rockbox
    Linux Desktop                   wheel moves, Center selects;
    Linux Console                   no input for 3 s → last used mode
```

- The last choice is remembered in `/data/podium/mode`.
- Holding Menu while the selector is up always shows it (no timeout), so a
  broken mode can never trap the device.
- A mode that exits returns to the selector.

## 2. iPod and Rockbox modes

Both run in the guest runtime, which already models the iPod Video hardware
(PP5022 cores, Broadcom video chip, disk, click wheel, codec, power chip).
Rockbox's iPod Video build is a firmware image for the same hardware, so the
runtime boots it the way it boots retailOS; only the image and the disk
contents differ. Rockbox keeps its own `.rockbox` folder on the virtual disk
and reads the same music from the microSD through the manifest.

Performance target: at least the original hardware's speed. Measured on the Y2
today (single A7 core, Linux 6.18):

- cold boot to the first iPod frame: 9 s;
- music playback: 172 KB/s of PCM against 176.4 KB/s real time over 20 s,
  0 bytes dropped, ALSA played 20.04 s in 20 s;
- idle CPU ≈ 1 %, playback ≈ 3 % of one core at the lowest clock.

Remaining overhead and the order it is removed in:

1. The kernel command line's `user_debug=31` turns every guest trap into a
   kernel log record (~150 µs per trap). Removing it is a one-line boot image
   change (`firmware/poc/patch-boot-cmdline.py`) flashed through boot ROM.
2. Load-time paravirtualisation of inline interrupt-mask sequences and the
   exception vectors (see `RUNTIME-HAL.md` §3), so the hottest traps become
   function calls.
3. Ahead-of-time translation: the loader translates the guest image's hot
   code once at load time and caches the result on `/data`, so translated
   blocks are ready before first use instead of being built on demand.
4. A second host thread for the iPod's second core, so both guest cores run
   in parallel on the Y2's four cores.
5. The guest sees the iPod's 64 MB; larger guest memory is possible only where
   the firmware sizes its heap from the hardware revision it reads, which is
   recorded but unproven.

## 3. Desktop mode

The desktop lives on the microSD card so the internal storage stays the
recovery base:

- `/media/sd/podium-linux/rootfs.img`: an ext4 image holding a Debian
  armhf root file system (X.Org with the modesetting driver, LXDE, a terminal,
  a file manager, Bluetooth and network GUIs). It is loop-mounted and entered
  with a private mount namespace; Y2Linux's own services keep running.
- Self-repair: the image is checked (`e2fsck -p`) before every start; a
  failed check offers "Repair" (full check) or "Reset desktop" (restore the
  pristine image kept beside it) on the selector.
- Display: X runs on the 480x360 panel at 72 dpi (75 % of the 96 dpi default),
  so applications lay out for more space.
- Input: a small mapper turns the click wheel into a mouse wheel (detent =
  one scroll step, uinput), Center into a left click and Menu into Escape;
  Bluetooth keyboards and mice pair through BlueZ and appear to X directly.
- The pocket launcher: a full-screen, wheel-driven list of installed
  `.desktop` applications that starts each one under a bare X session
  without a window manager, for users who do not want LXDE.

## 4. Docking: acting as an iPod over USB

Car stereos and docks talk to an iPod with the iPod Accessory Protocol.
Over USB the accessory is the host and the iPod is the device. Y2Linux's USB
gadget (configfs, already used for networking and MTP) can present the Y2 as
an iPod:

- a HID function carrying iAP1 packets (and the iAP2 link layer where the
  head unit asks for it);
- a USB Audio Class 1 function streaming 44.1 kHz stereo, fed from the same
  PCM the iPod mode plays;
- the device descriptor and identity of an iPod Video.

A host-side service, `podium-iap`, answers the accessory: identification,
lingo negotiation, track and playlist browsing (from the iPod library the
Y2 already builds), playback control (forwarded to the running guest as the
same wheel and button commands the front end sends) and now-playing data.
Docking is selected per connection: when a head unit enumerates the gadget,
`podium-iap` takes over the USB function set; when a computer connects,
networking and MTP stay as they are. Authentication-coprocessor checks
required by newer head units cannot be satisfied without Apple's chip; the
service supports head units that accept unauthenticated iAP1 and reports the
refusal otherwise.

## 5. Extensibility of the iPod software

Additions to the iPod menus (Bluetooth, Wi-Fi, docking settings) are hooks
in the guest image that call **host services** through a reserved trap
(a hypercall). The services are independent of the firmware version: the
5.5G image uses them now, and a future iPod Classic 2.0.5 image can use the
same services with its own hook table. Hook sites found so far are listed in
`RUNTIME-HAL.md` §4.1.

## 6. Build order

1. Selector and status screen in the conduit; mode file; iPod mode as today.
2. Rockbox mode (image, `.rockbox` folder, selector entry).
3. Boot image without `user_debug=31` (needs a boot-ROM flash by the owner).
4. Desktop: SD root image builder, X + wheel mapper, launcher, repair path.
5. Docking: gadget function set and `podium-iap`.
6. Menu hooks for Bluetooth and Wi-Fi.
7. Runtime: paravirtualisation, ahead-of-time translation, second core thread.


## 7. USB: what the computer sees

One composite USB gadget (configfs gadget `y2`) carries every function, so
modes add or remove functions instead of replacing the link:

| Function | Status | Purpose |
|---|---|---|
| USB network (`ecm.usb0`) | always on | SSH and maintenance; stays up in every mode |
| MTP (`ffs.mtp`) | always on | the Y2's internal music partition and the whole microSD (where the music library lives) |
| Userspace iPod / Mass Storage (`ffs.ipod` via `podium-msc`; kernel `mass_storage.vpod` fallback) | `podium-usb ipod on` / `disk on` | single-LUN Apple Checkpoint EVPD iPod Sync or two-LUN removable disk (`vPod Media` + `Y2Linux`), host eject detection |
| HID (`usb_f_hid.ko`) | module built, not yet loaded on the device | iPod accessory protocol for docks and head units |
| USB audio (`usb_f_uac1.ko`) | module built, not yet loaded on the device | audio out to a car or dock |

- `ffs.ipod` runs in userspace via `podium-msc` so Apple hosts receive Checkpoint EVPD pages (`0xC0`, `0xC2+`) alongside block storage (`PODIUM_MSC=kernel` or `/data/podium/usb-kernel-msc` restores kernel `mass_storage.<instance>`).
- HID and USB audio are not configured in the kernel. They are built as
  modules from the same kernel version and configuration
  (`firmware/poc/kmod/gadget/`), which this kernel accepts because module
  versioning and signing are off.
- While the drive is exported the iPod system is stopped: the computer and the
  guest must never write the same FAT file system at once.
- Adding or removing a function needs the gadget unbound and bound again, so
  the computer sees one disconnect and reconnect (about two seconds); the SSH
  link returns by itself.
- The disk presents the model its firmware belongs to (Video 5G/5.5G, Photo, Classic,
  nano) from `/data/podium/usb-identity` (`auto` tracks `/data/podium/guest/identity`);
  the table and the host-by-host behaviour are in `USB-SYNC.md`.
- `ssh_no` and `ssh_usb_no`, files on the card or in `/data/podium`, turn SSH
  off entirely or keep it on Wi-Fi only; the second leaves the USB port to the
  guest. Both take effect at the next conduit start.
- **Guest idle radio power link (`podium-powerlink`)**: the runner exports
  `/run/podium/guest-power` (`active`, `screen-off-playing`, `idle` after 60 s
  with backlight off and no audio DMA). `podium-powerlink` turns Wi-Fi and
  Bluetooth off on `idle` via `y2-radio` and restores them when active or when
  the guest exits, while backing off automatically whenever `/data/podium/powerlink-off`
  exists, an established TCP session is open on port 22 or 7420, or a Bluetooth
  audio sink is connected.

## 8. Trap cost and user_debug

The guest enters the runtime through signals (faults and undefined
instructions). The boot image's `user_debug=31` makes the kernel write a full
report for each, which made one entry cost about 155 us. `y2_udebug.ko`
(`firmware/poc/kmod/y2_udebug/`) sets `user_debug` to 0 until the next boot;
`S85user-debug` applies it at every boot. Measured: 155 us to 4.2 us per
entry, and Rockbox playback went from about one seventh of real time to real
time guest speed.

## 9. Installing without a computer link: the microSD update package

`python3 firmware/install-vpod.py --ipsw <ipsw> --rockbox <zip> --bundle vpod-update.tar`
writes everything the SSH installer would copy as one package, with a
SHA256SUMS list inside. Copy it to the player's microSD card as
`vpod-update.tar` (over MTP or with a card reader) and restart the player.
At start, S90conduit runs `podium-update`: it unpacks the package on /data,
checks every file, and only then copies the tree into place. The package is
renamed `vpod-update.done` (or `.failed`, with nothing changed), and
`vpod-update.log` on the card says what happened. The package holds files
made from the owner's own IPSW and is not for redistribution.

The first install of this hook still needs the SSH installer (or an updated
system image), because the hook lives in S90conduit itself.

## 10. Flashable package (SP Flash Tool, Updater CE, mtkclient)

`python3 firmware/make-flash-package.py --release <unpacked Y2Linux first-install folder> --ipsw <ipsw> --rockbox <zip> --out <dir>`
copies the release and adds the vPod to its system image (Y2ROOT.img, the
ANDROID partition) with debugfs: the podium programs, S90conduit,
S85user-debug, and the guest files under /usr/share/podium/seed, which
S90conduit copies to /data/podium at the first start (once per build, by
STAMP). The stock interface's start script becomes /etc/init.d/reborn.disabled. All other
images are the release's own. The builder refuses a release whose scatter
files download anything but BOOTIMG, RECOVERY, ANDROID and USRDATA, checks
the image with e2fsck, and updates manifest.json and SHA256SUMS.

The folder loads in SP Flash Tool (Download Only; the preserve-data scatter
keeps /data), the zip is for Updater CE, and flash-mtkclient.py writes the
same images with mtkclient at native EMMC_USER offsets (scatter address
minus 8912896), after reading each target to confirm it holds a boot image
or an ext4 file system. A Y2Linux update over Wi-Fi replaces the system
image and removes the vPod.

## 11. Bluetooth, Wi-Fi and the audio output (the radio menu)

The iPod software has no radios, so these are Linux functions with a Linux
menu, `podium-radio`, drawn on the panel over the guest while the guest keeps
running (music goes on playing). It opens:

- from any screen of either system: hold **Left and Right** together;
- from Rockbox: Plugins ▸ Applications ▸ `wireless`, `bluetooth` or `wi-fi`;
- from the iPod software: a Settings row is planned (see RUNTIME-HAL.md §4.1;
  the row-select hook still needs tracing on the device).

The guest side is one hypercall: semihosting operation 0x100 with the page in
r1 (0 top, 1 Bluetooth, 2 Wi-Fi). Injected iPod code uses `svc 0x123456`,
which the loader turns into the runtime's trap word; a Rockbox plugin runs
natively and uses that trap word, `0xe7f600f5`, directly
(`firmware/poc/rockbox_plugins.py` writes the three plugins with the header
of a plugin from the same Rockbox build). The runtime passes the request to
the front end as frame-stream event 4, and the front end starts the menu,
stops drawing guest frames and forwarding keys, and redraws the guest when
the menu closes.

Every action goes through `podium-radio-ctl`, a shell script over Y2Linux's
own radio stack (y2-radio, BlueZ, BlueALSA, wpa_supplicant on wlan0 with
`/data/network/wpa_supplicant.conf`), so it can be corrected on the player
without rebuilding the menu:

- **Bluetooth**: switch, search (only devices that play audio are listed
  when found; paired ones always are), connect (pairs, trusts, connects,
  remembers the device as Y2Linux's preferred audio device so its radio
  daemon reconnects it at power-on), disconnect, forget.
- **Wi-Fi**: switch, current network and address, search, join (a password
  is typed with the wheel: Select adds the character, Left deletes, Right
  jumps a block, Play finishes; the key is derived with wpa_passphrase and
  the password never appears in a process list), saved networks, forget.
- **Music plays on**: this player, or the connected Bluetooth device.

The audio output is the file `/data/podium/audio-route` (an ALSA PCM name,
`bluealsa:DEV=<address>,PROFILE=a2dp` for headphones; absent = the Y2's
output). The front end keeps the read end of the guest's audio pipe and
starts a new player on it when the route changes, so switching costs the
guest nothing; samples written during the switch are dropped. If the
headphones go away, playback moves to the Y2's own output and the
headphones are tried again every 10 s.

`PODIUM_RADIO_TEST=<dir> PODIUM_RADIO_CTL=<stand-in> PODIUM_RADIO_KEYS=<keys>`
runs the menu on a computer: it draws into PPM files and replays keys.

## 12. The vPod drive on the microSD card, and USB disk mode

The iPod software and Rockbox run on one real iPod disk kept as a file in a
reserved place on the card, `/media/sd/.vpod/iPod.img` (`podium-drive`):
a partition table, the firmware partition and a FAT32 volume "IPOD" with
`iPod_Control` and Rockbox's `.rockbox`. `podium-usbd` makes it the first
time a card is in (half the card's free space; at most 4095 MB on a FAT32
card, whose files cannot be larger; or the size in MB written in
`vpod-drive-size.txt` on the card). The front end then boots the guest on
the drive with write-through, so what the guest writes is on the drive.

When a computer connects while a guest runs, `podium-usbd` stops the guest
and gives the computer the drive: with the iPod software as an iPod Video
(Apple's USB ids 05ac:1209 and SCSI identity, so iTunes syncs music, videos,
podcasts and games), with Rockbox as a plain USB disk (drag and drop). MTP
is taken out of the USB device meanwhile (it shows the same card), and so
is the USB network unless `/data/podium/usb-keep-network` exists
(development; packages built with `--keep-usb-network` set it). The panel
says it is connected. Ejecting the drive on the computer, or pulling the
cable, ends disk mode: the drive's FAT is checked, the guest starts cold
(its library changed) and goes straight back into the same system.
`/data/podium/usb-auto-off` turns the automatic switch off; `podium-usb`
still switches by hand.

## The vPod drive and MTP

When no iPod system runs, a computer gets MTP (the SD card) and, through
the desktop or Reborn, the player itself reaches the vPod drive. The vPod
drive is not an MTP storage yet. `iridium-vpod share` can mount it at
`/media/internal/music`, the path of the MTP responder's "Internal Storage",
but the responder (umtprd 1.9.1, configured by the platform in
`/run/y2/umtprd.conf`) reads its storages only when it starts: that storage
is declared `notmounted`, and its runtime `-cmd:mount:` command travels over
System V message queues, which this kernel does not have (`CONFIG_SYSVIPC`
is off). Restarting the responder closes its FunctionFS and takes the whole
USB gadget down, which the project rules forbid. A mount inside the SD
card's tree is not a way round it: the responder then drops the whole SD
card storage (seen 2026-12-01). Either a kernel with System V IPC (a boot
image change) or a platform-approved responder restart at boot, with the
share mounted first, would enable it. Until then the computer reaches the
vPod drive as an iPod (disk mode with the iPod's identity) while an iPod
system runs, which is what iTunes and libgpod sync.
