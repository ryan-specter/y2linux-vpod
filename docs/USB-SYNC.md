# USB: who the computer talks to, and what it sees

A vPod has two ways to appear on a computer's USB port. Exactly one of them is
live at a time, and the owner sees the same thing either way: an iPod that
iTunes, Finder, the Apple Devices app, Rhythmbox, Strawberry or gtkpod will
sync.

| Path | Who answers the computer | When |
|---|---|---|
| The guest's own USB stack | the running firmware, through the controller model and the raw-gadget bridge | the guest runs and its driver reaches `USBCMD.RUN` |
| Linux disk mode | `podium-usb` and the kernel's mass-storage function | the bridge did not take the port within 45 s, or the guest is stopped |

The second path exists so that sync never depends on a firmware detail. The
first is the one that gives the guest's own "Connected / Do not disconnect"
screens, its own eject, and its own protocol handling, because then it is the
device: the bridge forwards endpoint traffic and does not understand SCSI,
iTunes or Apple's vendor requests.

## 1. What makes a computer treat the port as an iPod

Three things, and they must agree with the library on the drive:

1. **USB identity.** Apple's vendor id `0x05ac` and the product id of the
   model. A computer that sees anything else treats the port as a generic
   disk.
2. **The disk's SCSI INQUIRY answer.** 8 bytes of vendor, 16 of product, 4 of
   revision, e.g. `Apple   iPod            1.62`.
3. **The volume's contents.** `iPod_Control/Device/SysInfo` names the exact
   model and capacity; `iPod_Control/iTunes/iTunesDB` lists the library.
   iTunes reads SysInfo before it offers to sync, and offers a restore when
   the database and the model disagree.

### Identity profiles

`podium-usb` carries one profile per supported family. The profile is chosen
once, when a firmware is installed, and stored in `/data/podium/usb-identity`;
`podium-usb ipod on` reads it.

| Profile | Model | Product id | INQUIRY revision |
|---|---|---|---|
| `video` (default) | iPod Video 5G | `0x1209` | 1.62 |
| `video55` | iPod Video 5.5G | `0x1209` | 1.71 |
| `photo` | iPod Photo / colour | `0x1204` | 1.20 |
| `classic6` | iPod Classic 6G | `0x1261` | 1.00 |
| `classic7` | iPod Classic 7G | `0x1261` | 2.05 |
| `nano3` | iPod nano 3G | `0x1262` | 1.00 |
| `nano4` | iPod nano 4G | `0x1263` | 1.00 |
| `nano5` | iPod nano 5G | `0x1265` | 1.00 |

The 5G and 5.5G share a product id, as do the 6G and 7G; the difference is
the firmware version string, which is what the revision field carries. A
profile is only a statement about what the drive holds: a Classic library
presented as a Video still syncs, but iTunes will treat it as the wrong model
and may offer to restore it.

```sh
podium-usb identity list          # the profiles and the live one
podium-usb identity show          # what the gadget reports now
podium-usb identity set classic7  # remember a profile for the next disk mode
```

The guest path does not use the table at all: the firmware supplies its own
descriptors and INQUIRY data, which is the point of letting it own the port.

## 2. Power and the cable, and the FireWire screen

The 30-pin connector has two power inputs. USB carries data and power;
FireWire on these players only ever charged. They are distinct pins, and a
guest decides what is on the other end from them:

| Pin | Meaning | What this layer drives |
|---|---|---|
| L5 | USB power present (low) | low whenever there is external power |
| L4 | USB host attached (high) | high only while the bridge holds the port |
| L3 | FireWire power present (low) | never low: this board has no FireWire input |
| B0 | charging (low) | follows the battery state |

The earlier model drove L3 low on every external-power change so the plug-in
would appear sooner. The retail firmware then saw FireWire power and, with no
USB host yet on the port, took the connection for a FireWire one: it answered
with its "FireWire syncing is no longer supported" notice instead of mounting
as an iPod. That is the screen a Mac got. L3 is now always high, and a charger
alone reads as USB power with no host, which is what a wall charger is.

## 3. The guest's own USB, end to end

```
firmware --(controller registers)--> dev_arc.c --(queues, descriptors)-->
    usb_bridge.c --(/dev/raw-gadget)--> musb UDC --> computer
```

- `podium-usbd` sees a computer (`configured` on the UDC) while a guest runs.
  It stops Linux's gadget and MTP responder, writes `/run/podium-usb-bridge`,
  and gives the bridge up to 45 s.
- The bridge takes the controller and raises the cable. The controller model
  reports the connection in `PORTSC` at once, because that is how a device
  learns a host is there.
- The guest's driver initialises and sets `USBCMD.RUN`; only then does the
  bridge call the raw gadget's `RUN` and put the Y2 on the bus, so a computer
  never enumerates a guest that is not ready.
- Control requests, bulk endpoints and resets pass through unchanged. If the
  guest does not answer a request within 5 s, the bridge stalls it rather than
  inventing an answer.
- If the guest never sets `RUN`, or never answers, `podium-usbd` falls back to
  Linux disk mode so the owner can still sync. `/data/podium/usb-linux-disk`
  forces that path.

Logs: `/data/podium/logs/usb-bridge.log` (the bridge, with each request and
the guest's answer) and `/data/podium/logs/usbd.log` (the mode changes).

## 4. One library, several views

The music exists once, as files on the card in `/media/sd/Music`. Everything
else is a view of those files:

| View | Built by | Seen by |
|---|---|---|
| `iPod_Control/Music/Fnn/PODnnnn.ext` | `podium-library` (manifest) | the guest runtime, for both the retail firmware and Rockbox |
| `iTunesDB` | `podium-library` | the retail firmware, iTunes and libgpod |
| `.rockbox` database | Rockbox's own scan of the same volume | Rockbox and its forks |
| tag tree (`Artists/`, `Genres/`) | `podium-library --views DIR` | the desktop, MTP, any file manager |
| drop folder | `podium-library --ingest DIR` | the owner: anything put here joins the library |

The manifest is what keeps this free of copies: a line per track names the
path inside the iPod volume and the host file behind it, and the runtime
serves the volume's file from the host file. The tag tree is symlinks to the
same host files, so adding an album costs its bytes once.

```sh
# Rebuild the database, the manifest, the tag tree and ingest anything
# dropped in the card's Add to iPod folder.
podium-library --ingest /media/sd/Add-to-iPod --views /data/podium/views \
    /data/podium/disk /data/podium/library.manifest /media/sd/Music
```

## 5. Status

| Piece | State |
|---|---|
| Linux disk mode with a per-model Apple identity | working on the device; used for sync today |
| The database's shape | verified with libgpod 0.8.3, the library sync tools use (`firmware/poc/tests/test-itunesdb.sh`) |
| Identity profiles (`video` … `nano5`) | in this tree; selected per install |
| Power model without FireWire | in this tree; fixes the retail firmware's FireWire notice (not yet re-tested on hardware) |
| Guest's own USB: controller model and bridge | in this tree; connect status and the RUN order corrected (not yet re-tested on hardware) |
| The firmware's own Connected / Do not disconnect screens | blocked on the guest's USB stack answering the computer; see section 3 |
| Rockbox USB storage / HID mode | Rockbox owns the same port when its driver runs; its screen and mass-storage class depend on the same bridge |
| Tag tree and drop-folder ingest | in this tree; exercised on a workstation |

What has not been checked on the player: the new power levels, the guest
enumerating with the corrected connect order, and a sync from Finder or
iTunes with a profile other than `video`. The ARM programs build from source
(`tools/build-poc.sh`); their behaviour on the player is the missing half.
