# How Iridium works, in plain language

This document explains the parts of Iridium that are unusual, and why they
are built the way they are. It is written for someone who owns the player, or
who has to maintain this code, and who has never read the source. It avoids
terms where a plain sentence will do, and it says clearly which parts are
finished and which are still being worked on.

The short version:

> The Y2 is an ordinary Linux music player. Iridium makes it run other
> players' software on top of Linux, gives all of those experiences one disk
> and one music library, and makes the USB port behave like an iPod's when a
> computer is connected.

Everything below is one of four tricks:

1. **Borrow the CPU, simulate the chips.** The iPod software runs as ordinary
   Linux programs; only its hardware is faked.
2. **One copy of the music, many views of it.** Nothing is duplicated. The
   library is an index plus a list of where each track really lives.
3. **A virtual disk built from files.** The guest sees a real FAT32 iPod disk;
   underneath, it is a folder and a text file.
4. **A port that can become several different devices.** Which one a computer
   sees depends on what is running and on one small settings file.

---

## 1. Three experiences, one player

Iridium boots into a menu (the *selector*) and starts exactly one of:

| Experience | What runs | Who draws the screen |
|---|---|---|
| iPod | the iPod's own software | the iPod front end |
| Rockbox, PodBox, RockPod | Rockbox firmware builds | the same front end |
| Reborn | the Y2's own music player | Reborn |
| Desktop | a small Linux desktop (LXDE-style) | the X server |

Only one runs at a time. That is deliberate, and it is the reason the rest of
this document can be simple: the panel, the buttons, the audio device and the
USB port each have exactly one owner at any moment. Switching experiences
stops the old owner and starts the new one.

The selector answers three questions for the rest of the system:

- **Which experience?** Written to `/data/podium/mode` (`ipod`, `rockbox`,
  `rockbox:<id>` for an extra Rockbox build).
- **Which identity?** What the computer should be told this player is
  (`/data/podium/usb-identity`, normally `auto`).
- **Is the drive free?** A guest or the desktop may be using the vPod disk;
  the USB daemon checks before it hands the drive to a computer.

`podium-conduit` is the selector. It starts last at boot, after Linux's own
services, so a failure in it still leaves a player you can reach over SSH.

---

## 2. The iPod compatibility layer

### 2.1 It is not an emulator

A normal emulator pretends to be a whole computer: it fetches every
instruction, decodes it, and runs it in software. That is slow, and it is not
what this project does.

Here, the iPod's software is a normal Linux process. Its ARM instructions are
executed **directly by the Y2's own CPU**, at full speed, because the Y2's CPU
is also an ARM. The only things that need help are:

- memory addresses that the iPod expects but Linux does not hand to a normal
  program;
- instructions a normal program is not allowed to run (interrupt control,
  processor-mode changes);
- hardware registers — timers, the disk controller, the screen chip, the
  volume chip.

The project calls this a *runtime* or a *paravirtualisation layer*. The program
that does it is `runner-y2`; the program that owns the screen and buttons and
starts it is `podium-emulator` (the *front end*).

### 2.2 The one expensive thing: a trap

Guest memory is mapped at the addresses the iPod uses, so reads and writes to
its own RAM cost nothing. But when the guest touches a hardware register, or
executes a privileged instruction, the CPU raises a fault. Linux turns that
fault into a signal, the runtime catches it, works out what the guest wanted,
fakes the hardware's answer, and lets the guest continue.

Each of those round trips is called a **trap**. On this board a trap costs
about 4.2 microseconds once the kernel is configured properly — and about
155 microseconds with the stock kernel command line, because `user_debug=31`
makes Linux write a full register dump to the kernel log for every fault. A
small kernel module (`y2_udebug.ko`, applied at every boot by
`S85user-debug`) turns that logging off. That single change is worth more than
any amount of optimisation inside the runtime, and it is why music playback
went from roughly one seventh of real time to real time.

The runtime also uses a small **just-in-time translator** for code right after
a trap and for the guest's exception vectors, which live at addresses Linux
will not map. Everything else runs natively.

### 2.3 What is simulated, and from where

Each simulated chip is a small C file in `firmware/runner/`. The rule they all
follow: **model the chip, never the guest**. Nothing checks "is this Rockbox or
the iPod software?" — both are machine code for the same hardware, so the same
models boot both.

| Guest sees | Model | Where its answers come from |
|---|---|---|
| Power chip (battery, charger) | `dev_i2c.c` | Linux's real battery in `/sys/class/power_supply/BAT0` |
| Buttons and click wheel | `dev_gpio.c`, wheel page | Linux input events, forwarded by the front end |
| Disk controller | `dev_ide.c` | the virtual disk in `vdisk.c` |
| Screen chip and its graphics coprocessor | `dev_bcm.c` | a small mailbox/display model that hands back surfaces |
| Timers, interrupt controller, DMA | `dev_soc.c`, `dev_dma.c` | deadlines that keep guest time at real time |
| Audio out | `dev_i2s.c` | a pipe that Linux plays with `aplay` |
| Backlight | `dev_backlight.c` | the panel's real backlight |
| USB device controller | `dev_arc.c` + `usb_bridge.c` | Linux's USB gadget (`/dev/raw-gadget`) |

The battery is a good example of the rule. Rockbox used to show a fixed 71%
and no charger, because the model had no input. Now `power_tick()` reads the
host battery and answers the guest's power-chip reads with it, so every guest
shows the same, true battery.

### 2.4 Two shortcuts that skip the hardware entirely

Not every guest access needs a simulated chip.

**Paravirtual stubs.** The iPod software masks and unmasks interrupts through
two tiny functions, thousands of times a second. Each of those was a trap. The
loader rewrites those two entries to point at native stubs in a host-only page
(`pv.c`), which edit a shadow copy of the processor's interrupt mask. Only two
rare cases still trap. This removed the hottest cost in the whole system.

**Whole-function hooks.** The same mechanism can replace a larger guest
function with a native one (`hle.c`). The copy routine the firmware calls from
571 places now runs as one host `memmove` when both ends are guest RAM. The
loader checks the first words of the guest function before patching, so a
different firmware build is never patched by mistake.

A lesson worth keeping: a shortcut only pays when it removes a whole function
call. Replacing one instruction inside a hot function made things *slower*,
because entering the native page stops the translator. That experiment is kept
in `pv.c` behind `PV_MASK` and is off.

### 2.5 Hooks into Linux, piece by piece

The layer is not a kernel driver and not a virtual machine. It is a set of
ordinary Linux facilities used carefully:

| Linux facility | What the layer uses it for |
|---|---|
| `mmap` of guest RAM | guest memory at the iPod's own addresses; page 0 gets an alias because Linux refuses to map address 0 |
| `memfd` (or `/dev/ashmem`) | RAM that can be saved and resumed as a snapshot |
| signals | the trap mechanism (`SIGSEGV` for device access, `SIGILL` for privileged instructions) |
| a named pipe of frames | the guest's screen, 320x240 RGB565, one message per frame |
| a pipe of raw PCM | the guest's audio, played by `aplay` on the Y2 or a Bluetooth sink |
| `/dev/input/event*` | real wheel and button presses, translated into the guest's key bytes |
| `/sys/class/power_supply` | the battery and charger values the power-chip model reports |
| `/dev/raw-gadget` (a small module) | handing the USB controller to the guest's own USB stack |
| files under `/data/podium` | the guest firmware, the disk, snapshots and settings |

Nothing here is a patch to the kernel. Every piece can be stopped and restarted
without rebooting the player.

### 2.6 The guest's disk is not a file on the card

This is the trick that makes the library possible (section 4), so it deserves
its own explanation.

The iPod software expects a disk: a partition table, a firmware partition, a
FAT32 volume with folders and files. Iridium gives it exactly that, but the
volume is **built in memory** by `vdisk.c` from two things:

1. a folder on the host (the iPod disk folder, holding the database and
   settings);
2. a **manifest** — a text file with one line per track:
   `path inside the volume`, a tab, `real file on the card`.

When the guest reads a sector of a music file, the runtime reads the real file
on the card at the right offset. When the guest reads the folder table, the
runtime composes it from the manifest. Nothing is copied, ever.

Two details that matter in daily use:

- The volume reports the card's real free space. Space that is used by other
  things on the card is marked as bad clusters, which is how a real disk with
  unreadable areas would look, so the guest's "free space" is honest.
- The volume itself is read-only. The guest's **writes** (its database, its
  settings) go into an in-memory overlay in `dev_ide.c`, which is saved with the
  memory snapshot. When the drive is a real partition and write-through is
  enabled, writes go to the disk instead.

That overlay is also why snapshots are safe to keep and unsafe to keep too
long. If something else wrote the drive while the guest was not running (a
sync, a USB disk session), the saved memory describes an older disk. The front
end therefore compares timestamps: a snapshot older than the drive is deleted
and the guest boots cold. A block device's inode mtime does not change when a
computer or the library builder writes through it, so the sync markers on
`/data` are compared too: `drive-in-use` for USB disk mode and
`vpod-sync.stamp` for a library write. `iridium-vpod` and the YouTube CLI
advance that stamp before writing; the library service advances it after a
real change, or after a failure that may have left a partial database. The
small folder disk has no block node at all; The small folder disk has no block node at all;
its generation is the nested `iPod_Control/iTunes/iTunesDB`, because writing
that file does not change the folder root's mtime. The log says `the drive or its library is newer
than the saved snapshot: cold boot`. That rule fixed "my library and settings
vanished after a reboot"; it also prevents a stale resume from taking the
guest's library and FAT state backwards after a sync.

### 2.7 Getting Iridium features into a guest with no Iridium code

The iPod software has no Wi-Fi, no Bluetooth and no idea that Linux exists.
Instead of patching menus into it, a small piece of guest-side code makes a
**hypercall**: a call the runtime recognises and forwards to the front end.
It opens the Wi-Fi/Bluetooth/audio menu, which the front end draws over the
paused guest while the music keeps playing.

Two forms exist, for the two kinds of guest:

- injected iPod code uses `svc 0x123456`, which the loader rewrites into the
  runtime's trap word;
- a Rockbox plugin runs natively and uses the trap word directly.

The request arrives as "event 4, page N" in the frame stream. Everything the
menu does then goes through `podium-radio-ctl`, a shell script over Linux's own
radio stack — so a fix to Wi-Fi handling never needs a guest firmware rebuild.

### 2.8 Where the layer stops

- It does not emulate a second CPU core in parallel; both guest cores are
  modelled on one host thread today.
- It does not provide the iPod's graphics coprocessor firmware. `dev_bcm.c`
  gives the answers the guest's driver waits for and accepts its display
  commands; the coprocessor itself does not run.
- It cannot satisfy Apple's authentication chip, so docks that demand it are
  refused rather than faked.

---

## 3. Graphics: 320x240 in, 480x360 out

There are two different pictures in this project, and it helps to keep them
apart.

**The panel is 480x360**, 32 bits per pixel — that is "360p" in the vertical
direction. The Iridium menu, the radio menu, the desktop and Reborn draw at
that size directly.

**The iPod software draws 320x240**, 16 bits per pixel (RGB565), because that
is the iPod Video's screen. Those frames arrive at the front end as messages on
a pipe, and have to be enlarged by exactly 1.5x to fill the panel.

### 3.1 The default: the CPU does the scaling

`scale_frame()` in `podium-emulator.c` builds two lookup tables once (which
source pixels feed each output column and row) and then produces 480x360
pixels with a bilinear blend. The panel exposes one scanout buffer
(`yres_virtual == yres`), so `FBIOPAN_DISPLAY` cannot show a second one. On a
real Y2 the emulator therefore composes each frame into a RAM shadow buffer,
waits for vertical blanking with `FBIO_WAITFORVSYNC`, and copies the whole
691,200-byte frame to `/dev/fb0` in one burst. Without that, the 15-18 ms
scaler writes race the ~65 Hz panel scan and a changing keyboard, list or
splash is seen half-drawn (the keyboard flicker in the 240p GUIs). If the
shadow allocation or the vsync ioctl fails, the emulator keeps the old
straight-to-framebuffer path and logs once; headless panels and host tests
never allocate the shadow. See `docs/evidence/2026-12-27-y2-compare/README.md`.

This is the default because it is the fastest path on this hardware, and
because it always works. It costs about 12.6 ms per frame and about 21.6 ms of
latency, plus up to one panel period of wait for the next vertical blank
before the copy (the presenter thread is separate from input). The shadow
copy is host-tested only; the visible result on the Y2 panel is not checked
yet.

### 3.2 The optional GPU path, and why it is not the default

The Y2 has a Mali-400 GPU (driver: Lima) and a separate MediaTek display
controller. `iridium-gpu.c` can use them:

1. open the Lima render node through GBM and create an EGL/GLES2 context;
2. upload the guest frame as a texture and draw one full-screen quad into a
   480x360 buffer — the GPU does the scaling;
3. get those pixels to the display controller and flip them with KMS.

The awkward part is step 3. On this board the display controller refuses to
import the GPU's buffer directly, and the GPU refuses to read pixels back from
the buffer that was meant to be shared. The path that actually works renders
into a texture, reads it back with `glReadPixels`, copies it into a plain
"dumb" scanout buffer, and flips that. The readback and copy cost more than the
scaling saved.

Measured on the player: **GPU 14.5 ms and 23.4 ms latency per frame, versus CPU
12.6 ms and 21.6 ms**. So the GPU path is real, tested, and slower. It is kept
behind `PODIUM_GPU=1` rather than deleted, because a future kernel or Mesa
version may allow zero-copy sharing, and then it becomes the better path
overnight. `PODIUM_GPU_FAIL=1` forces the fallback so the fallback can be
tested on purpose.

If the GPU path fails at any point it returns "no GPU" and the CPU scaler takes
over; there is no state in which a failed experiment leaves a black panel.

### 3.3 Frames never wait for the panel

The presenter runs on its own thread. If the panel is busy, the newest frame
replaces an older one that has not started yet, so a slow moment costs frames,
never latency. The same pipe carries small header-only messages for events
(a click, a volume change) so they stay in order with the frames.

---

## 4. Storage: where everything actually lives

### 4.1 The two halves of the card

The microSD card has two partitions:

1. **Y2Linux** (FAT32, label `Y2`, mounted at `/media/sd`). This is the
   ordinary shared area: music, IPSWs, the YouTube drop folder, the desktop's
   apps image, anything a computer sees over MTP.
2. **The vPod drive** (`/dev/mmcblk1p2`, partition type `0xda`). This is not a
   filesystem — it is a whole iPod disk, with its own partition table, a small
   firmware partition at sector 63, and a FAT32 volume starting 16 MB in that
   holds `iPod_Control`, the music and Rockbox's folders.

Internal storage (`/data`) is the recovery base: the guest firmware, snapshots,
the desktop's root, logs and settings. A system update never writes `/data`,
which is why it keeps the music library, the installed iPod software and the
desktop. A full first flash does rewrite `/data`; the package's preserve-data
scatter file exists so a reflash can keep it.

### 4.2 How Linux reaches inside the iPod disk

Linux cannot mount "partition 2 of a disk that lives inside partition 2 of the
card" by itself. `iridium-vpod` does it in three steps:

- read the volume's start offset from the little-endian sector number at byte
  470 of the drive's own partition table;
- point a **loop device** at the card, starting at that offset (`losetup -o`),
  read-only unless read-write was asked for;
- mount that loop device as `vfat`, with ownership and permissions chosen so
  the desktop user can read it.

That gives Reborn and the desktop a normal Linux folder (`/data/music/iPod`,
`.../media/iPod`) containing the iPod's music. It is the **same bytes** the
guest sees — no copy, no sync step.

Around that there is one hard rule: **only one writer at a time.** `mount`
takes the MTP share away first; `share` refuses while a guest runs or the drive
is on USB; the desktop and Reborn unmount when they exit. Two writers on one
FAT volume is how libraries get corrupted, so every entry point checks.

### 4.3 The MTP share and bind mounts

The MTP responder can serve one folder as "Internal Storage". While the
selector or Reborn is in front, the vPod volume is mounted at
`/media/internal/music` so a computer over MTP sees the iPod's music.

Other experiences reuse that same mount with a **bind mount** instead of
mounting the volume a second time. One loop device, one mount, several names —
which is exactly what you want when the underlying filesystem does not like
being opened twice.

### 4.4 Changing the size of each half

**Settings → Storage** lets the owner move the boundary between the two
partitions, 10% to 90% in 5% steps. This is not a reformat: `iridium-split`
and `iridium-fatmove` relocate a FAT32 volume in place.

The clever part is that a FAT32 file is defined by a *cluster number*, not by a
sector. When the volume start moves, every cluster gets a new number but stays
on the same physical sectors. So the tool rewrites the FATs, every directory
entry (including `.` and `..`), the root cluster, the boot sector and FSInfo,
and copies only the used clusters that would fall outside the new volume. That
means **growing the iPod side moves no music at all**, and shrinking it moves
only what sits in the part being taken away.

Each step is journaled in `/data/podium/split`; a failure makes the boot script
undo the steps already done. A plan whose files would not fit is refused before
anything is written.

### 4.5 The desktop is a filesystem image, not a folder

The desktop is an Alpine Linux root in one ext4 file, loop-mounted and entered
with a private mount namespace. It gets `/proc`, `/sys`, `/dev` and the card
bind-mounted in, and it shares nothing with the player's own root except the
kernel — so a broken desktop cannot break the player.

Its immutable bulk (`usr/share`, one large LLVM library) lives in the system
image and is bind-mounted in, because the first-flash data image has a size
ceiling. Programs too large for `/data` live in an ext4 image on the card
(`.iridium/apps.img`, mounted at `/opt/apps`).

### 4.6 First-boot seeding, and why it does not overwrite your files

A flash image carries a seed of `/data/podium`. It is installed **once per
image**, and it is checksum-aware: a default the owner never touched is
replaced by the new one, while a file they changed (their own iPod software) or
deleted (the `ssh_no` flag, to keep SSH on) is left alone. That is the same
promise a package manager makes for configuration files.

---

## 5. One music library, many views

This is the part that looks like magic and is actually bookkeeping.

### 5.1 The rule

**The music exists once**, as files on the card, normally `/media/sd/Music`.
Everything else is an index or a link to those files. Adding an album costs
its bytes once, no matter how many experiences can see it.

### 5.2 The pieces

| View | Made by | Who reads it |
|---|---|---|
| `iPod_Control/Music/Fnn/PODnnnn.ext` | `podium-library` | the iPod software and Rockbox, through the virtual disk |
| `iTunesDB` | `podium-library` | the iPod software, iTunes, libgpod-based apps |
| manifest (one line per track) | `podium-library` | the runtime, to serve the files without copying |
| tag tree `Artists/…`, `Genres/…` | `podium-library --views` | the desktop, file managers, any Linux app |
| `.rockbox` database | Rockbox's own scan | Rockbox and its builds |
| `Add-to-iPod` / `Import` | the owner | dropped files are ingested on the next start |

The iPod lays its music out as short names spread over 50 folders (`F00` to
`F49`, `POD0001.mp3`). Iridium keeps that shape because that is what the
iPod's database and sync tools expect, and because one folder with ten thousand
files is slow on FAT32.

The database always spells the ending of a track's path in lower case, because
the iPod software does not start `SONG.MP3`. The file keeps its name, and
`podium-library` matches paths without regard to case, as FAT does. This is
checked by host tests only, not yet on a Y2.

### 5.3 A drive a computer has synced

An iPod drive that iTunes, Finder, Apple Devices or a libgpod-based program has
synced already carries its own library: `iPod_Control/iTunes/iTunesDB` (version
`0x75` with header `0xf4` on a Classic), `iPod_Control/Artwork/ArtworkDB` with
its `.ithmb` pictures, `iPod_Control/Device/SysInfo`, `SysInfoExtended` and
`iPod_Control/iTunes/iTunesPrefs`. Those files belong to the owner's library,
not to vPod's generated one.

When vPod claims a folder as its store (`--store`, or the Mac app's **Change
Location**), the chosen folder is the iPod drive and vPod keeps its bookkeeping
in `.vpod-store` inside it. A native database, artwork, identity files and
`Play Counts` already on that drive stay where they are; an older
`.vpod-store/drive` location is still detected through the marker and keeps
working, with `store_adopt_native` copying the native files into that nested
drive and removing any stale manifest. `podium-library` recognizes a native
database and keeps it: songs dropped in `Import` or `Music` are merged into
the native database and signed with the drive's own `SysInfo` FireWire GUID (a
`--guid` from the host is only a fallback for a blank drive), while its
manifest lists only the drive's music tracks for the runtime. Artwork is
written or preserved on every ingest path, including imports merged into a
native database. `vdisk.c` maps the real `iPod_Control/Music`, `Games_RO`,
`Recordings`, `Notes` and `Reprise` paths into the guest's view, so the iPod
software, artwork and games see the same layout as on the hardware iPod.

A real iPod Classic in disk mode chosen as the drive uses that disk directly,
so vPod's changes land on the iPod's own disk; tests never write to a real
iPod and use synthetic drives instead. Pick a dedicated folder or card rather
than a Music library; `Import` and the bundled RepriseOS **Folder Sync**
extension add music, and iTunes Wi-Fi sync remains a plan
(`docs/plan/22-itunes-wifi-sync.md`), not a shipped path.

A freshly made vPod drive gets the same identity files before a computer sees
it: `podium-library` writes `Device/SysInfo`, `Device/SysInfoExtended` and
`iTunes/iTunesPrefs` (with disk use enabled) when they are missing or empty and
signs the generated database for that GUID. An older drive missing them is
repaired the next time its library is built or the guest starts.

### 5.4 Why no copy is needed

`podium-library` writes two things: the database, and the manifest. The
manifest maps each short name to the real file. `vdisk.c` then builds the FAT32
volume in memory from the disk folder plus those manifest lines, and reads file
data straight from the real file.

So the iPod sees `F12/POD0037.m4a` with the right size and date; the actual
bytes come from `/media/sd/Music/Some Album/07 Track.m4a`. Delete the manifest
and the music is still there. Delete a track and the next scan notices; it does
not need a rescan of every file's tags, because the scan's own signature (file
count, sizes, modification times) is stored and compared.

### 5.5 The tag tree is symlinks, deliberately

`--views` writes a tree of absolute **symlinks** — one per track, by artist and
by genre. A symlink costs a few bytes; the audio does not move. This tree lives
on `/data` (ext4), not on the card, because FAT32 has no symlinks. That is also
why every caller passes an explicit views directory instead of assuming one.

### 5.6 Giving each Rockbox build its own settings without copying it

Rockbox keeps its programs, themes and settings in `/.rockbox` and expects that
folder to be its own. Several builds on one disk would fight over it.

`rb_root.c` solves this at the block level. The disk holds `/.rockbox` for the
stock build and `/.rockbox-<id>` for each other one. While a build runs, the
runtime **swaps the two directory entries as they are read**: start cluster and
size only, leaving names and long-name entries untouched, so the directory
stays valid. Writes are swapped back on the way to the disk, so the disk itself
never changes. Rockbox thinks it owns `/.rockbox`; in reality it owns its own
folder and the stock files are safely in the other name.

On the Linux side a build is `/data/podium/rb/<id>`: its firmware, and a
`.rockbox` symlink to the drive's `/.rockbox-<id>` made by `podium-rbview up`
at boot (the stock build gets the same view at `rb/stock`). It is a link, not a
copy, so an edit through the view is the edit the build boots with, and a
build whose folder is missing is reported and left unlinked rather than shown
as an empty installation. `podium-drive path` reports the card's partition
only when the sectors really carry a FAT volume: a card laid out for a drive
but never formatted reports no drive instead of handing blank sectors to the
front end and to `iridium-rbroot`.

Two details keep three builds from leaking into each other. The clusters are
read from the disk on **every** swap rather than remembered from boot, so a
folder that moved while the guest was not looking is still mapped correctly.
And the drive is also shown to a computer over USB, where the same entry is
moved on the disk for the duration so the computer sees the build you chose
(`iridium-rbroot`). If that export is interrupted, the drive stays pointing at
the exported build's folder; the front end puts the drive's own mapping back
before any guest starts, and refuses to move the entry at all while a guest is
running, because a running guest remembers the old cluster and would write its
settings through it into the wrong folder.

### 5.7 The desktop-facing service

`iridium-library` is a small watcher that keeps the index fresh outside the
guest: it moves files dropped in `Import` into `iPod_Control/Music`, rebuilds
the database **in place** (paths preserved, nothing renamed), and refreshes the
tag views. It never runs while a guest is active — the guest owns the volume
then — and it takes a directory lock so two rebuilds cannot overlap.

### 5.8 About FUSE

The library does **not** use FUSE. FUSE is a way to write a filesystem in
userspace; here the virtual filesystem is built inside the runtime's disk
model, which is already userspace, so a second filesystem layer would only add
cost.

A FUSE kernel module is shipped in the player's module set for desktop storage
work, but the mechanisms this document describes are plain loop mounts, bind
mounts, symlinks and the manifest-backed virtual disk. If you are looking for
"filesystem magic", it is `vdisk.c` and `rb_root.c`, not FUSE.

---

## 6. USB: every way the port can behave

The Y2 has one USB port and one cable, and it can look like several different
devices. Which one a computer sees depends on three things: what is running,
whether a guest can answer, and what `/data/podium/usb-when-idle` says.

### 6.1 The modes

| Mode | The computer sees | How it is chosen | State today |
|---|---|---|---|
| **Guest's own USB** | the guest firmware's own device: Apple ids, its Mass Storage and Audio interfaces, its own sync screens | default while an iPod system runs and the bridge gets the controller | **Partial.** It enumerates as `05ac:1209 "iPod"` with the retail software's own descriptors, both mass-storage endpoints enable, and on 2026-12-04 a Mac listed the APM/HFS volume, mounted it, wrote and read back a file, and ejected it. A Finder/iTunes database sync and a large write are not verified. |
| **Linux iPod disk mode** | an iPod: Apple ids, the model's SCSI identity, one disk with the Checkpoint pages Apple hosts expect | `podium-usb ipod on`, or the automatic fallback when the guest does not answer | **Working.** This is the path used for syncing today. |
| **Two-disk mode** | two removable disks: `vPod Media` and `Y2Linux` | `podium-usb disk on` | **Working.** The second disk is exported only if the card is not busy; otherwise it is skipped safely and only the iPod disk appears. |
| **Plain disk** | a generic USB disk, for drag and drop | Rockbox's own USB, or `disk on` with Rockbox | Rockbox reaches its USB path; the screen it shows depends on the same bridge as the guest row. |
| **MTP + network** | the Y2's media device and a USB network link for SSH | the default when no guest runs | **Working.** |
| **Desktop disk export** | either of the two disk identities, while the desktop keeps running | `podium-usb desktop-disk on` / `desktop-ipod on` | Implemented; the desktop stays in front. |
| **iPod accessory (dock) / USB audio** | a dock head unit, or a USB sound card | would need the HID and UAC1 modules loaded | **Not done.** The modules are built but not loaded on the device. |
| **Kernel mass storage** | the same iPod disk, answered by the kernel instead of userspace | `PODIUM_MSC=kernel` or `/data/podium/usb-kernel-msc` | Fallback, kept for hosts that dislike the userspace responder. |

At the selector, `/data/podium/usb-when-idle` chooses `ipod` (default), `disk`
or `mtp` for a cable that arrives while nothing is running.

### 6.2 What makes a computer believe it is an iPod

Three things, and they have to agree:

1. **USB identity** — Apple's vendor id and the model's product id.
2. **The disk's SCSI identity** — the 8/16/4-byte vendor, product and revision
   string that `INQUIRY` returns (`Apple   iPod            1.62`).
3. **The volume's contents** — `iPod_Control/Device/SysInfo` names the model
   and capacity, and `iTunesDB` lists the library.

If those disagree, iTunes offers to restore the player instead of syncing it.
That is why there is a profile table in `podium-usb` (`video`, `video55`,
`photo`, `classic6`, `classic7`, `nano3/4/5`), with `auto` following whichever
guest is installed. The 5G and 5.5G share a product id, as do the 6G and 7G;
the difference is carried in the firmware revision string and in `SysInfo`.

### 6.3 The bridge: letting the guest be the device

Some hosts behave better when the iPod's *own* USB stack answers them, because
then the guest can show its own "Connected / Do not disconnect" screen and
handle its own eject.

The chain is:

```
guest firmware → simulated controller (dev_arc.c) → bridge (usb_bridge.c)
              → /dev/raw-gadget → the real USB controller → computer
```

The bridge deliberately does not understand the storage protocol. It forwards
control requests, bulk transfers and resets. If the guest does not answer
within a few seconds, the bridge stalls the request rather than inventing an
answer. If the guest never starts its USB, or the host resets the bus over and
over, `podium-usbd` tears the bridge down and falls back to Linux disk mode, so
a computer can always mount something.

Two subtle points that cost real debugging time:

- The simulated controller reports the cable **as soon as it is raised**,
  because that is how a device learns a host is present; waiting for the
  guest's "run" bit first was a deadlock.
- Each bulk-IN transfer descriptor segment is queued separately, cut at the
  end of a descriptor, a short packet or a zero-length packet. Merging them
  glued data to the command status word, which no host accepts.

### 6.4 The cable can lie about itself

The 30-pin connector has separate USB and FireWire power pins. The firmware
decides from those pins what is on the other end. An earlier power model
asserted FireWire power whenever external power appeared, so the iPod software
answered a Mac with "FireWire syncing is no longer supported" instead of
mounting. This board has no FireWire input, so that pin is now never asserted:
a charger reads as USB power with no host, and a computer reads as USB with a
host.

---

## 7. Tweaks, repair and updates

### 7.1 The Cydia-like part: word patches

A *tweak* is a folder or `.itweak` zip with a `manifest` and a `patches.txt`.
Each line of `patches.txt` is `address original replacement` — a 32-bit word in
the guest firmware to change, the value expected there, and the new value.

Three properties make this safe enough to keep on a player:

- **The original word is checked** before the patch is applied. A tweak written
  for another firmware build is refused instead of silently corrupting it.
- **Tweaks are composed, not baked in.** `iridium-tweaks` keeps the stock patch
  file untouched and writes a second file from it plus every enabled tweak. The
  front end prefers the composed file, so enabling or disabling a tweak never
  rewrites the guest image.
- **The store is local and unsigned.** There is no remote repository and no
  signing key yet. Archive members that are absolute paths or contain `..` are
  refused before extraction. Treat an installed tweak as trusted code you put
  there yourself.

### 7.2 Self-repair

`iridium-repair` keeps a snapshot of the platform's own binaries. At boot it
checks them and restores anything that has gone missing or been replaced. This
is why a deploy must run `iridium-repair snapshot` afterwards — otherwise the
next boot helpfully restores the old binary.

### 7.3 Updates

Updates come through Y2Linux's signed channel, republished with Iridium in it,
so a normal "Update Now" keeps Iridium instead of replacing it with stock
Y2Linux. `/data` is never written by an update. A new system is kept only if
Reborn starts and reports itself healthy on the first boot; otherwise the
previous system is restored.

---

## 8. What is actually verified, and what is not

Honest status, as of the current tree:

| Area | Verified | Not verified |
|---|---|---|
| iPod compatibility layer | both the iPod software and Rockbox boot to their menus; real-time audio measured on earlier builds; battery, wheel, backlight, snapshot/cold-boot rule exercised on the player | second core in parallel; 60 M instructions/s target |
| Guest's own USB | enumerates with Apple ids; the retail software's device and interfaces appear | a SCSI disk over that path, and a real Finder/iTunes sync |
| Linux disk mode | used for syncing; database parses with libgpod | a sync from a Mac with a non-`video` profile |
| One library, many views | manifest, tag tree, ingest and Rockbox root swap tested on a workstation | MTP exporting the tag tree rather than the card |
| Storage split | the FAT relocation tools have host tests on card images | a split on the player in this pass |
| Graphics | both paths measured on the player; CPU is faster | a zero-copy GPU path |
| Tweaks | compose/enable/verify logic tested | a remote, signed catalog |

The general shape: anything that is a mechanism is tested at its smallest
level; anything that needs a computer or a Mac on the other end of the cable is
still open.

---

## 9. Where to look in the code

| Question | File |
|---|---|
| Which experience runs, and how it is chosen | `firmware/poc/podium-conduit.c`, `podium-emulator.c` |
| Guest CPU, traps, snapshots | `firmware/runner/cpu.c`, `machine.c`, `privtrap.c` |
| A simulated chip | `firmware/runner/dev_*.c` |
| Interrupt-mask shortcuts and function hooks | `firmware/runner/pv.c`, `hle.c` |
| The virtual iPod disk | `firmware/runner/vdisk.c` |
| One `.rockbox` per build | `firmware/runner/rb_root.c` |
| The library index and manifest | `firmware/poc/podium-library.c` |
| Tag views and in-place sync | `firmware/poc/iridium-library` |
| Mounting the iPod volume in Linux | `firmware/poc/iridium-vpod` |
| Moving the partition boundary | `firmware/poc/iridium-split`, `iridium-fatmove.c` |
| USB modes and identities | `firmware/poc/podium-usb`, `podium-usbd`, `podium-msc.c` |
| The guest's own USB | `firmware/runner/dev_arc.c`, `usb_bridge.c` |
| Scaling and the optional GPU path | `firmware/poc/podium-emulator.c`, `iridium-gpu.c` |
| Tweaks and repair | `firmware/poc/iridium-tweaks`, `iridium-repair` |

For the measured numbers and the history of what was tried, see
`firmware/poc/README.md`, `docs/RUNTIME-HAL.md`, `docs/USB-SYNC.md` and
`docs/USB-BRIDGE.md`.
