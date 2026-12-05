# Car stereos and docking stations on the 30-pin port

A car head unit and a docking station are accessories: they plug into the iPod's
30-pin port and drive it. The player's own USB port can be given the accessory
role (`docs/USB-ACCESS.md` §4, the `dock` presentation), and this document
describes the profile that speaks the way a head unit does. The reference for
the protocol is a working accessory implementation, not this project's memory:
the identification, the lingo mask and the General-lingo questions below are
what a 30-pin car stereo sends to an iPod, in packet order.

## What a head unit does

Two lingos, chosen by the accessory's identification:

- **General (0)** carries the handshake and the device's identity: the
  accessory sends `StartIDPS`, then `IdentifyDeviceLingoes` with the lingos it
  speaks and its authentication options, then `EndIDPS`. Afterwards it asks
  the device who it is.
- **Advanced remote (4)** is the car's language: play/pause, skip, and the
  device's notifications about the playing track. The radio remote in this
  project speaks the RF Tuner lingo (7) instead (`docs/FM-RADIO.md`); a car
  does not use it.

The first thing a head unit sends after the identification is the mode
request: General command `0x01` with `0x04` (advanced remote) as its argument.
A device switches to that mode only on this request — the lingo mask declares
what the accessory *can* speak, it does not select a mode — and a car that
skips it gets no playing-track data even though the device answers everything
else. The same command with `0x02` asks for the simple mode.

The questions that follow, and the device's answers, are the General lingo's
(Table 3-13): the current mode (`0x03` → `0x04`, one byte: 1 while the
device is in the advanced remote mode), the device's name (`0x07` → `0x08`,
the name then a NUL), its software version (`0x09` → `0x0A`, four bytes), its
model number (`0x0D` → `0x0E`, a four-byte header then the model string), the
General lingo's protocol version (`0x0F` → `0x10`, mode then major and minor)
and the options it answers (`0x24` → `0x25`, eight bytes). A head unit that
gets none of them stays on "iPod not connected".

The identification's payload has no transaction ID: the four lingo-mask bytes
come first, then the option bytes and the device ID. The device tests the
mask's *last* byte for the mode bits (bit 2 simple, bit 4 extended/AiR), so a
prefix here shifts the mask and the device reads no lingos at all.

## What this project implements

`firmware/runner/dock.c` is the accessory. It has two profiles:

| Profile | Lingos it declares | What it sends | Selected by |
| --- | --- | --- | --- |
| radio remote (default) | General, RF Tuner (7) | the tuner's controls, RDS, seek | the FM row / the jack (`docs/FM-RADIO.md`) |
| car / dock | General, advanced remote (4) | the General identity handshake, the advanced-remote mode request, then the head-unit questions | `PODIUM_ACCESSORY=car`, or `car` on the first line of `profile` in the accessory directory |

The car profile keeps the same attachment rules as the remote: it appears while
the FM row is on or the platform's 3.5 mm jack has a plug, and it is unplugged
(`dock_guest_byte()` ignores the wire) when it is not presented. It is read
when the accessory appears, so switching profiles needs a new presentation, not
a restart.

The accessory logs what the device answers (`the device is "…"`, `the device's
model is "…"`, `the device's answer 0x..`) in the accessory log, which is where
a test and a head unit's "iPod not connected" diagnosis start. The device's
advanced-remote packets are logged too; they are notifications, so they get no
ACK.

## What it still cannot do

- No 30-pin car stereo, docking station or cable exists here, so the car
  profile is verified on a host only: the identification's mask, the six
  questions, the device's answers and the packet order are covered by
  `test-dock.sh`. A real head unit's display and its response to the profile
  were never seen.
- There is no Apple authentication chip. The identification declares the
  "no authentication" option, and an iPod whose accessory policy requires
  authentication refuses such an accessory. A car that insists on an
  authenticated iPod will not co-operate; that is a hardware limit, not a bug
  in the profile.
- The advanced remote's notification payloads (track, play state) are logged,
  not parsed into a display, because there is no head unit to check the field
  layout against.
- The `dock` presentation needs an adapter on the other end of the cable: the
  player has no 30-pin connector, so a PodEmu-style adapter (a board that
  presents a USB host to the player and speaks the dock protocol over its
  serial transport) is what a real cable would be replaced with. The player
  side — the identification, the lingos, the questions, the tuner — is what
  this project implements; the adapter is hardware.
- iPodLinux and other guests' USB is the guest's own: the bridge forwards the
  descriptors the guest's USB stack builds (`docs/USB-ACCESS.md` §4), so a
  car sees whatever the guest presents. The profile here is the accessory
  role, not a host-side function of the player.
