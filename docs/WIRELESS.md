# Wireless audio

The player can send the audio it is already playing to a network receiver over
Wi-Fi. The guest firmware, Reborn and the Rockbox builds keep their own UIs,
audio paths and settings; the sender is a Linux-side extension around them.

## What runs

- `podium-wireless` discovers and drives receivers. It speaks AirPlay 1 /
  RAOP (PCM `L16`), DLNA/UPnP AVTransport and Google Cast.
- `podium-wireless-tap.so` is preloaded into the `aplay` sink used by the guest
  front end and into Reborn. It copies each ALSA `snd_pcm_writei` block to
  `/run/podium/wireless.sock` without ever blocking the player. The sender
  binds that socket only while a target is selected.
- `podium-radio` draws the extension menu; `podium-radio-ctl` performs every
  action. The menu entries are **Tools > Wireless audio** in Iridium and
  **Wireless audio** on the vPod radio top page. The page lists the discovered
  protocol and name; Center sends to the receiver, Menu stops and returns.

The sender keeps running after the menu closes, so local playback and the
network stream continue together. Stopping the sender leaves local playback
untouched.

The page as it renders on the player's panel, before a receiver is chosen:
status idle, the discovered `Living Room TV` listed with its protocol `dlna`.
The frame is 480x360, a copy of the panel's own buffer rather than a photograph;
the repository does not record which host took it (see the folder's README).

![The Wireless audio page on the Y2 panel: Status idle, the Living Room TV DLNA receiver, Search for receivers, Stop sending, Done](evidence/panel-20261201/wireless-audio.png)

## Per-fork configuration

The active foreground system is read from `/data/podium/mode` (or
`PODIUM_MODE`) and selects an extension-state directory. This status is
separate from each system's own settings, which are not changed.

| Foreground system | Mode value | Extension directory |
| --- | --- | --- |
| vPod OS (retailOS) | `ipod` | `/data/podium/config/ipod` |
| stock Rockbox | `rockbox` | `/data/podium/config/rockbox` |
| Rockbox fork `id` | `rockbox:id` | `/data/podium/config/rockbox-id` |
| Reborn | `linux` | `/data/podium/config/reborn` |

Each directory contains:

```text
audio-route          ALSA PCM for this fork (Bluetooth receiver, etc.)
wireless/
  devices.tsv        discovered receivers
  state              idle, connecting, sending or error
  log                discovery log
  start.log          sender log
home/                HOME for extension tools
state/ cache/ share/ XDG_STATE_HOME, XDG_CACHE_HOME, XDG_DATA_HOME
```

`PODIUM_CONFIG_DIR` overrides the selection. The front end, `podium-reborn`
and `podium-wireless` all export the same contract, and `podium-radio-ctl`
applies the same mode mapping. A receiver list or route selected in one fork is
therefore invisible to another.

The systems' own configuration stays where it was: retailOS on its virtual
disk, Reborn in `/data/reborn`, stock Rockbox in `.rockbox` and forks in
`.rockbox-<id>` on the vPod drive. The stock start scripts and the images are
not modified.

## Discovery and manual addresses

The sender answers both SSDP and mDNS. DLNA/UPnP devices are found over SSDP;
AirPlay/RAOP and Cast devices over mDNS (`_raop._tcp` and
`_googlecast._tcp`). Discovery is passive and bounded. A receiver can also be
entered directly in the Wireless page:

```text
airplay:HOST:PORT
cast:HOST:PORT
dlna:http://HOST:PORT/description.xml
```

This is the reliable path for a receiver that answers HTTP but not multicast.
AirPlay needs the receiver to advertise PCM (`cn=0`) and to accept an
unencrypted stream (`et=0`); the sender reports a clear error instead of
guessing a codec or key. Cast uses TLS on port 8009, the default media
receiver (`CC1AD845`), and the same live WAV URL. The sender sends a Cast
heartbeat every three seconds while a media session is open; a receiver that
closes the control channel after `PLAY` would otherwise look healthy while
the HTTP stream is still running.

## Commands

```sh
podium-wireless --discover [--timeout MS]
podium-wireless --send ID [--test-tone] [--renderer URL] [--raop HOST:PORT] [--cast HOST:PORT]
podium-wireless --stop
```

The menu uses the same daemon through `podium-radio-ctl wireless-list`,
`wireless-state`, `wireless-start ID` and `wireless-stop`.

## Test receiver

`tools/wireless-test-receiver.py` is a dependency-free host-side DLNA
renderer and AirPlay/RAOP receiver with an audio probe. It answers SSDP,
serves a MediaRenderer description and AVTransport control, fetches the
sender's live WAV, and measures the PCM. It also answers the RAOP RTSP
handshake and measures the L16 RTP stream. The final line is
`RECEIVER_AUDIO_OK` (DLNA) or `RECEIVER_RAOP_AUDIO_OK` (AirPlay) only when
non-silent samples arrived.

`tools/cast-test-receiver.py` is the Cast v2 counterpart. It terminates TLS
on port 8009, decodes the CASTV2 protobuf framing, answers `LAUNCH` with a
`RECEIVER_STATUS` and `transportId`, answers `LOAD`/`PLAY` with a
`MEDIA_STATUS`, fetches the sender's WAV URL, answers heartbeats, and reports
`RECEIVER_CAST_AUDIO_OK`. It generates a temporary self-signed certificate
with `openssl` unless `--cert` and `--key` name one.

```sh
python3 tools/wireless-test-receiver.py --http-port 18080 --raop-port 5000
python3 tools/cast-test-receiver.py --port 8009 --expect-hz 440 --tolerance-hz 5
```

Use port 18080 if 8080 is already occupied. The receiver advertises its host
address, so choose **Iridium Test Renderer** on the player. For AirPlay,
publish the RAOP service on the same host:

```sh
avahi-publish-service --no-reverse "Iridium Test RAOP" _raop._tcp 5000 \
    "cn=0" "et=0" "tp=UDP"
```

For Cast, publish the `_googlecast._tcp` service (the sender also accepts
`cast:HOST:PORT` directly):

```sh
avahi-publish-service --no-reverse "Iridium Test Cast" _googlecast._tcp \
    8009 "id=iridium-test-cast" "fn=Iridium Test Cast" "md=Chromecast" "ve=05"
```

The receiver's log shows one line per received second (frames, bytes, peak,
RMS and test-tone frequency). The final Cast measurement uses normalized
autocorrelation over the captured left channel: raw zero crossings are not
reliable on a quiet, quantized tone because near-zero samples add crossings.
Pass `--expect-hz` and `--tolerance-hz` to make that a pass/fail check (the
Cast test receiver defaults to no expected tone).

On the player, with the host receiver running, the page can be exercised
without touching the panel by giving it scripted keys and a picture folder:

```sh
PODIUM_RADIO_TEST=/tmp/radio-ui PODIUM_RADIO_KEYS=s \
    /usr/bin/podium-radio wireless
LD_PRELOAD=/usr/lib/podium-wireless-tap.so \
    /usr/bin/aplay -q -D default /tmp/wireless-tone.wav
```

For AirPlay, use the receiver address directly (the page's **Add by
address** does the same through `podium-radio-ctl`):

```sh
/usr/bin/podium-radio-ctl wireless-start airplay:192.168.1.253:5000
LD_PRELOAD=/usr/lib/podium-wireless-tap.so \
    /usr/bin/aplay -q -D default /tmp/wireless-tone.wav
/usr/bin/podium-radio-ctl wireless-stop
```

The receiver is a development tool and is not installed in the flashable
package.

## Verified

Host sender to the test receiver: SSDP found `Iridium Test Renderer`; the
receiver fetched `/stream.wav` and measured **436,224 frames (1,744,896
bytes), peak 5999, RMS about 4242**, ending `RECEIVER_AUDIO_OK`. The same
discovery listed the real Living Room TV and XBOX. Host AirPlay to the RAOP
receiver completed OPTIONS, ANNOUNCE, SETUP and RECORD and measured
**392,480 frames (1,569,920 bytes), peak 5999, RMS 4240, ~439 Hz**.

Live Y2, through the actual Wireless menu page with scripted keys: discovery
listed **Iridium Test Renderer**, XBOX and **Iridium Test RAOP** (SSDP and
mDNS), the page wrote four menu frames, and selecting the renderer published
`sending DLNA Iridium Test Renderer`. A WAV played through the player's
default ALSA sink with the tap; the receiver measured **575,488 frames
(2,301,952 bytes), peak 5999, RMS 3014**, ending `RECEIVER_AUDIO_OK`; local
`aplay` returned 0 during and after sending.

Live Y2 AirPlay to the RAOP receiver: the sender published `sending AirPlay
192.168.1.253` and the receiver measured **246,400 frames (985,600 bytes),
peak 5999, RMS 4167, ~439 Hz** while local `aplay` returned 0. The previous
Living Room TV test reported `CurrentTransportState=PLAYING`, `Status=OK` and
`Speed=1`.

Cast was tested against a receiver run on the host. The sender and receiver
completed TLS, `CONNECT`, `LAUNCH`, `LOAD`, `PLAY` and the heartbeat exchange.
The host test-tone run measured **436,224 frames (1,744,896 bytes), peak 5999,
RMS 4240, ~439 Hz** and ended `RECEIVER_CAST_AUDIO_OK`.

Live Y2, through the actual Wireless page, selected the Cast row while Reborn
was playing the real track `B.I.G` (track 333 of the test library). Reborn
reported `state=playing`, `output_format=S16_LE` and advanced from 29,299 ms
to 50,987 ms while the page showed `sending Cast Iridium Test Cast`. The
first run measured **809,984 frames (3,239,936 bytes), peak 368, RMS 114.3,
~1,486 Hz zero-crossing estimate**, but the receiver's idle TLS control read
timed out after 18 seconds. After adding the heartbeat and restarting the
sender with playback already running, the clean run measured **950,272 frames
(3,801,088 bytes), peak 368, RMS 159.2, ~3,510 Hz zero-crossing estimate** and
ended `RECEIVER_CAST_AUDIO_OK`; the varying frequency is the music, not a
test tone. Reborn continued playing at 183,076 ms after `podium-wireless
--stop`, and heartbeats kept the control channel open through the clean run.
Local `aplay` was not used for this run; the local path was Reborn's own
`S16_LE` ALSA output, which continued during and after the send.

The final deterministic Cast run used a 60 s, 44.1 kHz stereo MP3 containing
a 440 Hz tone, played through Reborn's own queue (track 221), not through
`aplay` into the default sink. The receiver measured **693,248 frames
(2,772,992 bytes), peak 177, RMS 124.6, 438.4 Hz**; the autocorrelation check
against the expected 440 Hz with 5 Hz tolerance reported `result=OK` and the
receiver ended `RECEIVER_CAST_AUDIO_OK`. Reborn reported `S16_LE` ALSA output
with no resampling and advanced from 6,896 ms to 14,942 ms during the send and
to 17,950 ms after `podium-wireless --stop`; the sender ended `idle`. The
Reborn library held 220 tracks immediately before and after the run, with
SHA-256 `a2e213861778b7e258ca3c5a6323d21503dfe3c82e722fa87b43b8375669f7e9`.
The 220-row manifest (id, source, path, filename, size, mtime, deleted) was
byte-for-byte unchanged too, SHA-256
`82a17c54a450aed4f3d0ddbbc4645320185dcc9ae7a2579a974867eaf2ee5aea`.
The older backup with 332 rows is a pre-existing stale snapshot, 112 tracks
larger; it was not used to restore the live library.

A later live pass repeated the whole path from the actual Wireless page with
Reborn on the real hardware sink and only the shipped ALSA tap. Discovery
listed XBOX, a MacBook Air RAOP service and Iridium Test Cast; two Down
presses plus Select moved from XBOX to the Cast row and the page showed
`Status: sending Cast Iridium Test Cast`. Reborn's ALSA PCM was `RUNNING` at
`hw:CARD=Y2Audio,DEV=0`; after `podium-radio-ctl wireless-stop` the sender was
`idle`, the tap listener was closed and Reborn was still playing (position
101,773 ms). The Cast receiver ended with `stream closed: frames=742,400
bytes=2,969,600 peak=30094 rms=9908.6 freq~2004.5 Hz` and
`RECEIVER_CAST_AUDIO_OK`. The receiver was on `192.168.1.253:8009`.

The only shipped pass/fail automated suite is the host DRAM-backing test:
`bash firmware/.cache/poc/test/run-dram-backing-tests.sh` exited 0 with
`ALL PASS` (memfd, ashmem/anon/none refusal, file A/B and anon probe cases).
There is no project `make check`/`make test` target and no project Python test
suite.

## Not done

- No physical Cast speaker was available on this LAN. The Cast receiver above
  is the protocol/audio proof; real-hardware quirks (vendor certificate or
  codec policy) are not exercised.
- The receiver's own local playback is not audible to the sender; it is
  proven by the receiver-side measurements and Reborn's own playback status.
- The local speaker was not listened to remotely; Reborn's ALSA sink kept
  reporting `S16_LE` and advancing after the sender stopped.
- The menu draws on `/dev/fb0`; the GPU presenter remains selectable through
  `PODIUM_GPU=1`, with the CPU scaler as the default.
