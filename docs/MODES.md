# Device modes, boot selection and the host services behind them

The Y2 runs Y2Linux as its operating system. On top of it, exactly one
**foreground mode** owns the panel and the controls at a time:

| Mode | What the user sees | Who owns the panel |
|---|---|---|
| iPod | RepriseOS 2.0.5 on the iPod Classic 6G/7G | the iPod front end (`podium-emulator`) |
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

The iPod mode is the Classic guest: `podium-emulator` starts the S5L8702
machine and boots `guest/classic/reprise.bin`, so the row named iPod is the
6G/7G software, not the Video one. Rockbox still runs on the Video machine
(PP5022 cores, Broadcom video chip, disk, click wheel, codec, power chip)
that the same front end models; its image and its `.rockbox` folder on the
virtual disk are the only differences.

A player with no `guest/classic/reprise.bin` keeps the older Video selection,
so an existing Video-only install still boots instead of offering a row that
starts nothing. Every mode name that used to mean the Video software (`ipod`,
including a saved `/data/podium/mode` and a package built with `single=ipod`)
now resolves to the Classic guest whenever that image is present.

Performance target: at least the original hardware's speed. The last complete
measurement on a 9.3.42 image (single A7 core, Linux 6.18) reached:

- cold boot to the first iPod frame: 9 s;
- music playback: 172 KB/s of PCM against 176.4 KB/s real time over 20 s,
  0 bytes dropped, ALSA played 20.04 s in 20 s;
- idle CPU ≈ 1 %, playback ≈ 3 % of one core at the lowest clock.

Later profiling of the same runtime found the guest clock at about 43% of wall
time and 76-80 KB/s of PCM, so real-time playback is still open rather than a
property of every build. The 9.3.53 image has not been measured on hardware;
see `firmware/poc/README.md` ("Open: real time") for the per-trap costs.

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

Car stereos and docks talk to an iPod with the iPod Accessory Protocol. Over
USB the accessory is the host and the iPod is the device, so **the guest's own
USB stack answers it**: in the iAP dock connection the runtime's raw-gadget
bridge gives the guest the controller 1:1, and the guest presents its own
descriptors, mass storage and HID interfaces. The layer does not stand between
them.

The accessory conversation itself runs on the 30-pin connector's UART, which
the Y2 does not have. An adapted cable carries it (`docs/USB-ACCESS.md`), and
`podium-iap` relays the guest's UART model to that cable byte for byte. The
layer carries the frames and counts them; the protocol's commands and device
semantics stay with the guest and the accessory, because inventing them would
be a claim no dock here can verify.

What the layer does control is **which role the port presents**, chosen in
Iridium Quick Menu › USB connection and stored in `/data/podium/usb-present`:
computer, charger, iAP dock, iAP cable or USB sound card. Rockbox and its forks
are refused the iAP roles and the sound-card role, because they cannot drive
them; the menu says so instead of storing the choice. One owner at a time is
enforced by `podium-port` (section 12 and `docs/USB-ACCESS.md`).

Authentication-coprocessor checks required by newer head units cannot be
satisfied without Apple's chip; the guest reports the refusal itself, since it
is the device the head unit is talking to.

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
| USB network (`ecm.usb0`) | Linux's own presentation only | SSH and maintenance; removed from every iPod presentation, because no iPod carries a network adapter |
| MTP (`ffs.mtp`) | Linux's own presentation only | the whole microSD, and the vPod volume at Internal Storage while the selector mounts it; removed from every iPod presentation, because it is a second view of the same card |
| Userspace iPod / Mass Storage (`ffs.ipod` via `podium-msc`; kernel `mass_storage.vpod` fallback) | `podium-usb ipod on` / `disk on` | single-LUN Apple Checkpoint EVPD iPod Sync or two-LUN removable disk (`vPod Media` + `Y2Linux`), host eject detection |
| HID (`usb_f_hid.ko`) | module built, not yet loaded on the device | iPod accessory protocol for docks and head units |
| USB audio (`usb_f_uac1.ko`) | module built, not yet loaded on the device | audio out to a car or dock |

- `ffs.ipod` runs in userspace via `podium-msc` so Apple hosts receive Checkpoint EVPD pages (`0xC0`, `0xC2+`) alongside block storage (`PODIUM_MSC=kernel` or `/data/podium/usb-kernel-msc` restores kernel `mass_storage.<instance>`).
- HID and USB audio are not configured in the kernel. They are built as
  modules from the same kernel version and configuration
  (`firmware/poc/kmod/gadget/`), which this kernel accepts because module
  versioning and signing are off.
- While the drive is exported the iPod system is stopped: the computer and the
  guest must never write the same FAT file system at once. (When the **guest's**
  own USB stack holds the port it is the guest that serves the disk, so the
  computer sees `/.rockbox` for the running build and can edit it; see
  `docs/STORAGE.md`.)
- A presentation this build cannot offer never holds the port. `audio` needs
  the `uac1` gadget function; `podium-usbd` tries the role once, and when
  `podium-usb audio on` fails (the module is not in the image, or the kernel
  refuses it) it logs `no sound-card function on this build; presenting as a
  computer` and gives the port to the guest's bridge, so a running firmware
  still reaches the host. The owner's stored choice stays `audio`;
  `/run/podium-usb.audio-failed` records the session's answer.
- Adding or removing a function needs the gadget unbound and bound again, so
  the computer sees one disconnect and reconnect (about two seconds); the SSH
  link returns by itself.
- The disk presents the model its firmware belongs to (Video 5G/5.5G, Photo, Classic,
  nano) from `/data/podium/usb-identity` (`auto` tracks `/data/podium/guest/identity`);
  the table and the host-by-host behaviour are in `USB-SYNC.md`.
- `ssh_no` and `ssh_usb_no`, files on the card or in `/data/podium`, turn SSH
  off entirely or keep it on Wi-Fi only; the second leaves the USB port to the
  guest. `ssh_on` overrides both, and `ssh_no` wins over `wifi_ssh_guest`.
  The watcher applies them within about two seconds, without a conduit
  restart.
- SSH is two independent listeners: the platform's USB one and a Wi-Fi
  Dropbear bound to `wlan0`'s current address. While the guest runs its own
  USB stack (the raw-gadget bridge, retailOS or a Rockbox fork) and presents
  the iPod to a computer, the Wi-Fi listener keeps its address; only USB SSH
  goes away. It stays up during the guest when `wifi_ssh_guest` is present
  (an `--ssh-on` image carries it; Settings > Wi-Fi SSH in guest toggles it;
  `ssh_on` overrides the gate); without it the watcher holds the listener
  down, so a regular player is not reachable while a firmware runs.
- **Guest idle radio power link (`podium-powerlink`)**: the runner exports
  `/run/podium/guest-power` (`booting` until the guest first lights its panel
  or 60 s pass, `active`, `screen-off-playing`, `idle` after 60 s with
  backlight off and no audio DMA). `podium-powerlink` turns Wi-Fi and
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

## 11. Bluetooth, Wi-Fi and the audio output (Iridium Quick Menu)

The iPod software has no radios, so these are Linux functions with a Linux
menu, `podium-radio`, drawn on the panel over the guest while the guest keeps
running (music goes on playing). It opens:

- from any screen of either system: press **Menu and Select** together;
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

The host overlay is subordinate to the guest's hold switch. While the
firmware's hold switch is on, the front end drops every other guest key and
wheel input, lit or dark, and refuses the Quick Menu chord (Menu + Select),
the upscale chord (Left + Right + Play/Pause) and a menu request from an
injected hook. Power still toggles hold, and the volume screenshot chord
still works. The chord state is cleared while held, so unlocking with a
finger still on the wheel cannot complete a gesture started in a pocket.
Outside the chords, button presses and holds, Menu included, go to the guest;
the host does not take a held Menu to return to the selector. The Quick
Menu's **Advanced > Shut down iPod** row stops the guest and returns to the
selector, and Menu + Select opens the Quick Menu on the boot, restart, stopped
and error screens as well. While no running guest owns the panel, a Power
press that would turn hold on is ignored, so a lock pressed while the guest
boots cannot trap the boot screen.

**A paired audio device's keys are not the player's.** BlueZ publishes an
AVRCP node for a connected speaker or headset, and it carries that device's
media keys - including Back, which an iPod reads as Menu. The front ends open
the player's controls once, at start, and used to take *every* evdev node: a
Soundbox connecting its audio mid-song sent a Back, which the front end could
read as a host Menu gesture; the same node's Power could flick the hold
switch and leave the wheel inert. Both
`podium-emulator` and `podium-conduit` now skip a node on the Bluetooth bus
(or one named `(AVRCP)`, for a stack that reports it on a virtual bus) and log
that they did, so the speaker's buttons never reach the iPod
(`firmware/poc/iridium-inputs.h`).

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

Since the USB connection and the HLE accessories joined it, the menu is
**Iridium Quick Menu**. Its top page carries **Connect FM** / **Disconnect
FM** in one row: it attaches the virtual iPod Radio Remote, FM capabilities
and all, which is what makes a retail firmware add its own Radio menu; the
same row is on the USB connection page, with the tuned frequency beside it.
That page offers computer, charger, iAP dock, iAP cable and USB audio, and its
accessory rows present or withdraw the microphone and the radio the layer
feeds into the guest's line input. A choice a guest cannot drive is refused
with the reason, and a missing capture device or tuner shows in the row
instead of a switch that does nothing (`docs/USB-ACCESS.md`,
`docs/FM-RADIO.md`).

`PODIUM_RADIO_TEST=<dir> PODIUM_RADIO_CTL=<stand-in> PODIUM_RADIO_KEYS=<keys>`
runs the menu on a computer: it draws into PPM files and replays keys.

## 12. The vPod drive on the microSD card, and USB disk mode

The one USB port has one owner at a time. `podium-port` keeps that decision
(`/run/podium-usb.owner`) and both USB daemons ask it before binding, unbinding
or taking the controller; a guest session or a running bridge refuses Linux's
disk export, and a disk export refuses the guest. `podium-port linux-pause`
stops only the platform processes that would take the controller back and
`linux-resume` restarts only the ones it stopped. `docs/USB-ACCESS.md` §1 has
the details.

The iPod software and Rockbox run on one real iPod disk kept as a file in a
reserved place on the card, `/media/sd/.vpod/iPod.img` (`podium-drive`):
a partition table, the firmware partition and a FAT32 volume "IPOD" with
`iPod_Control` and Rockbox's `.rockbox`. `podium-usbd` makes it the first
time a card is in (half the card's free space; at most 4095 MB on a FAT32
card, whose files cannot be larger; or the size in MB written in
`vpod-drive-size.txt` on the card). The front end then boots the guest on
the drive with write-through, so what the guest writes is on the drive.

When a computer connects while a guest runs, the guest's own USB stack is
what the computer sees first: the runtime's raw-gadget bridge gives the
guest the controller, so the firmware presents its own iPod (the retail
software's `Connected` screen and its own SCSI answers, or Rockbox's own
disk) and the computer talks to the software whose library it is. If the
guest's stack never answers and the guest never drew a frame, Linux's disk
mode takes over with that system's identity: Apple's USB and SCSI identity
for the retail software (so iTunes syncs music, videos, podcasts and games),
Rockbox's own for a build (drag and drop). `/data/podium/usb-linux-disk`
forces Linux's disk mode immediately for a computer that cannot drive the
guest's stack. MTP is taken out of the USB device whenever the port presents
an iPod (it shows the same card), and so is the USB network, always: it is
Linux's SSH and no iPod presents one, so a computer must not find a network
adapter on an iPod's port. Ejecting the drive on the computer, or pulling the
cable, ends disk mode: the drive's FAT is checked, the snapshot is dropped,
and the guest starts cold (its library changed) and goes straight back into
the same system. `/data/podium/usb-auto-off` turns the automatic switch off;
`podium-usb` still switches by hand.

With no guest running, the selector follows `/data/podium/usb-when-idle`:
`ipod` (the default) exports the vPod drive as the player's iPod, so a
computer that plugs in at the menu mounts a real iPod volume without a
guest being started; `disk` presents the same disk as a plain USB disk, and
`mtp` leaves the platform's MTP and USB network on the port. Entering the
idle disk stops the selector (one writer on the FAT volume) and shows the
panel's `Connected` notice; the host's eject or a cable-out brings the
selector back. A `podium-usbd` started while that export is already on the
port adopts it rather than exporting a second time, so replacing the daemon
does not disturb the computer's mount.

## The vPod drive and MTP

When no iPod system runs and the idle presentation is `mtp` (or the desktop
or Reborn is in front), a computer gets MTP (the SD card) and, through the
desktop or Reborn, the player itself reaches the vPod drive, which the
selector mounts at the responder's "Internal Storage" path. The default idle
presentation is `ipod` instead: the vPod drive as a mass-storage iPod, which
needs no MTP helper on the computer and leaves the card to one client. With
MTP, `iridium-vpod share` can mount the drive at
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
