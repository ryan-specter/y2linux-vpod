# iTunes Wi-Fi sync for the Y2: virtual iOS device broker

**Status:** Plan — nothing here is implemented or tried on a player or on
a computer with iTunes/Finder. Protocol names below are what to verify,
not claims of a working implementation.  
**Date:** 2026-12-26, updated 2027-01-01.  
**Request:** Owner, 26 December 2026: add support for iTunes Wi-Fi sync
by pretending to be an iOS device (like an iPod touch). An on-device
broker presents a virtual USB device to the guest, briefly disables USB
passthrough while syncing, and the guest acts as if it is being synced
over USB, unaware that iTunes thinks it is an iPhone. Do not allow
renaming of the guest iPod from iTunes (or pass the name to the simulated
iOS device only). Optionally identify as an iPod classic over the
protocol if that still works.

**Owner update (2027-01-01):** the emulator hosts should eventually present
iTunes Wi-Fi sync to a computer and convert it into the guest's format, on all
platforms where it fits. Until then, user guidance is: pick a dedicated vPod
folder or drive — **not your Music library folder** — and add music with
`Import` or a normal USB/iTunes/Finder/Rhythmbox sync. A computer-synced drive
keeps its own `iTunesDB`, artwork and identity, and new imports merge into it.

**Related:** `docs/plan/20-iridium-apk-packages.md` (USB/IP modules
already shipped), `docs/IRIDIUM-REPRISE-BRIDGE.md`,
`firmware/poc/podium-usb`, `firmware/poc/podium-port`,
`firmware/poc/podium-iap`, `firmware/poc/podium-conduit`.

## 1. Goal

With Wi-Fi sync turned on, a computer on the same network runs iTunes
(Windows) or Finder (macOS) and offers the Y2 as a Wi-Fi sync device, as
if it were an iPhone/iPod touch. The music, podcast, photo or app data
the computer syncs is passed to the guest iPod firmware on the Y2 through
what looks to the guest like a normal USB sync. The guest keeps its own
identity and name; the computer's idea of the device is the broker's
virtual device.

What the owner sees:

1. Turn on **Wi-Fi sync** in Iridium (or in the guest's settings where
   available).
2. The device appears in iTunes/Finder on the same Wi-Fi network.
3. Press **Sync** in iTunes/Finder. The Y2 shows a syncing message.
4. USB passthrough to the computer pauses for the sync; when it ends it
   comes back. The guest never notices a difference from a USB sync.
5. The device name in iTunes is the broker's name; a rename attempt from
   iTunes is refused or changes only the broker's virtual name, never the
   guest's own name.

## 2. Why a broker and not an iTunes plugin

iTunes/Finder discovers Wi-Fi devices over Bonjour/mDNS and talks the
Apple device protocols (usbmux, lockdown, then sync services) over a
TCP connection. It does not know about Linux or the Y2's emulator. The
clean place to meet it is a Linux daemon on the Y2:

```
  Computer (iTunes / Finder)          Y2 Linux                       Guest firmware
  +-------------------------+        +---------------------------+   +-----------------+
  | Bonjour browse          |  mDNS  | podium-wifisync            |   | RepriseOS /     |
  | usbmux / lockdown /     |<------>|  - mDNS advertiser         |   | Rockbox         |
  | sync services (TCP)     |  TCP   |  - usbmux/lockdown server  |   | guest           |
  |                         |        |  - sync service relay      |   |                 |
  +-------------------------+        |  - USB passthrough pause  |   | normal USB sync |
                                     +-------------+-------------+   +--------+--------+
                                                   |  virtual USB device        ^
                                                   +----------------------------+
                                                     (usbip vhci/vudc or the
                                                      emulator's USB host port)
```

Normal USB file transfer uses the Linux USB gadget (`podium-usb`) to
show the guest's disk to the computer. During Wi-Fi sync that gadget is
owned by the sync path, so the broker briefly stops the normal
passthrough, attaches the virtual device to the guest, relays the sync,
detaches, and restores passthrough.

## 3. Pieces to build

### 3.1 `podium-wifisync` daemon (new, Linux side)

Runs as root only while Wi-Fi sync is enabled. Components:

- **Discovery**: an mDNS responder advertising the service types that
  iTunes/Finder look for (candidate `_apple-mobdev2._tcp` for Wi-Fi sync
  and `_usbmux._tcp` if local discovery needs it) with the right TXT
  records (device id, name, model, protocol version). The exact service
  set must come from a capture (section 5, Phase 0), not from memory.
- **usbmux**: accepts connections from the computer and maps the
  device-id/port protocol to the virtual device's ports. A single
  connection at a time; a second computer gets "busy".
- **lockdown**: a device identity and pairing record. The broker answers
  the lockdown queries an iOS-like device answers (device name, product
  type, iOS version, serial number, capabilities) and validates the
  computer's pairing record. A device identity is generated once on the
  Y2 and stored under `/data/iridium/wifi-sync/identity` (mode 0600,
  not in logs or commits). It is not an Apple certificate: pairing with
  iTunes needs to be tested against what iTunes actually accepts.
- **Sync relay**: once the computer starts a sync session, the broker
  pauses normal USB passthrough, attaches the virtual USB device to the
  guest, and forwards the computer's sync service traffic to the guest's
  USB interface. The guest runs its existing USB sync code and sees a
  normal host. Details of which sync services iTunes uses for music and
  playlists (for example AFC, mediasync, ATC) are to be confirmed by
  capture; the relay is content-agnostic where it can be.

### 3.2 Virtual USB device to the guest

Two candidate paths, to choose after looking at how the guest sees USB
today:

1. **usbip**: the repository already ships `usbip-core`,
   `usbip-vudc`, `usbip-host` and `vhci-hcd` kernel modules. A
   user-space gadget on `usbip-vudc` attached to `vhci-hcd` can present a
   mass-storage/Apple device to the guest's USB stack.
2. **Emulator USB port**: if the guest's USB controller is emulated by
   `podium-emulator`, the broker connects to that emulated host port
   directly instead of installing a kernel attachment.

The chosen path must support: attach/detach while the guest runs, the
bulk endpoints the sync uses, and clean recovery if the broker crashes
(the guest sees an unplug, not a hang). The guest's view is always "a
USB host is syncing me"; it never sees Wi-Fi or iTunes.

### 3.3 USB passthrough pause

`podium-usb` (and its clients) needs one lock: "USB device owner". The
sync broker takes the lock for the duration of a sync, tells the normal
passthrough to release its gadget/UDC, waits for it to stop, attaches
the virtual device, syncs, detaches, then releases the lock and lets
passthrough return. Rules:

- A sync never starts while a USB host is actively doing a file transfer
  and never steals an active cable session; the caller gets a busy
  message. A computer on USB that is only charging may be paused.
- Power/charging must keep working while the data path is paused.
- If the sync ends by timeout, cable removal, Wi-Fi loss or daemon crash,
  the lock is released and passthrough returns.
- The guest stays running. No reboot and no firmware change.

### 3.4 Identity and rename rules

- The broker's advertisement uses a product type iTunes accepts for Wi-Fi
  sync. Start with an iPod touch / iPhone-like identity (for example
  `iPod9,1`-style model, exact value chosen in Phase 0). The owner's
  joke option — reporting an iPod classic over the protocol — is tested
  as a secondary identity variant only if iTunes still offers sync; if
  iTunes refuses, the default stays iOS-like.
- `DeviceName` set by iTunes changes only a broker-side virtual name
  stored in `/data/iridium/wifi-sync/name`. The guest's own name and
  `SysInfo`/Preferences stay untouched. The Iridium screen shows the
  guest name; the broker virtual name is shown in the Wi-Fi sync page so
  the owner can tell them apart.
- Device identifiers: the broker's UDID is stable for the life of the
  install and different from the guest's; pairing records for one
  computer are not accepted for another.

### 3.5 UI and settings

- A row in Iridium **Settings > Wi-Fi sync** (integrated later as an
  Extra menu page; see `docs/plan/21-iridium-extras.md`): on/off, the
  virtual name, the list of paired computers (forget one), and a short
  "how to pair" page.
- Status overlay while syncing: "Syncing with iTunes" with progress if
  the guest reports it; the guest's own screen stays under it.
- The setting survives restart; off by default. Turning it off stops
  mDNS and closes the ports immediately.

## 4. Pairing and trust

1. The owner turns Wi-Fi sync on. The broker advertises the device.
2. iTunes/Finder offers to pair. The broker accepts a pairing request
   only while an **allow pairing for 2 minutes** window is open (or
   while the Wi-Fi sync page is open), so a random device on the network
   cannot silently pair.
3. If iTunes requires a trust step on the device, the Y2 shows a code or
   a confirmation on screen; the broker returns the matching response.
4. Pair records are stored under `/data/iridium/wifi-sync/pairs/`
   (directory mode 0700, files 0600), one per computer host id, and can
   be forgotten from the settings page.
5. Apple account credentials never go to the Y2; iTunes keeps its own
   library and signs in on the computer. The Y2 stores no Apple ID
   password.

If the Phase 0 capture shows that iTunes Wi-Fi sync cannot be offered
without an Apple-signed identity or a cloud check, the plan stops there
and reports it; it must not try to copy Apple keys or bypass pairing.

## 5. Delivery phases

**Phase 0 — observe, with the owner's own computer and device.**
Use REA (`reverse-engineer-anything` skill, `inspect_web_network_capture`,
`inspect_packet_capture` or a recorded mDNS/TCP capture) on a real
iTunes/Finder + iPod touch/iPhone already paired by the owner:

- which mDNS services and TXT keys appear during browse, pair and sync;
- the usbmux/lockdown request sequence and what makes iTunes show the
  device and start sync;
- which sync services carry music/playlist changes for a USB sync of the
  guest iPod today, so the relay knows what to pass through;
- whether a non-Apple-generated identity can pair in a local-only setup.

Deliverable: a short evidence note with the captured messages (secrets
redacted) and a go/no-go for Phase 1. No credentials in the repo.

**Phase 1 — mDNS and USB handoff proof.**
- A stub broker advertises a name, a manual test tool shows it on the
  computer's Bonjour browser, and the USB owner lock pauses/resumes
  `podium-usb` without breaking charge or the guest.
- Attach a test mass-storage gadget to the guest through the chosen
  virtual USB path and confirm the guest sees a USB host.
- Tests on the Y2: pause/resume, crash recovery, cable busy refusal.
- No on-device check is possible in this repository yet; the Y2 has been
  off Wi-Fi since 26 Dec 13:32Z per the handover.

**Phase 2 — lockdown and usbmux relay.**
- Implement the minimal lockdown identity and pairing window in
  `podium-wifisync`.
- iTunes/Finder sees the Y2 as a Wi-Fi device and pairs once.
- One-way sync test: a playlist from the computer reaches the guest's
  USB sync path; a song added on the Y2 reaches the computer.
- Rename from iTunes changes only the virtual name.

**Phase 3 — settings page, status overlay, Extra packaging.**
- Iridium settings page, pairing list, forget, on/off.
- Ship as an Iridium Extra (`kind: linux-app, menu-page`), depending on
  the card reserve and apk plan.

**Phase 4 — hardening.**
- Two computers, sleep/wake, router changes, IPv6, firewall, Wi-Fi
  reconnect mid-sync, battery low, card full (refuse before changing
  anything), large library, and recovery after a power cut.

## 6. Security and limits

- The broker runs only when Wi-Fi sync is on; ports bind to the local
  network interface, not the USB gadget.
- Pairing window is short and visible; pair records are 0600; virtual
  identity keys never go into tracked files, logs, screenshots or comms
  notes.
- The broker never renames or edits the guest's disk identity on its own;
  all media changes happen through the guest's normal USB sync code, so
  Rockbox/RepriseOS remain the owner of the library.
- The virtual iOS identity is a compatibility shim for the owner's own
  device and computer. It does not unlock DRM, does not emulate an App
  Store device, and does not impersonate another person's device.
- iTunes may change and drop Wi-Fi sync features; the plan is a
  best-effort bridge, verified against a specific iTunes/Finder version
  and listed as such.

## 7. Open questions

1. What exactly does macOS Finder (not iTunes) require for Wi-Fi sync
   on current macOS: is the same lockdown/usbmux traffic enough, and
   does it need an Apple-signed pairing record?
2. Does the guest firmware expose a USB gadget/interface the broker can
   drive over usbip, or must we go through the emulator's USB host port?
3. Does the guest's USB sync code require a specific USB descriptor
   string or serial number from the host side, or is any mass-storage/
   Apple device enough?
4. Can a virtual device that reports iPod classic avoid iTunes'
   "unsupported device" checks and still sync playlists, or is the
   iOS-like identity the only workable one?
5. Should the Wi-Fi sync page live in Iridium Settings or as an Extra
   menu row? (Plan 21 supports both; the owner's preference decides.)
6. What does the Y2 show while USB passthrough is paused if the guest
   draws its own screen? The status overlay must not fight the guest's
   display.
