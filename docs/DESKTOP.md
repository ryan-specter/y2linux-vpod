# The Iridium desktop

Iridium offers three experiences on the Y2, one at a time: the iPod systems
(the iPod software and the Rockbox builds, run by the vPod runtime), Reborn
(the Y2's own music player) and the desktop described here. The Iridium menu
starts each one and comes back when it ends. Only one runs, so none of them
costs the others any CPU, memory or audio.

## What it is

A small LXDE-style desktop on the player's 480x360 panel:

- Xorg with the framebuffer driver on `/dev/fb0`, input through evdev;
- Openbox (window manager and session), PCManFM's desktop and file manager,
  LXTerminal, tint2 as the panel (launchers, windows, the time);
- Rhythmbox with libgpod, so the vPod drive is a syncable iPod;
- x11vnc, so the desktop can be used from a computer over Wi-Fi.

It is its own Alpine Linux (armv7, musl) root at `/data/iridium/desktop`, run
in a chroot. It shares nothing with Y2Linux's root except the kernel, so it
cannot break the player's own system, and it takes about 340 MB of the
internal storage (fast, and not the owner's SD card). The flash image carries
it inside the data image (`Y2DATA.img`), so it works at the first boot.

The first-flash data image has an 800 MiB ceiling, so the desktop's immutable
bulk does not live there: `usr/share/` and `usr/lib/libLLVM.so.22.1` are in
the system image at `/opt/iridium/desktop-ro`, and `iridium-desktop`
bind-mounts both into the desktop read-write before starting the session.
The rest of the desktop, `apk` and `neofetch` stay in `Y2DATA.img` at
`/data/iridium/desktop`; `usr/share` there is only empty mount targets. `apk`
can update either half through the bind mounts.

## Starting and leaving

Choose **Desktop** in the Iridium menu. The menu asks which account (when
there is more than one) and its password, typed with the wheel: the wheel
picks a character, Center adds it, Left deletes, Play switches abc / ABC /
123 / symbols, Right logs in, Menu cancels. The password is checked against
the desktop's own accounts. The first account is `iridium` with the password
`iridium` until it is changed in **Settings > Desktop password**.

The desktop ends, and the Iridium menu comes back, when the user

- holds Menu and Play together for 2 seconds,
- chooses Leave desktop (the desktop icon, the panel's last launcher, or the
  menu that holding Center opens), or
- logs out from the desktop menu.

`/usr/bin/iridium-desktop run USER` does the work: it binds `/proc`, `/sys`,
`/dev` and the SD card into the root, starts a system bus for the desktop,
mounts the vPod drive, starts the wheel pointer, Xorg, x11vnc (unless
`/data/iridium/vnc-off` exists) and the session, waits for the session to
end, and then stops every desktop process and releases every mount.

## The wheel and buttons as mouse and keyboard

`iridium-pointer` reads the Y2's buttons and drives a virtual mouse and a
virtual keyboard (uinput):

| Control | Action |
|---|---|
| Menu (ring, top) | pointer up |
| Play/Pause (ring, bottom) | pointer down |
| Previous/Left (ring, left) | pointer left |
| Next/Right (ring, right) | pointer right |
| Any of the four ring buttons | hold to speed up: 80 px/s at first, 480 px/s after 1.5 s |
| Touch wheel | scroll; a fast turn scrolls three steps |
| Center, press | left click |
| Center held, then a ring button | drag: the left button stays down until Center is let go |
| Center held still (0.6 s) | a menu by the pointer: Secondary click, Type here, Voice input, Leave desktop. The wheel chooses, Center takes, Menu closes |
| Menu + Play held 2 s | leave the desktop |

The ring around the wheel is a four-way pad for the pointer; the touch wheel
itself scrolls and never moves the pointer.

**Type here** (hold Center still, choose Type here in the menu, press Center)
raises the keyboard dock over the bottom of the screen. It slides up from
the bottom edge in eight frames. The dock is drawn natively at the screen's
own 480x360 in the OSOS Search tray style of the Iridium menu: a glossy
black bar, a white field with the text so far, a dark strip of keys and a
blue highlight on the chosen key. The wheel moves the highlight, Center
types the key into the focused window, Previous (Left) is Backspace, Next
(Right) is a space, and Play changes the set: abc, ABC, 123, then a keys
set (Enter, Tab, Esc, Del, Left, Right, Up, Down). Each character set ends
with space, delete and the Return glyph, as in the Iridium menu and the
Better Keyboard extension. Menu closes the keyboard.

The desktop session and its input helper draw at 480x360 with the desktop's
own fonts; they are not enlarged from the 240p canvas that the Iridium menus
use.

**Sound**: apps play through the Y2's own output (ALSA; Rhythmbox, for
example, plays the iPod drive's music). The speaker plays, or the
headphones while a plug is in the jack, or the output chosen in Music plays
on; the launcher opens the sound devices to the desktop's audio group for
the session.

The panel's first launcher is **Applications** (every installed app); the
last one, and the desktop icon, is **Leave desktop**.

Each step clicks (the Y2's vibration motor), as in the menu and the guests.

## The vPod drive as an iPod

The vPod drive is a whole iPod disk inside the SD card's second partition: its
own partition table, the firmware partition, and the FAT32 data volume
(partition 2, 16 MiB in) with `iPod_Control`. `iridium-vpod` mounts that
volume through a loop device (the module `loop.ko`, built for this kernel by
`firmware/poc/kmod/kernel/build-modules.sh`):

- in the desktop, read-write at `/media/iPod`, owned by the user, with a
  user-mountable fstab line so GIO gives it a volume. Rhythmbox's iPod
  support then lists it under Devices as an iPod and syncs it through
  libgpod; PCManFM shows it under Places with an eject button.
- in Reborn, read-only at `/data/music/iPod`, so Reborn's library includes
  the iPod's music.

No iPod system runs while either is mounted, and the volume is flushed and
released before the menu comes back, so it never has two writers.

## Remote use

With VNC on (Settings > Remote desktop), connect a VNC viewer to the player's
Wi-Fi address, port 5900, while the desktop runs. The password is shown in
Settings > VNC password (made at random the first time, stored in
`/data/iridium/vnc.pass`).

## Web browsers

- **NetSurf** (the panel's globe, and **Web** on the desktop): a few MB,
  quick on this ARMv7 player, in the desktop's root.
- **Firefox ESR** (**Firefox** on the desktop): the full browser, about
  250 MB, so it lives on the SD card's apps volume (see
  [STORAGE.md](STORAGE.md)). Install it with Iridium **Tools → Install
  Firefox** (Wi-Fi needed; `iridium-desktop install-firefox` makes the
  volume when it is missing). It uses about 280 MB of RAM. The flash image
  never carries it; until it is installed, the Firefox icon says how.
  The `iridium` account's profile and disk cache also live on that volume,
  at `/opt/apps/iridium-mozilla`; `~/.config/mozilla` and `~/.cache/mozilla`
  are links to it, so browsing does not consume the small `/data`
  partition. `iridium-desktop` creates the target directory whenever the
  apps volume mounts, so the links keep working on a freshly built image.

## Changing the desktop

The root is a normal Alpine system. From the desktop's LXTerminal, ordinary
`apk add PACKAGE`, `apk del PACKAGE` and `apk update` work: `/usr/bin/apk`
hands the request to a root-owned package-manager helper, and the sudoers rule
allows only `/sbin/apk`. `/data` is mounted `nosuid`, so the session places the
helper on its `/dev/shm` tmpfs rather than changing the player's mount flags.
`neofetch` is not in the v3.24 repositories (it is in `edge/testing`); the
current desktop image carries it, and a desktop started from an older image
installs it once from `edge/testing` when the network is available. The root
has about 70 MB free on `/data`. A large program can go on the apps
volume instead: add its `/usr/lib` folder name to `/opt/apps/.binds` and the
launcher binds `/opt/apps/<name>` over `/usr/lib/<name>` at every session.
Iridium's own settings for the session are in the root's `/etc/xdg`
(Openbox autostart and menu, tint2, PCManFM, libfm); the sources are in
`firmware/poc/desktop-overlay/`. The flash image's copy of the root comes
from a working player (`tar --numeric-owner` of `/data/iridium/desktop`,
then `firmware/make-flash-package.py --desktop-root TAR`); the build makes
every file outside the home folder owned by root.
