# The FM radio remote in the guest's Radio menu

> **Status (29 December 2026).** Iridium's Alt-mode Classic Radio player (`podium-radio --fm`) and
> the native OSOS/RepriseOS Radio row, pane and screen (On mode, `y2-radio.rvx` 0.4.0, SDK 2.21) both
> run on the Y2 with simulated jack plug/unplug (`d2e01091`), **Online Station Info** (Open-Meteo
> geocoding + RDS lookup), and automatic jack-unplug stop guards (`acc_jack_guard` and
> `dock_jack_guard`). Physical 3.5 mm unplug, quiet listening tests, and real iPod Classic RVUD
> fake-tuner comparison remain open. Internal-speaker output while the antenna plug is in is refused
> by the kernel driver.

The iPod Video's 30-pin connector carries a serial port, and the iPod Radio
Remote is an accessory that speaks the accessory protocol (iAP) over it. When
it declares the **RF Tuner lingo (0x07)** during identification, the firmware
makes its **Radio** menu available: the tuner screen then sets the band, the
frequency and the mode, reads the signal level and shows RDS text. The remote's
own headphones are its FM antenna.

This layer presents that accessory to the guest from the Y2's FM tuner, so a
retail firmware in `PODIUM_GUEST=retail` sees an iPod radio remote with no
cable attached.

## Where it sits

| Part | What it is |
|---|---|
| `firmware/runner/dev_soc.c` | the guest's SER0 (16550 at 0x70006000, IRQ 36): the guest's bytes go to the accessory, the accessory's packets come back |
| `firmware/runner/dock.c` | the accessory itself: framing, identification, the RF Tuner lingo, RDS, seek |
| `firmware/runner/acc.c` | the platform's tuner audio: the capture source carries the tuner's sound to the guest's PCM like the microphone path |
| `firmware/poc/podium-radio.c` | the Wireless menu: its **FM radio** row writes the FM state file, which is what presents the accessory |

When the guest's UART has an **external** accessory on its link
(`/run/podium/uart-path`, published by `podium-iap`), that accessory is in
charge of the port and the built-in remote stays silent. Without one the
built-in remote answers, so a plain player has the radio remote with no
adapter and no cable.

## The FM Radio row in the Quick Menu

The Quick Menu (hold **Power** for 0.5 s, with or without releasing; default on, showing an **Unlock** row at the top when Hold is on; opt out in **Quick Menu > Advanced > Hold Power for Quick Menu** to restore **Menu + Select**) has one
top-level row for this whole layer: **FM Radio**, shown while a plug is in the
3.5 mm jack. It offers **Off**, **On**, **Alt** and **Online Station Info** (Auto IP geolocation, city search via Open-Meteo geocoding, or Off for hardware RDS only) and calls
`podium-radio-ctl fm-mode` / `fm-location`, which write the same state files as the Wireless
menu, so the switches agree. The low-level `podium-radio-ctl acc-fm on|off`
verb remains for compatibility and also writes that state file.

The row is deliberately more than an audio source. Turning it on attaches the
virtual accessory below, and that attachment is what makes the retail
firmware add its own **Radio** item to its main menu. The panel confirms it
with "The radio remote is connected. Open Radio in the iPod menus." The USB
connection page has an FM radio accessory row that only attaches or withdraws
the virtual remote; it never tunes or shows a station frequency.

`podium-radio-ctl acc-state` reports `mic`, `fm`, `freq` and `fm_available`,
but the menus use only `fm` and `fm_available`. Station selection belongs to
the guest's own Radio screen, which sends tuner commands over the iAP link;
switching the accessory off leaves the tuner state alone so the guest controls
the whole radio experience.

## When the guest sees it

The accessory is attached when either is true:

- the **FM state is on**: `/data/podium/accessory/fm` (or
  `PODIUM_ACCESSORY_DIR/fm`), line 1 `on`. Two owner-facing switches write
  it: the Quick Menu's **FM Radio** row (mode On) and the Wireless menu's FM
  radio row. Both go through `podium-radio-ctl`, so they cannot disagree. Line 2
  is the frequency in kHz, which the remote reads when it attaches, and the
  same file is what `acc.c`'s capture reads, so the sound and the remote
  follow each other,
- the platform's **3.5mm jack has a plug**, read from
  `/sys/class/switch/h2w/state` bit 1 (`SW_HEADPHONE_INSERT`);
  `PODIUM_DOCK_JACK=0|1` simulates it.

The accessory never writes line 1. The firmware's radio app powers its
*tuner* through **SetTunerCtrl**, which is this accessory's own state (the
answer to **GetTunerCtrl** and the gate on the tuning commands), and that
write keeps the menu's switch as it was: turning the tuner off leaves the
remote attached, as a real remote is, and the frequency the menu recorded
survives the tuner's power-on. Only the menu's own row off (or a pulled
plug) removes the accessory.

When `/run/podium/uart-path` is published (`PODIUM_UART` is set), another
accessory owns the port and this built-in remote withdraws without a word,
neither presenting itself nor answering the guest; the link's accessory is
the one the guest sees.

A real remote's presence also pulls the connector's accessory-detect contact;
`acc_detect_counts()` presents it whenever the remote is attached, so the
firmware's accessory manager notices the remote even if its own radio rows
are off. Detaching removes the detect contact and the accessory is silent
until it returns.

The identification runs when the accessory attaches: it sends **StartIDPS**
(0x38), then **IdentifyDeviceLingoes** (0x13) with the lingo mask naming
General (0x00) and RF Tuner (0x07), and finally **EndIDPS** (0x3B). The
guest's ACKs advance the steps immediately; a guest that ignores a step gets
the next one after 350 ms, because older firmware knows no IDPS and only
sends IdentifyDeviceLingoes itself. The firmware that configured its port
after the accessory attached restarts the identification when it writes its
line format, so either boot order ends identified.

## The protocol on the wire

Frames are `0xFF 0x55 length lingo command data checksum`, where the
checksum makes the sum of the length byte through the data zero, so a frame
that does not add up is dropped whole. A length byte that cannot be a frame
(under 2 or over 253) drops the sync pair instead; the frame behind it is
not swallowed.

The RF Tuner lingo's commands (their exact IDs):

| ID | Command | Direction |
|---|---|---|
| 0x01/0x02 | GetTunerCaps / RetTunerCaps | the firmware asks, the accessory answers |
| 0x03/0x04 | GetTunerCtrl / RetTunerCtrl | the power bit |
| 0x05 | SetTunerCtrl | the firmware powers the tuner (bit 0); raw RDS (bit 2) is refused |
| 0x06/0x07/0x08 | GetTunerBand / RetTunerBand / SetTunerBand | Table 3-109: FM EU/US (0x01), Japan (0x02), wide (0x03) |
| 0x09/0x0A/0x0B | GetTunerFreq / RetTunerFreq / SetTunerFreq | kHz, four big-endian bytes; the answer adds the level |
| 0x0C/0x0D/0x0E | GetTunerMode / RetTunerMode / SetTunerMode | Table 3-116 bits |
| 0x0F/0x10/0x11 | GetTunerSeekRssi / Ret / Set | the seek threshold |
| 0x12/0x13 | TunerSeekStart / TunerSeekDone | the seek's operation, then its result |
| 0x14/0x15 | GetTunerStatus / RetTunerStatus | the status bits, cleared once read |
| 0x16/0x17/0x18 | Get/Ret/SetStatusNotifyMask | which status changes notify |
| 0x19 | StatusChangeNotify | the status bits that changed |
| 0x1A/0x1B | GetRdsReadyStatus / Ret | Table 3-140: RadioText (0x04) and service name (0x40000000) ready |
| 0x1C/0x1D | GetRdsData / RetRdsData | a data type, then a character set and the text |
| 0x1E/0x1F/0x20 | Get/Ret/SetRdsNotifyMask | Table 3-150 |
| 0x21 | RdsReadyNotify | the data instead of the status change |

The capabilities answer declares FM band EU/US, tuner power control, status
notifications, 100 kHz FM resolution, seek, RDS, RSSI and the stereo source
indicator; it does not declare AM or HD radio, and the HD seek operations
(0x09-0x10) are refused with the bad-parameter status.

The mode follows the protocol's bits: FM resolution (bits 1:0, 100 kHz),
seeking (bit 2), forced mono (bit 4), stereo blend (bit 5) and deemphasis
(bit 6). The status bits are RDS data ready (bit 0), RSSI changed (bit 1) and
stereo (bit 2); the protocol clears them once reported.

A seek walks the platform's station list by 100 kHz steps and stops on the
first station that satisfies it; with none in that direction it wraps once to
the band's other edge, and with none at all it stays where it was. Table
3-123 gives the operations exactly: 0x01 seeks up from the band's start,
0x02 down from its end, 0x03 up from the current frequency, 0x04 down from
it, and 0x05-0x08 are the same four seeking *with* the RSSI threshold
(those four stop only on a station whose level reaches
SetTunerSeekRssi); without the threshold any station counts as a valid
signal. The HD operations 0x09-0x10 are refused with the bad-parameter
status. The accessory answers the seek start, then sends TunerSeekDone with
the new frequency and level.

## The platform's contract

Two files beside the microphone state (`acc.h`), in
`/data/podium/accessory` (`PODIUM_ACCESSORY_DIR`):

```
fm    line 1: on | off        the tuner power, shared with the Wireless menu
      line 2: frequency, kHz
rds   optional, written by the platform's radio daemon:
        station <khz> <rssi>  a station it found; the seek walks these
        rt <text>             RadioText of the tuned station
        psn <name>            its Program Service Name
        stereo 0 | 1          the source is stereo
        rssi <0-255>          the tuned channel's level
```

The accessory writes the FM file when the firmware powers the tuner or tunes
it (through a temporary file and a rename, so a reader never sees a half
state), and re-reads both files every 250 ms. A field the radio daemon did
not write keeps its value, and a change the firmware has not heard about yet
becomes a status bit or an RDS notification, whichever mask it enabled.

The **sound** is the platform's capture path: `acc.c` feeds the tuner's audio
into the guest's PCM as 44.1 kHz stereo, repeating the last frame on an
underrun so the guest's timing and its recording clock are undisturbed. On the
first time mode **On** attaches the remote, `podium-radio-ctl` reads the kernel's
`FM Capture` line from `arecord -l` and writes
`/data/podium/accessory/fm-device` as `alsa:plughw:CARD,DEVICE` (card 0,
device 2 on the stock Y2). The MT6627 capture runs at 48 kHz; `plughw`
resamples it to the 44.1 kHz stereo `acc.c` requests, so `arecord` does not
fail on the rate. `acc.c` opens that capture, so the guest's radio app hears
the station the remote tuned. A test can name a raw file instead, and `fm.pcm`
remains the fallback when no ALSA device exists. `test-accessory` checks the
file source, and `test-present` checks that the menu records
`alsa:plughw:0,2`.

## What it cannot do

- **Authentication.** Every RF Tuner command requires authentication in the
  protocol, and a real remote has Apple's authentication chip. This accessory
  declares the unauthenticated option (device ID 0). A firmware whose
  accessory policy requires authentication then refuses the RF Tuner lingo, so
  its Radio menu never appears and the accessory only sees ACK 0x04 or
  nothing at all. No software can stand in for the chip.
- **HD radio.** The tuner is FM only; HD data, HD seeks and HD program
  services are refused, as the capability answer says.
- **Raw RDS mode.** Parsed RadioText and service name only; setting the raw
  mode is refused.
- **Tuning the hardware.** The Y2 kernel exposes the MT6627 at
  `/sys/devices/platform/18070000.connectivity/fm/{power,frequency,signal,scan}`.
  The virtual remote writes `power` and `frequency` when the guest sends
  `SetTunerCtrl` and `SetTunerFreq`, so the tuner screen and the capture follow
  the same station. The first Y2 revision has the chip but receives no stations;
  there the search finds nothing and no software can change that. A test points
  `PODIUM_FM_SYSFS` at a directory, and the writes are checked in `test-dock`
  and `test-present`.
- **Volume and EQ.** The tuner is one capture source. Its sound enters the
  guest's own radio path, so the guest's volume, pause and any EQ it applies run
  where they always do. The host does not add a second volume or EQ.
- **A real iOS device.** This is a 30-pin accessory for the iPod firmware,
  not an iOS accessory; iOS devices do not use this lingo set.

## Checking it

The Quick Menu rows are checked by `test-present.sh`, which compiles the
menu, replays keys and checks the USB connection page, the FM Radio
Off/On/Alt choice, the Alt Continue/Back prompt and the ctl actions.

`firmware/poc/tests/test-dock.sh` compiles `dock.c` and `acc.c` with the
host compiler and plays the guest's side by hand: framing and its errors,
the identification and its answers, the capabilities, every tuner command and
the state file (including the frequency the menu recorded surviving a
power-on), RDS text and its two notification paths, a seek that stops on a
station, one that uses a re-read station list and one that is refused, the
3.5mm jack alone, a power-off that *keeps* the remote, the menu's row off
that removes it, the capture path following the menu, the snapshot, and
silence while detached, and the car-stereo profile (62 packets of checks
in all, `test-dock.sh`, 2026-12-03). `tools/build-poc.sh` builds the runner
with these files (exit 0, 2026-12-03).

`sh -n` checks the script and `test-accessory.sh`/`test-power.sh` still
pass with `acc.c` calling the remote's presentation. `test-present.sh` checks
that the menu's FM row powers and tunes the host sysfs. What is **not** checked
anywhere: the UART's registers and interrupt line (dev_soc.c needs the whole
machine to link, so only its syntax is checked on the host), and any run
against a real retail firmware in `PODIUM_GUEST=retail` with the Y2's FM
hardware, so the Radio menu appearing, the sound on a player and the
authentication refusal are unverified.

## Iridium FM player (tested on the Y2, 26 December 2026)

When the emulated Apple Radio Remote does not drive the guest (Rockbox and its
forks, or when FM mode is set to `alt`), the Quick Menu **FM Radio** row
opens Iridium's own FM player instead:

- The row appears only while a plug is in the 3.5 mm jack (the cable is the
  antenna). With no plug there is no row and no emulated accessory.
- The front end (`podium-emulator.c`) handles `/run/podium/fm-request`:
  asks once with `podium-radio --fm-confirm` ("Start FM radio? Media playback
  on your iPod stops while the radio plays."), stops the guest, runs
  `podium-radio --fm`, and starts the guest again when the player exits.
- `--fm` keeps the screen lit, powers and tunes the tuner through
  `podium-radio-ctl`, captures `plughw:0,2` with `arecord` and plays it with
  `aplay`. Keys: Up/Down seek, Left/Right tune 100 kHz, Select opens the
  Stations list, Play opens **Music plays on**, Menu asks "Stop FM radio?".
- Output pins are set by raw control name (`amixer cset name="Headphone
  Switch" on`) after the players stop, with a retry while the card answers
  EBUSY. The Y2 driver (`y2-cs43131.c`, `y2_output_put`) refuses
  `Speaker Switch on` while the headphone plug is in, so a `speaker` route
  falls back to the wired headphones and the page shows **Playing on: Wired
  headphones**. Bluetooth routes target their BlueALSA PCM (not tried on the
  device yet).
- The player matches the active Iridium Light/Dark theme and accent.

Checked on the Y2 on 26 December 2026 (evidence
`docs/evidence/2026-12-26-fm-radio/iridium-fm/`): the confirm dialog, FM page
at 106.4 MHz with signal bars, Stations list and station choice, Right/Left
tune, Up/Down seek, exit confirmation, "fm: radio finished; guest restarted"
in the emulator log, screen staying lit on the FM page, and microphone
recordings beside the Y2: mean -26.7 dB while playing vs -41.3 dB after
stopping.

Still unconfirmed on the Y2: the native emulated Apple Radio Remote itself, and
internal-speaker output while the antenna plug is in (refused by the kernel
driver above). In the 26 December test the guest read our UART frames but sent
no TX/ACK. The 27 December dock change retries identification with a legacy
Identify when the guest drops IDPS and stops when the guest answers; in the
Colima test rig the guest then entered the authentication exchange but
returned status 0x07 because iap-auth-bypass did not bind in that test disk.
The Y2 has the seeded iap-auth-bypass extension, so live confirmation is still
needed.

## Three FM modes, the Y2 Radio extension and the Rockbox plugin (28 December 2026)

The single FM layer now has three owner-facing modes:

| Mode | What runs | How it is reached |
|---|---|---|
| **Off** | nothing; the emulated Radio Remote is withdrawn | Quick Menu > FM Radio > Off (default for the iPod software) |
| **On** | the emulated Apple Radio Remote is attached and the iPod's own Radio row appears (live Y2 check pending) | Quick Menu > FM Radio > On |
| **Alt** | the Y2 Radio extension's native Classic Radio screen while the guest runs, or Iridium's Classic Radio player (`podium-radio --fm`) as fallback | Quick Menu > FM Radio > Alt (default for Rockbox and its forks) |

The Quick Menu row is offered only while a plug is in the 3.5 mm jack, because
the cable is the FM antenna. Selecting **Alt** asks `Continue / Back`, stores
`alt`, then `fm-open` writes `/run/podium/fm-request`; the front end asks
`--fm-confirm`, stops the guest, runs the FM player, and starts the guest again.
When FM is already Alt with a jack and a tuner, `--fm-confirm` and the Quick
Menu Alt path go straight to the player without a second prompt.

`podium-radio-ctl` speaks the canonical `off`, `on`, `alt` names on `fm-mode`
and `fm-state`, and still reads the old `native` (on) and `iridium` (alt)
state-file values. Setting `on` attaches the Radio Remote only when the tuner
is present and the 3.5 mm jack has a plug; `off` and `alt` detach it. `fm-open`
succeeds only when the mode is `alt`, the jack has a plug and the tuner or
capture source is present. The runner's two `0x101` tables (`classic.c` and
`s5l8702.c`) answer operations 46 `fm-state`, 47 `fm-mode` and 48 `fm-open`,
plus the tuner operations 51 `power`, 52 `tune`, 53 `seek`, 56 `audio` and
57 `RDS` used by the extensions below.

### Y2 Radio extension (RepriseOS)

`repriseOS-extensions/extensions/y2-radio` (packaged as `y2-radio.rvx`, seeded
in `firmware/guest/classic-2.0.5/extensions/`) replaces the earlier `fm-radio`
package. `iridium-reprise-sync` retires the default `fm-radio.rvx` once when
the seed carries `y2-radio.rvx`, so an upgraded card has only the new Radio
row (a copy the owner installs later with another hash is kept). It adds a
**Radio** row in the Main Menu position of Apple's own Radio
row and a radio indicator in Now Playing. It reads `fm-state` on a timer and
shows both only when the `.y2` host marker is present, `available=1`, `jack=1`
and `mode=alt`. On a real iPod Classic the marker is absent, so the extension
makes no host calls and shows neither row nor indicator. The host marker is
written by `iridium-reprise-sync` (and `tools/make-firmware-disk.py`).

Choosing **Radio** tries the stock OSOS 2.0.5 Radio screen through the UI
registry: `create_screen(registry, Radio_Screen 0x0dad0abe,
Radio_Screen_Default 0x0dad0abf, 0)` and `rv_controller_push` on the extension
context's controller (the same SDK path used by cover-grid and album-artists).
While that screen runs, the extension hooks `TRadioCntlr`'s property getter
(vtable slot `0x089899f8`, expected `0x08110924`) and tuner provider (vtable
`0x089afd68`; availability/power/tune/seek up/seek down at `0x089afd88`,
`0x089afd8c`, `0x089afda8`, `0x089afdb4`, `0x089afdb8`) and answers them from
`podium-radio-ctl` through the runner's FM operations. If the native screen
cannot be created, it falls back to `fm-open`, which opens the Iridium Classic
Radio player (`podium-radio --fm`).

Package history: `064e886d` / `d6772fcc` briefly put wrong `+0x800` vtable
addresses (`0x0898a1f8`, `0x089b0568`) and a raw navigator push into the
11,832-byte `5fafc9c6...` RVX; those addresses came from a stale
`arm-disasm` body offset and are not the Radio vtable. Commits `f9508bfc` and
`1ad72235` restore the original `da118fcd` addresses above, push with
`rv_controller_push`, and seed the rebuilt 11,828-byte SHA-256 `571f3b31...`
RVX in the guest and own package. Do not ship `5faf...` or `3ff8...` copies.

A second fallback cause found live on 28 December: the Y2 card's
`/Reprise/Extensions` contained both the retired `fm-radio.rvx` and
`y2-radio.rvx`. The old extension's Radio row only calls `fm-open` (the
Classic Radio player), which looked like Y2 Radio falling back. Commit
`9b5ca59d` retires the known old `fm-radio.rvx` when `y2-radio.rvx` is seeded,
with a test (the same pattern as folder-sync and credits). The panel captures
taken during that check are in `docs/evidence/2026-12-28-y2-radio/`; the old
prompt also shows that the Y2 still had the old `podium-radio` without the
Alt-ready skip. Direct live proof of the native Apple Radio screen with the
corrected build and retired old extension is still pending.

### Rockbox plugin

`firmware/rockbox-plugins/fm_radio.c` builds `fm_radio.rock` (8,276 B, SHA-256
`c282f218...`) with the native Rockbox 4.0 `ipod6g` ABI. It draws in the
current Rockbox theme's colours and font and tunes the Y2 tuner directly
through ops 46 (state), 51 (power), 52 (tune), 53 (seek), 56 (host audio) and
57 (RDS) while Rockbox keeps running; on an older host it falls back to
`fm-open`. It never patches Rockbox core. Under **Plugins > Applications > FM
Radio** it says why when headphones are missing, the tuner is missing, or the
mode is Off/On. The plugin is packed as a native Rockbox add-on for matching
builds (`install-vpod.py` checks its header before installing) and in the
Rockbox add-on catalog. Stock Rockbox 4.0 (the Rockbox-6G flavour) matches and
gets `fm_radio.rock`. RockPod uses plugin API 280 and does not get this
plugin; PodBox 26.12.19 has no plugin loader. In those forks the owner still
reaches FM Alt from the Quick Menu's **FM Radio** row.

Forks whose plugin ABI differs get a tiny generated add-on that opens
hypercall page 7. The runner accepts page 7 (`cpu.c`) and the front end routes
it through `podium-radio-ctl fm-open`, so mode, jack and tuner checks are the
same as for `fm_radio.rock`.

### Alt-mode Classic Radio screen

The Alt-mode screen in `podium-radio --fm` uses the extracted OSOS 2.0.5 Radio
art (`firmware/poc/iridium-fm-art.h`, generated by `make-iridium-fm-art.py`):
`Background_LightBlue`, the status bar and Radio title, the 3-stroke frequency
digits and MHz, the tuning ticks and current marker, the signal and scanning
frames, the bottom bar, and the RDS rectangle, all at the resource-bank
coordinates. The tuning layout appears after tuning and returns to the RDS
listening layout. Evidence and reference renders are in
`docs/evidence/2026-12-27-fm-radio-re/`. This screen is also the fallback when
Apple's native Radio screen cannot be created.

Host checks on 28 December 2026:

- `firmware/rockbox-plugins`: `make test` passes, including 70 checks in
  `test_fm_radio`; `fm_radio.rock`'s header matches stock Rockbox 4.0 ipod6g.
- `repriseOS-extensions/extensions/y2-radio/tests/test_fm_state.c` passes;
  `test-y2-host`, `test-own-extensions` and `test-extension-catalog` pass.
- `firmware/poc/tests/test-present.sh` passes the mode, jack, attach/detach and
  `fm-open` checks, the Quick Menu and Classic Radio screen checks, and the
  Alt-ready `--fm-confirm` no-second-prompt regression.
- `tools/classic-inputs` (35 files) and `tools/site-check` (31 pages) pass.
- Colima `test-s5l8702.sh` passes (`s5l8702 unit tests: PASS`) after the
  direct-view overlay fix in `27eecd1a`; `test-own-extensions` passes with the
  571f seed and package (`1ad72235`).

Live Y2 testing of the corrected native Radio screen (`571f3b31`) with the
retired `fm-radio.rvx` removed, the Now Playing indicator, and the Rockbox
plugin GUI is still to be completed. The earlier Y2 check was the old
`fm-radio.rvx` row on the card and fell back to the old prompt, as recorded in
`docs/evidence/2026-12-28-y2-radio/`.
