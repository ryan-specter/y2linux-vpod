# The USB port: one owner, and what each guest is shown

The Y2 has one USB device controller and one port. Four things want it: Linux's
composite gadget (MTP and the USB network), Linux's own export of the vPod disk,
the vPod guest's own USB stack, and the Linux-side stand-in roles (a sound card,
a charge-only port). Two of them acting at once produce the failures this
project kept meeting: a computer that sees half a gadget, a controller that
answers `EBUSY`, or one FAT volume with two writers.

## 1. One owner at a time

`podium-port` is the only place that decides. Its state is one small file so a
shell script, the daemon and the menu agree without sharing memory:

```text
/run/podium-usb.owner     owner=guest|linux|free, mode=..., pid=..., since=...
```

Rules it enforces:

- A **guest claim** is live only while its pid exists. A dead pid is a stale
  claim from a killed session: it is reported as `free stale-guest` and may be
  taken over. A USB session is short, so this is measured in seconds.
- A guest session may not take the port while the drive is being exported to a
  computer (disk mode) — that would be two writers on the vPod partition.
- Linux may not claim while a live guest owns the port, and may not claim while
  the bridge's request file exists: the raw-gadget binding, not only the owner
  file, is what actually holds the controller.
- `linux-pause` stops the platform's USB responders for the session — the
  service daemon that binds the `y2` gadget, its readiness supervisor, the MTP
  responder and the SCSI/EVPD responder — and remembers only the processes it
  stopped, so `linux-resume` never starts something that was stopped for
  another reason.

## 2. What "the guest owns it" means

When the guest runs and a computer powers the port, the daemon unbinds Linux's
gadget from the controller and starts the runtime's bridge. The bridge takes
`/dev/raw-gadget` on the same controller, raises the guest's cable sense lines
and forwards everything the computer sends to the guest's controller model: the
control transfers (device, configuration and string descriptors,
`SET_CONFIGURATION`), the bulk and interrupt transfers, and the bus resets. It
does not parse SCSI, HID or audio payloads, so the guest's own storage stack
speaks to the computer and there is no second implementation to keep in step.

Linux is then out of the way: either a guest answers the port, or Linux's own
gadget does, never both.

### The guest keeps the port until it leaves

A running guest owns the port outright. The daemon never takes it away to show
the computer something else: every fault path (a refused disk command, a reset
loop, an endpoint the controller cannot map, a bridge that will not start)
keeps the session and logs once, because taking the port means stopping the
guest and cold-booting the selector over its screen. The two deliberate ways to
give the computer Linux's disk are the Quick Menu's **Connect to computer** row
and `/data/podium/usb-linux-disk`; neither acts behind the owner's back. When the
guest itself stops - power off, reset, a crash - the daemon releases the port
and Linux's gadget returns, so Wi-Fi SSH and MTP come back without a replug.

## 3. When the controller is smaller than the guest's configuration

The guest decides what it presents: the retail software asks for a Mass Storage
interface plus its audio and CDC interfaces; Rockbox asks for storage plus HID.
The board's controller has a fixed, small set of endpoints (one direction each),
so a configuration the guest can describe is not always one the controller can
serve.

The bridge maps each guest endpoint onto a controller endpoint that can do its
direction and transfer type, clamping the packet size where the controller's is
smaller. If an interface still cannot be served completely, the bridge
**removes that interface from the configuration it hands the computer** and
rewrites `wTotalLength` and `bNumInterfaces` to match, logging which interface
and which endpoint could not be served.

That policy exists because of what the other one did: a Mass Storage interface
whose bulk OUT endpoint never enabled still enumerated, so the computer kept the
interface, sent SCSI commands into a dead pipe and never produced a disk. A
device that offers only what it can actually do is a device a computer can use.

## 4. What each guest is shown, and what it needs on the wire

The owner chooses this in the Quick Menu: **Connect to computer** is the one
press that does the sync workflow, and **USB settings > Connection type** is the
page that lists the other roles. The choice is stored in
`/data/podium/usb-present` and read by the daemon when a cable is powered.

The port has exactly one door per job, so a second path cannot disagree with
the first:

| What the owner wants | Where it is | Mentions the port as |
|---|---|---|
| Plug in and sync | Quick Menu, row 1 | **Connect to computer** |
| Anything else with a cable | Quick Menu > USB settings | status, then **Connection type** |
| The card the drive lives on | Iridium > vPod Drive > Set up microSD card | size and split |
| Erase the drive for a system | Iridium > vPod Drive > Erase for Windows / for Mac | FAT32 / HFS+ |

`docs/evidence/menu-20261206/` holds the rendered pages this table describes.

| Presentation | The guest sees | Who is the host | Cable |
| --- | --- | --- | --- |
| `computer` | a computer that may mount, sync or read the disk | the computer | a plain USB cable |
| `charge` | power only, no host: its own charging screen | nothing | a plain USB cable or a charger |
| `dock` | an accessory that speaks the dock protocol (iAP) | the accessory | an adapted cable: something that speaks iAP on the iPod side and whatever it wants on the other |
| `serial` | an accessory UART tunnel | the adapter | the same adapted cable, using the serial transport instead of the audio/HID one |
| `audio` | nothing; the guest is not given a host while a USB sound card is selected | the computer | a plain USB cable |

The player has no 30-pin connector, so `dock` and `serial` are the two
presentations a real iPod would get from a physical accessory. They are
implemented as roles on the USB port, which means an adapter has to exist on the
other end of the cable to use them: a small board that presents a USB host to
the player and speaks the dock protocol to it. The player side is what this
project implements; the adapter side is hardware. The accessory role has a car
stereo / docking-station profile as well (`docs/CAR-STEREOS.md`), and a
PodEmu-style adapter — a board that speaks the dock protocol over its serial
transport — is what stands in for an adapted cable.

### What the guest's own stack puts on the wire

The guest's own stack is the presentation whenever it answers: the bridge
forwards the guest's device descriptor — its vendor and product IDs, its
strings, its functions — and never rewrites a function's identity. It may drop
an interface whose endpoints this player's smaller controller cannot serve, and
renumber endpoints, because a host cannot use a function whose endpoints never
enable; it never adds one. `test-usb-remap.c` checks the rule (a surviving
interface keeps the guest's class, subclass and protocol; one the guest did not
declare never appears). The Linux fallback below is held to the same rule.

| Guest | The computer sees |
| --- | --- |
| iPod retail software | `Apple` / `iPod`: an iPod its software can sync, with the disk behind it (enumerated on Linux; on 2026-12-04 a Mac mounted the guest's HFS+ volume, wrote and read back a file, and ejected it) |
| Rockbox and its builds | a USB mass-storage disk; in keypad mode a HID keyboard and pointer, or both, as its USB settings choose (seen on a Linux host) |
| emCORE, a Rockbox fork, RevisionOS, iPodLinux or any other firmware | whatever its own USB stack builds — the same rule, and none of these has been run in vPod here yet |

### When Linux has to stand in

The guest's own stack is the presentation whenever it answers. Two cases put
Linux's gadget on the port instead, and both are held to the same rule:

| Case | The computer sees |
| --- | --- |
| the guest did not answer within 45 s, or reset the port in a loop (Linux's disk mode) | the device that system is on hardware: for the iPod software `Apple` / `iPod` with the Apple serial and an `Apple iPod` INQUIRY answer; for a Rockbox build `05ac:1209` "Rockbox media player" with the player's FireWire GUID as its serial, a `Rockbox media player 1.00` INQUIRY answer and no Apple checkpoint record. A plain disk that stands in for nothing says `Linux` / `vPod Disk`, because that is what it is. Either way one mass-storage disk and nothing else. The mode is the one the front end was booting (`podium-usb disk on IMAGE MODE`), so the fallback cannot present one system's identity for another |
| the Iridium selector, a computer on the cable | the selector asks Charge or Sync. Menu/Back is Charge. The wheel moves between the two choices and Select/OK confirms. Charge leaves Linux's USB network and the selector. Sync presents the vPod drive as this player's iPod |
| a guest in **Alternative** USB mode, when the guest can show the prompt (RepriseOS with the bundled `usb-sync-charge` extension, or Rockbox with the `USB Connect` plugin open) | the guest asks Charge or Sync (Rockbox: Charge or Connect) and keeps running while the question is up. This also happens when the cable was already attached before the guest started. `sync`/Connect exports the card while a RepriseOS guest stays on screen and draws the iPod classic's own disk pages from `/run/podium/usb-guest-phase`, `usb-guest-progress` and the new `battery` line of bridge operation 49: Connected, Synchronizing with the turning arrows, and OK to Disconnect with the bottom bar at the host battery level, in Light and Dark looks; on cable-out the guest restarts to read the synced library. Rockbox keeps the stop-the-guest path and host notice. `charge` leaves the guest running on a charge-only port until cable-out. Without a `shown` marker within the grace time, Linux enters disk mode as before |
| the Iridium selector, no `usb-when-idle` and no `/data/podium/usb-storage` (the default since 2026-12-07) | until the owner answers Sync, the USB network only: the port stays Linux's, so the host keeps the link SSH uses |
| the Iridium selector, after Sync (or `usb-when-idle` = `ipod` once Sync is chosen) | the vPod drive as the player's iPod: Apple's ids, the `iPod` string, the Apple SCSI answer and nothing else. The selector stops while the computer owns the disk. A host eject shows OK to Disconnect and keeps disk mode until the cable comes out; then the FAT is checked and the selector starts again. `disk` presents the same disk as a plain USB disk, and `mtp` leaves the platform's device on the port |
| Reborn or the desktop (a session that has the vPod volume mounted) | the platform's own device: MTP and the USB network, which is what that mode is. The idle iPod setting does not apply to a session that owns the drive |

The USB network interface is Linux's SSH, and no iPod has one, so it is taken
out of the configuration for **every** iPod presentation — there is no
exception and no state file that can keep it — and so is MTP (a second view of
the same card, and a second writer). A failed export puts Linux's own function set back and restarts the front end
before it reports the error, so a refused image never leaves the port with no
device at all.

`podium-usb view` prints what a computer
enumerates now; `podium-usb check` is that as a pass/fail: it fails when any
function other than the disk is linked, when a recorded disk is not actually
bound, when a guest runs with Linux's gadget still bound, when a bridge marker
survives a bound gadget, and when the vendor, product or INQUIRY answer
disagrees with the system the port claims to present. It also fails naming any
extra function on a port that presents an iPod. `test-usb-presentation.sh`
checks the function set and the Rockbox fallback identity on a staged gadget.
USB SSH therefore exists only while no iPod system is presented; Wi-Fi SSH is
the way in while one runs, and it is a separate listener on the player's own
network interface, not something the emulation puts on the cable. It is
independent of the gadget: a guest that takes the controller still leaves it
reachable. The one gate is `podium-flags`' `wifi_ssh_guest` switch, which
holds the listener down during a guest when absent (Settings > Wi-Fi SSH in
guest; images built with `--ssh-on` carry it, and `ssh_on` also overrides
the gate). `podium-powerlink` likewise keeps Wi-Fi up on an idle guest when
the switch is present. The owner player has it on, so a guest session is
reachable over Wi-Fi there.

### The idle port: an iPod at the menu

The selector is the one state in which the vPod drive has no guest or desktop
writer, so a computer that plugs in there can be given an iPod rather than a
Linux device. The selector asks Charge or Sync first: Menu/Back charges,
the wheel moves between the two choices, and Select/OK confirms. Charge
leaves the port as it is. Sync then uses `/data/podium/usb-when-idle` for
what the computer finds:

| Value | The computer sees |
| --- | --- |
| `ipod` (no file, with storage opted in) | after Sync: the vPod drive as this player's iPod: `05ac:1261` on a Classic 7G profile, `Apple` / `iPod` strings, an `Apple   iPod` SCSI INQUIRY answer, one mass-storage disk and nothing else. Entering it stops the selector, because the disk has one writer, and shows the "Connected" notice. A host eject shows OK to Disconnect and keeps the disk until the cable comes out; cable-out checks the FAT and starts the selector again |
| `disk` | the same disk as a plain USB disk (`Linux` / `vPod Disk`), for a computer that must not treat it as an iPod |
| `mtp` | nothing new: the platform's own device stays on the port, which is also what a desktop session has |
| `none` (no file, storage not opted in — the default) | the USB network and nothing else. This is the testing default: a plug-in neither exports the card nor stops the selector, so the SSH link the session runs over survives it. `podium-usb storage on` opts storage back in |

In **Alternative** USB mode with a running guest, `podium-usbd` offers the same question to the guest through `/run/podium/usb-cable-ask` (guest answers in `/run/podium/usb-cable-answer`, on-screen marker `/run/podium/usb-cable-shown`, bridge operations 49 and 50). `podium-radio-ctl usb-cable-state` and `usb-cable-answer` are the guest-side helpers. Guest start/stop/mode changes and cable-out clear the question.

Verified on the player on 2026-12-03: with `ipod`, a Linux host listed
`05ac:1261 Apple, Inc. iPod Classic`, `lsblk` showed `96.5G` with `sda2`
labelled `IPOD`, and the desktop mounted the volume by itself. A daemon
started while the export is already on the port adopts it instead of
exporting again — a deployment or any selector restart leaves the computer's
mount alone — and the panel's notice is tracked by a pid file so the copy
that ends disk mode can always take it down.

The eject path depends on who serves the disk. The kernel's `mass_storage`
function has no way to tell the daemon that the host sent START STOP UNIT,
so with it an eject leaves disk mode only when the host stops using the port
or the cable goes out. `podium-msc` (the userspace backend, chosen when
`/usr/bin/podium-msc` exists) treats START STOP UNIT with Start=0 as an eject
for every host (macOS sends LoEj=0, Linux sends LoEj=1; Start=1 is a load) and
records `ejected-lun0`; the daemon then shows the ejecting screen and stays in
disk mode until the cable comes out, like a real iPod, so a host eject never
cold-boots the guest while the computer is still attached. The kernel backend
remains the fallback for a system without the daemon.

### What the panel reports

Settings > USB and the status socket both report one word, and it describes the
port rather than a remembered choice. `iridium-ctld` asks `podium-usb mode` and
passes the answer through as `usb_mode`, so there is one derivation and the
panel cannot drift from what a computer would see:

| `usb_mode` | The panel says | When |
| --- | --- | --- |
| `ipod` | iPod Sync | Linux's disk is on the port as this player's iPod |
| `disk` | USB Disk | Linux's disk is on the port as a plain USB disk, or as a Rockbox build's |
| `guest` | iPod (guest USB) | the guest's own USB stack owns the port |
| `mtp` | MTP | the port is Linux's and MTP is linked, which only happens with `/data/podium/usb-storage` (the opt-in) |
| `none` | USB network only | the port is Linux's and carries the USB network alone — the default with no guest and no disk export |

`none` is the word that matters for testing, and it is the one the panel used
to get wrong: it said `mtp` whenever no disk was exported, including after
storage was taken off the port. Choosing MTP in Settings turns the opt-in on
(`podium-usb storage on`) before the disk is detached, so the panel never shows
MTP for a port without it. The same vocabulary is what the `none` value in
`usb-when-idle` means, and what `podium-usb view` reports in its `port:` line
(`linux`, `disk:`, `guest:`, `bridge`).

### MTP when the port is Linux's own

MTP is not on the port by default. Since 2026-12-07 the function is linked only
when the owner opts in with `/data/podium/usb-storage`; `podium-usb storage on`
creates that file and links MTP into the live gadget, `podium-usb storage off`
removes both. With no guest running the port then carries the USB network
alone — the link SSH reaches the player over — so a computer that plugs in gets
no storage to mount, no second writer on the card, and no re-enumeration in the
middle of a session. `podium-usbd` re-applies it every pass, because the
platform daemon rebinds its own gadget (MTP included) whenever it restarts.

When opted in, MTP is the platform's device, so it is only on the port when the
port is Linux's own: a desktop session, Reborn, or the selector with
`usb-when-idle` set to `mtp`. It exports the whole microSD as its removable
storage and, while
the selector is up, the vPod volume at its Internal Storage path (the
responder declares that storage `notmounted`, so it is exported before
`iridium-vpod share` mounts the volume there).

MTP Sync mode (`podium-radio-ctl usb-prefer mtp`, Quick Menu > USB >
Mode cycling Default / Alternative / MTP Sync) is the owner-facing version
for syncing with a computer. The guest keeps running when the cable goes in
and asks **Charge** or **Connect** (the `usb-connect` screen of the
`usb-sync-charge` extension, or the selector's own page). **Charge** keeps the
guest running on a charge-only port. **Connect** stops the guest, mounts the
vPod volume at the responder's Internal Storage path and puts the platform's
MTP responder on the port, so the computer sees the player's own label, the
drive and folders, and a `Library/` folder of real directories with `Play.m3u8`
playlists (Artists, Album Artists, Albums, Genres) built by
`podium-mtp-library`. The port owner stays Linux; `podium-usbd` leaves MTP
mode when the cable comes out or the host disconnects, and `podium-usb
mtp-sync off` ingests files dropped on the volume into `Music/` and the
iPod database (or just `Music/` for a Rockbox-only card) before the guest
starts again. `Update iPod Library` in Iridium Settings or the RepriseOS
YouTube Music settings runs the same beside-the-guest update while it plays.
A run with no guest and no MTP preference still behaves as described below.

On a Linux desktop MTP fails for a reason the player cannot fix: the first
client to open the MTP interface holds it until it exits. GVFS's MTP backend
(what `gio mount mtp://...` and Rhythmbox use), KDE's `kiod6`, and a Wine
process each take the interface, and every later client then reports

```text
Unable to open MTP device "BBB,DDD"
```

while that process is alive; `mtp-detect` shows the same as
`libusb_claim_interface() reports device is busy`. Closing the other client
releases it. The player cannot release a client on the computer, and a second
MTP client cannot share the interface. Choosing `usb-when-idle` = `ipod`
removes MTP from the port entirely and gives the computer a mass-storage
disk instead, which any number of programs can read and every desktop
mounts without a helper.

Which presentations a guest can use is a property of that guest, not of the
player:

| Guest | `computer` | `charge` | `dock` | `serial` | `audio` |
| --- | --- | --- | --- | --- | --- |
| iPod retail software | yes | yes | yes (it has the dock protocol) | yes | yes (Linux's role; the guest is not on the port) |
| Rockbox and its builds | yes | yes | no (no dock protocol in the firmware) | no | yes (Linux's role; the guest is not on the port) |

The menu refuses a presentation the foreground guest cannot drive and says why,
rather than storing a choice nothing can serve. USB audio also needs the
out-of-tree `uac1` gadget function; when it is not installed the choice is
refused for the same reason.

Rockbox's **USB Keypad Mode** (`Multimedia`) is not one of these presentations:
the guest presents *itself* as a HID keyboard and the computer is the host, so
it uses `computer`. Three things have to hold beyond its interface surviving
the mapping:

- the host's `SET_IDLE` gets an answer (the bridge acknowledges it on the spot —
  an idle rate only asks for repeats of an unchanged report, and the guest
  decides when to send one),
- a class request the guest does not implement is answered promptly instead of
  being parked for the full five-second window, which is as long as a
  computer's control timeout and ends with it resetting the port,
- the interrupt IN report the guest queues reaches the host as its own transfer,
  at the endpoint's own packet size (8 bytes), not a bulk-sized one.

## 5. Accessories: the microphone and the FM radio

The Quick Menu's two accessory rows make the guest's capture input carry a host
source. The guest reads it the way the original hardware does: its I2S RX FIFO
(`firmware/runner/dev_i2s.c`) pulls frames from `firmware/runner/acc.c`, which
keeps a 44.1 kHz ring ready, filled from whichever accessory is on. The guest's
recorder therefore records the accessory, and the accessory is invisible to it
beyond the audio.

Sources, in the order `acc.c` looks for them:

```text
PODIUM_MIC_CAPTURE=alsa:hw:1        an ALSA PCM (or a FIFO, or a plain file)
/data/podium/accessory/mic.pcm      a file or FIFO, looped when a plain file
/data/podium/accessory/mic          "on" | "off"        (the menu writes this)
/data/podium/accessory/fm           "on|off", then kHz
```

The tuner's frequency line is a label for what the platform has tuned, not a
command: the MT6627 is driven by the Y2's radio service, and this layer has no
tuning path of its own.

Two honest limits, which the menu reports in the rows instead of pretending:

- **No analog microphone on this kernel.** The MT6323 codec has no ADC
  sub-driver here and ALSA exposes only playback plus the FM capture device
  (`docs/MICROPHONE-RE.md`), so `acc-mic on` is refused unless a source is named
  through `PODIUM_MIC_CAPTURE` or `mic.pcm`.
- **No tuner control.** `acc-fm on` is refused when no FM capture source is
  present; when one is, the row shows the frequency it recorded.

The same state file also presents the **iPod radio remote**: when its first
line is `on`, the guest's dock serial answers as an RF Tuner accessory, so a
retail firmware shows its Radio menu and tunes, seeks and reads RDS through
this layer (`docs/FM-RADIO.md`). The platform's 3.5mm jack presents it
without the menu, the accessory-detect contact follows it, and an external
accessory on `/run/podium/uart-path` takes the port instead (the built-in
remote then withdraws). The remote never writes that first line: the
firmware's own tuner power (`SetTunerCtrl`) is the accessory's state, so
turning the tuner off leaves the remote attached and the menu's frequency
intact.

### A computer on the port withdraws the simulated accessory

The FM remote is the runtime's own invention, so it must not compete with real
hardware. When a host is on the guest's USB port the accessory is withdrawn:
its identification stops, its queued frames are dropped, and the connector's
detect contact opens, because that contact is what a firmware polls to learn
that an accessory is present. Without this a firmware can spend its boot on the
dock it can see and never reach its USB screen - a frozen loading spinner on a
player that is plugged into a computer - and a sync host gets a mounted volume
but no iPod. The accessory comes back on its own when the host leaves; a
charger does not raise the guest's USB session, so the remote still works while
charging.

This lives in the runner's hardware model - the accessory and the connector's
contacts - not in any guest. Every firmware, the retail software, its mods,
Rockbox and the forks, is therefore treated the same way: it sees a 30-pin
connector whose accessory disappears when a computer takes the port, exactly as
the hardware would behave if the accessory were unplugged.

### After the computer leaves

An unplug is a teardown, not a pause. The bridge drops the port state, flushes
both transfer queues, completes the guest's remaining transfer descriptors with
no data and leaves only the B-session-end status, so a driver that was waiting
for a completion learns the transfer is over. A guest that keeps its own
controller running through all of that (`USBCMD.RUN` still set) is a guest
fault, and the front end now treats it as one: the runtime reports its
cumulative interrupt count once a second, and a guest that has drawn at least
one frame and then stays above twenty thousand interrupts a second for three
samples is stopped with a named reason on the panel. A healthy guest sits near
a thousand; a firmware wedged in an interrupt handler runs tens of thousands
and heats the board while the screen stands still. Stopping it is not a
preemption - nothing takes the port - it only ends a guest that cannot answer.

The front end has the same rule for its own helpers: no wait on a child may be
unbounded. An audio sink stuck on a Bluetooth PCM that has just disappeared
ignores SIGTERM, and waiting for it used to freeze the panel, the buttons and
the guest's supervision while the guest kept running. It now gets 300 ms and
then SIGKILL, so a headset coming or going can never take the experience down.

### A computer that arrives after the guest is already running

A guest that booted with no cable is not a guest that cannot use one. Three
steps have to line up, and each of them used to fail:

- **The session keeps the port.** The daemon's session does not end when the
  runtime's bridge request disappears: that is the computer leaving, and the
guest still owns the port. The session re-creates the request itself as soon
as the cable's power returns, so a plug-in is noticed inside the session that
already holds the claim and the paused platform - not by a fresh start that has
to win the port again.
- **The bridge can take the controller back.** `RUN` answers `EINVAL` when the
  gadget driver has no UDC, which is what a controller looks like after another
gadget took it between `INIT` and `RUN`. Retrying `RUN` cannot fix that; the
bridge closes the device and probes the raw driver onto the UDC again, once a
second at most.
- **The launch is not blocked by a mounted volume.** The pre-launch identity
refresh refuses when another writer holds the volume (`exit 2`). With a
computer on the cable that is the normal state, so the conduit says so and
starts anyway: the record on the disk was written by an earlier launch, and
once the guest owns the port the computer writes through the guest.

## 6. The serial accessory link

`serial` needs the guest's 30-pin UART. There is no 30-pin connector, so
`firmware/runner/dev_soc.c` bridges the guest's 16550 to a character device, and
`podium-iap` relays that device to an adapted cable:

```text
/run/podium/uart-path        the PTY the guest's UART model opens
127.0.0.1:7421               where the adapted cable's bridge connects
```

The relay copies bytes unchanged in both directions and only validates and
counts the accessory protocol's frames:

```text
0xFF 0x55  len  body[len]  checksum
checksum = (0x100 - sum of bytes 2 .. 2+len) & 0xFF;  a frame is len + 4 bytes
```

`podium-iap --selftest` checks the framer against whole, split, prefixed,
corrupted and impossible-length input, and `tests/test-iap.sh` relays real
bytes through the PTY and the socket and compares them. The protocol's commands
and device semantics stay with the accessory and the guest: the layer does not
invent them. The adapter side is hardware, as with `dock`.

The model raises the connector UART's receive interrupt (the dock module's
line 36) when the guest has enabled it and a byte is waiting, so a guest whose
serial driver runs on interrupts sees the accessory without polling. That line
number is the dock module's model of the connector and has not been checked
against hardware; a guest that polls the port works either way.

## 7. Where the pieces live

| Piece | File |
| --- | --- |
| Port ownership, pause/resume of Linux's responders | `podium-port` |
| Mode choice and cable-facing role selection | `podium-usbd`, `podium-usb` |
| The guest's controller model | `firmware/runner/dev_arc.c` |
| The host-side bridge and endpoint mapping | `firmware/runner/usb_bridge.c` |
| The choice in the Quick Menu | `podium-radio.c`, `podium-radio-ctl` |
| The accessory capture and the guest's input | `firmware/runner/acc.c`, `dev_i2s.c` |
| The serial link and its relay | `firmware/runner/dev_soc.c`, `podium-iap` |
| Ownership and mapping tests | `tests/test-port.sh`, `tests/test-usb-remap.c`, `tests/test-iap.sh`, `tests/test-accessory.sh` |

## 8. Status

Verified on a host: the ownership rules (`test-port.sh`), the endpoint mapping
including interface dropping and the no-added-function rule
(`test-usb-remap.c`), the function set of Linux's stand-in presentations, its
Rockbox identity and a Classic profile's own check
(`test-usb-presentation.sh`), the mode selection and its guest gating
(`test-present.sh`), the disk/identity paths (`test-usb.sh`), the accessory
capture (`test-accessory.sh`), the serial relay (`test-iap.sh`), a daemon
adopting an export it inherited and the panel notice that belongs to it
(`test-usbd-adopt.sh`), and the guest-session policy that keeps a drawing
guest (`test-usbd-guest.sh`). The bridge's attach poll, eject grace and RUN
timing have no host test (they need the raw-gadget device); the guest
sessions below are the runs that exercise them.

Checked on a player with a Linux desktop on the other end of the cable
(2026-12-03, controlled over Wi-Fi SSH so no USB traffic was ours):

- **A guest's storage is a real USB disk.** Rockbox's volume came up as
  `05ac:1209 "Rockbox media player"`, `usb-storage` claimed it, the desktop
  mounted the FAT partition by itself (`LABEL=IPOD`, 96.5 GiB) and its
  `.rockbox` directory was there — 59 MB of themes, codecs and settings. Copying
  files onto the guest's own drive over the cable is therefore ordinary file
  manager work.
- **A keypad-mode guest is a keyboard.** `hid-generic` bound the HID interface
  and registered `Rockbox media player Keyboard` and a pointer device, with
  `/dev/input/event19` behind them. The report path runs in both directions:
  the host reads the report descriptor and polls `GET_REPORT`, and the guest
  answers through the bridge. A key *press* was not observed as an input event:
  on the player the running selector holds the input devices, so a scripted key
  cannot reach the guest while it is up. That is a harness limit; the device the
  computer sees is a working keyboard.
- **The retail software enumerates as an iPod with its disk.** It presents
  `Apple` / `iPod`, the computer reads the configuration, `usb-storage` binds,
  SCSI reports `Direct-Access Apple iPod` and `MODE SENSE` is answered. In the
  earlier run the disk read 96.5 GiB. In the 2026-12-03 run after the endpoint
  fix both bulk endpoints came up and stayed up, but the host's disk node read
  0 bytes. That was the guest's READ CAPACITY answer, not the bridge's; the
  2026-12-04 run answered the Mac's 64-block I/O and mounted the HFS+ volume,
  so the zero-capacity stage is historical. The desktop's Apple fast-charge
  driver still resets the device about every 30 s on Linux and drops the node;
  the Mac and Windows hosts this is meant for do not have that driver.
- **The menu presents an iPod with no guest running.** With the Iridium
  selector in front and `usb-when-idle` = `ipod`, the port came up as
  `05ac:1261 Apple, Inc. iPod Classic`; `lsblk` read `96.5G` with `sda2`
  labelled `IPOD`, and the desktop mounted it by itself. `podium-usb view`
  reported `port: disk:ipod`, the Apple SCSI answer for the selected Classic
  profile, and `mass_storage.vpod` as the only linked function; `podium-usb
  check` passed. The daemon adopted that export across its own restart, so a
  deployment did not disturb the host's mount. That run also found and fixed
  a check bug: `check` compared every iPod export against the 5G profile, so
  a correct Classic disk (INQUIRY revision 1.62, as on the hardware) failed its
own check.
- **Both bulk endpoints survive a bus reset.** The bridge log shows
  `endpoint 82 ... kept across the reset (2)` and the same for `01`, and the
  configuration reports both enabled. Before that, the second endpoint
  answered EBUSY and the Mass Storage interface enumerated with a dead bulk
  OUT — the computer kept the interface and got no disk.
- **What the guest disk still needs.** The zero-capacity stage is closed: on
  2026-12-04 the Mac's Disk Arbitration read the guest's APM, both bulk
  endpoints served 64-block READ(10) phases, `fsck_hfs` reported the HFS+
  volume OK, and the Mac mounted `/Volumes/IPOD`, wrote and read back
  `Import/native-usb-test.txt`, then ejected the disk. The remaining work is a
  Finder/iTunes database sync, a larger write, and recovery of the Y2's Wi-Fi
  listener after the host repair; see `docs/USB-SYNC.md`.

The firmware's presentation side got its own host checks after those runs. The
bridge now looks for a mid-session cable four times a second instead of once
(the OTG session interrupt it raises on the attach is what starts the retail
firmware's USB task), and the log times the wait from the cable to the guest's
`USBCMD.RUN`. `dev_i2c.c` no longer writes the USB-present pin from the power
path: the bridge owns it, and the PMU's OOCS bit follows the live cable, so a
battery-powered board reports no charger and no FireWire input (the flap between
"Do not disconnect" and "FireWire connections are not supported" was two owners
of the same pin plus a stale saved state). `test-power.sh` covers the pin and
register values with the cable in, out and during a bridge attach. The car
ahead-unit profile is host-tested by `test-dock.sh` (mask, the mode request,
the six General questions, the device's answers, packet order).

Still not tried: either adapted-cable role against real hardware.

### Measured over the cable, 2026-12-05 (Mac host, retail firmware)

The guest's own stack held the port for the whole session (`owner=guest`, no
Linux gadget bound), and the Mac saw one `Apple` / `iPod` device
(`05ac:1209`, serial `000A2709203608FA`) with an APM partition map and the
96 GiB `IPOD` HFS+ volume. The volume mounted, a 4 MiB and a 32 MiB write were
read back byte-identical, and the volume stayed mounted afterwards; the guest
stayed at 20-26% of one core and near 50 C, with no audio lost.

Write throughput over the cable was 4.7 MB/s (32 MiB in 6.9 s, in 8 KB SCSI
transfers). The same card writes 7.4 MB/s when Linux writes it directly
(`dd` to `/media/sd` with fsync), so the bridge is within a factor of 1.6 of
the card's own ceiling: the remaining cost is per-command round-trip latency,
not the guest's CPU.

Every `guest stalled IN 82: halt set` line in `usb-bridge.log` is the guest
halting the bulk-IN endpoint after a short SCSI data phase (an INQUIRY EVPD
page with residue) and the bridge clearing the halt on the host's behalf with
`CLEAR_FEATURE(HALT)`. That is the hardware's own behaviour; 656 of them in a
session is normal and not a fault.

### When the guest's USB cannot be served at all

The bridge maps the guest's endpoints onto whatever the controller has. If the
guest's **mass-storage** interface cannot be mapped (for example a bulk OUT
endpoint that the controller cannot give it), the bridge says so once:

```
cfg drop: the guest's mass-storage interface cannot be served; the computer will see no disk
```

That line matters because a device with no disk is not a sync target: the
computer waits forever, and a firmware that retries its USB initialisation can
settle into resetting itself, which is what makes the retail software's USB
screens flash. On that line `podium-usbd` hands the computer Linux's disk mode
with the guest's identity (Apple for the retail software, Rockbox for a build),
so the owner gets a working, mountable, syncable disk instead of a device that
cannot answer. The guest is stopped for disk mode by the same path as any other
disk-mode entry, and it cold-boots when the cable comes out.

The opposite rule applies to every other USB fault: **a guest that is drawing
its own screen is never cold-booted by the daemon.** If the computer is not
answered after 45 s, or resets the port repeatedly, or the bridge reports a
bulk-IN babble, and the guest's frame counter (`presents N` in
`/data/podium/run/runner.log`) has moved since the session began, the session
stays and one line is logged. Cold-booting a live guest repaints the selector
over the firmware and restarts it - the menu flashing on and off during a USB
session - and it also hides the fault the owner is trying to see. Only a guest
that has never drawn a frame falls back to Linux's disk on those faults, because
that guest really has not started.

That frame check is `firmware/poc/tests/test-usbd-guest.sh`, which runs the
daemon's own helpers and its own `guest_session` with the runtime and bridge
stubbed.

### When a guest's controls do nothing

`/data/podium/logs/usb-bridge.log` answers this in order, so read it top down
rather than guessing at the guest:

| In the log | What it means |
| --- | --- |
| no `udc ep[...]` lines | the bridge never took the controller (RUN was refused; the platform's gadget was still bound) |
| `cfg 1: 0 of 1 interfaces served` | the guest's HID interface could not be mapped; the `cfg drop:` line names the endpoint and transfer type the controller had no slot for |
| `endpoint 0x81 ... FAILED` | the controller refused that endpoint for this configuration; the line carries the errno |
| `class request .. not answered; acknowledged` | the guest ignores that class request; the bridge answered it so the computer does not reset |
| `endpoint 0x81 IN: no host endpoint ... dropped` | the guest is producing reports but nothing was ever enabled to carry them |
| `request 21 0a ...` with no following `guest:` line | the host's SET_IDLE was taken; reports should follow on the next key |

A guest that produces no report at all is a guest problem, not a bridge one; the
log then shows the endpoint enabled and silent, which is a different line than
any above.
