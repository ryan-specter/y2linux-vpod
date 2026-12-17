# Podium conduit PoC

Temporary user interface for the player while the Apple-firmware runtime is
being built. It replaces the music-player GUI as the thing that owns the panel,
without changing the Y2Linux platform underneath.

## What it does

`podium-conduit` maps `/dev/fb0`, draws a self-test screen, and reads every
`/dev/input/event*` node. Wheel steps and key presses are counted, the last
event is shown, and a marker moves so the display and input paths can be
confirmed over SSH.

If `/usr/bin/podium-emulator` exists and is executable, the conduit starts it
with `/dev/fb0` as its argument and supervises it. That is the hand-off point
for the real runtime; the conduit deliberately does not know how the emulator
draws or reads input.

## Files

- `podium-conduit.c` — the conduit. Static ARM binary, no runtime libraries.
- `S90conduit` — init script installed as `/etc/init.d/S90conduit`. It stops
  the stock interface's supervisor and both early splash processes, then starts the
  conduit.
- `podium-conduit` — compiled binary, produced from the source above.
- `podium-emulator.c` — the runtime front end. It starts the guest, presents
  its 320x240 frames at 480x360, and forwards the wheel and buttons.
- `iridium-gpu.c`, `iridium-gpu.h` — the optional Lima/EGL presenter used by
  the front end, with the CPU/fbdev fallback kept in `podium-emulator.c`.
- `podium-gpu-probe.c` — the surfaceless EGL/GLES readback probe used to prove
  the Mali-400 driver on the player.
- `podium-emulator` — compiled front end, installed at
  `/usr/bin/podium-emulator` and started by the conduit.
- `podium-emulator-test.c` — the synthetic 320x240 panel/input harness; a
  development tool, not the runtime.

## Build

`tools/build-poc.sh` builds the runtime, selector, front end, library, and helper
programs for ARMv7 (using a cross compiler on `PATH` or a Debian container;
outputs stay out of git). Or directly with a toolchain in
`firmware/.cache/tools/arm-gnu-toolchain-*/bin/arm-none-linux-gnueabihf-gcc`.

```sh
arm-none-linux-gnueabihf-gcc -O2 -static -Wall -Wextra \
    -o firmware/poc/podium-conduit firmware/poc/podium-conduit.c
arm-none-linux-gnueabihf-strip firmware/poc/podium-conduit
arm-none-linux-gnueabihf-gcc -O2 -static -Wall -Wextra \
    -o firmware/poc/podium-flagdisk firmware/poc/podium-flagdisk.c
arm-none-linux-gnueabihf-strip firmware/poc/podium-flagdisk
```

## File flags (SSH and future switches)

The player watches a few empty files at the root of the volumes the owner can
already reach. A file present means the switch is on; its contents are ignored.
The watcher (`podium-flags`, started by `S51podium-flags`) looks every two
seconds, so no reboot is needed.

Where to put a flag:

- `/media/sd/<name>` — the microSD card's FAT32 partition, the volume MTP
  shows. In the KDE client it is the `Y2 -> SD Card` storage; its root is the
  card root, not the device root. This source is live, so a file added or
  removed over MTP applies at once.
- The iPod disk's data-volume root — the FAT32 volume visible in iPod/Rockbox
  USB disk mode. The player kernel has no loop device, so the flag is imported
  by `podium-flagdisk` when `podium-usb disk off` releases the disk at the end
  of disk mode; it applies before the guest and the conduit start again.
- `/data/podium/flags/manual/<name>` — for a shell, no card needed.

`ssh_no` wins over `ssh_usb_no`:

| File | Effect |
| --- | --- |
| `ssh_no` | SSH off over USB and Wi-Fi |
| `ssh_usb_no` | SSH on Wi-Fi, off over USB |
| `ssh_on` | SSH on both, overriding the negative files |
| `wifi_ssh_guest` | keep Wi-Fi SSH up while a vPod owns USB (only lifts the guest suppression; `ssh_no` wins) |
| neither | SSH on both |

`keep_awake_usb` is not an SSH switch. With it present, the front end sends the
guest one wheel nudge every 20 s while the player has USB or charger power, so a
test or a panel capture finds a live screen. The nudge is a detent down and a
detent up: a measured host run of the Classic machine shows a still touch does
not wake its backlight while a detent does, and the pair returns the wheel to
its starting position, so the selection ends where it started. The cost is two
bytes per period and nothing else. Settings > Keep screen on (USB) writes the
same file.

An image built with `--ssh-on` also carries `wifi_ssh_guest`, so the owner
can reach the player over Wi-Fi while a guest has the USB port. Wi-Fi SSH is
a separate listener from the platform's USB one; the switch only decides
whether `podium-flags` holds it down during a guest.

The Wi-Fi listener is a second Dropbear bound to the current `wlan0` IPv4
address (`-p <address>:22`), so the USB listener (`10.42.0.1:22`, the platform's
`S50dropbear` supervisor) is independent and can be stopped without a
firewall. The watcher rebinds the Wi-Fi listener if DHCP changes the address.
The stock USB supervisor is restarted by `S90conduit` after a conduit restart;
it runs `podium-flags apply` first, and the watcher re-applies the flags, so a
flag is not undone.

The watcher is single-instance: it takes `/run/podium-flags.lock` with an
atomic `mkdir` (and cleans a stale lock once its pid is dead).
`S51podium-flags` starts only the watcher, whose first pass applies the flags;
`S90conduit` may start it too at boot. The lock lets exactly one win, so a
cold boot cannot start two Wi-Fi Dropbears or clobber
`/run/podium-ssh-wifi.pid`. The boot's Wi-Fi interface appears at about 21 s;
the watcher retries until `wlan0` has its IPv4 address, then binds the Wi-Fi
listener without a hand-started service.

Removing the file restores the listeners within about two seconds. `ssh_no`
removes the network path used to change it: recover with MTP (the card root) or
USB disk mode (the iPod disk root), which do not depend on SSH. The watcher and
MTP keep running while SSH is off.

`podium-flags status` prints the flag sources, the Wi-Fi address, both
listeners and the watcher; `podium-flags apply` applies a change immediately.
The same watcher is the place to add a debug or performance switch: add a
`present <name>` check in `apply` and the action it controls. Name debug
switches so the no-file default is the fast path (for example `trace_no`); the
watcher only wires the two SSH names today. Existing debug knobs in the front
end and runtime remain environment variables until a consumer is added.

## Development runtime test

`podium-emulator-test` is a temporary on-device harness, not the Apple runtime.
It renders a 320x240 frame, bilinearly upscales it 1.5x to the panel's 480x360,
reads the wheel and buttons, and can capture the exact panel buffer. It is a
development tool and is not installed in the flashable package.

```sh
CC=firmware/.cache/tools/arm-gnu-toolchain-*/bin/arm-none-linux-gnueabihf-gcc
$CC -O3 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -static \
    -Wall -Wextra -o firmware/poc/podium-emulator-test \
    firmware/poc/podium-emulator-test.c
firmware/.cache/tools/arm-gnu-toolchain-*/bin/arm-none-linux-gnueabihf-strip \
    firmware/poc/podium-emulator-test
scp firmware/poc/podium-emulator-test root@10.42.0.1:/data/dev/
```

Stop the conduit, run the harness for a fixed time, and capture a frame:

```sh
y2 ssh 'kill -TERM $(pidof podium-conduit); sleep 1; \
  /data/dev/podium-emulator-test --seconds 5 --capture /data/dev/frame.raw /dev/fb0'
```

The captured frame is raw 480x360 XRGB8888 with 1920-byte rows. To exercise the
conduit hand-off, place an executable at `/usr/bin/podium-emulator` that runs
this harness; the conduit passes `/dev/fb0` as its first argument and supervises
the child. Remove that file when done: the real runtime will occupy the path.

## Runtime front end

`podium-emulator` is the process the conduit starts at
`/usr/bin/podium-emulator`. It owns the panel and the input devices, starts
the guest runtime as a child, reads the runtime's 320x240 RGB565 frame pipe,
and presents each frame at 480x360. The default is the two-pass 1.5x CPU
bilinear scale and `/dev/fb0` pan: it measured lower CPU and latency than the
GPU path on this hardware. `PODIUM_GPU=1` selects the Lima presenter (guest
RGB565 texture, scaled quad, readback, MediaTek KMS page flip); any EGL/GBM/KMS
setup failure falls back to the CPU path, and `PODIUM_GPU_FAIL=1` forces that
fallback for a test. Wheel
detents become `q`/`e`, the five buttons become the runtime's press/release
bytes, and the Y2 battery state is forwarded as the runtime's power message.

Guest upscaling is on by default (the 1.5x 480x360 bilinear path above).
Press Prev, Next and Play/Pause together to toggle it off and see the native
320x240 frame drawn 1:1 in the centre of the panel with black borders; the
same chord brings it back. The CPU and GPU presenters both honour the setting.
The choice persists in `/data/iridium/upscale` (`1` on, `0` off; a missing or
unreadable file means on). The Y2 Control Center's Dev/Debug tab toggles it
through `iridium-ctl upscale on|off`, and `/run/podium/panel-state` reports
`upscale=0/1`.

The guest runtime is a separate program supplied locally at
`/data/podium/guest/runner-y2`; its OS image, firmware partition and virtual
disk live beside it. The front end does not contain Apple code and does not
run guest instructions itself. Audio is deliberately not routed yet: the
runtime's PCM output is discarded so playback cannot block the boot.

The front end stops the guest if it has not presented a frame within ten
minutes of running time (`PODIUM_BOOT_TIMEOUT`; 0 disables it) and leaves
`GUEST DID NOT START` on the panel, so an early-boot loop cannot pin a core
forever. During that boot it pauses the guest at 66 °C and resumes it at
56 °C (`PODIUM_THERMAL_HIGH` / `PODIUM_THERMAL_LOW`, millidegrees), which
keeps a multi-minute first boot below the handheld's thermal limit. It keeps
the runtime snapshot between starts so a long first boot can resume;
`PODIUM_COLD_BOOT=1` discards the snapshot. The generated volume defaults to
32 MB with 32 MB free; `PODIUM_DISK_MB` and `PODIUM_FREE_MB` override that
for a larger library.

```sh
CC=firmware/.cache/tools/arm-gnu-toolchain-*/bin/arm-none-linux-gnueabihf-gcc
$CC -O2 -marm -march=armv7-a -Wall -Wextra -Wno-unused-parameter \
    -I/tmp/y2-gpu-include -I/usr/include/libdrm \
    -o firmware/poc/podium-emulator \
    firmware/poc/podium-emulator.c firmware/poc/iridium-gpu.c \
    -L/tmp/y2-gpu-libs -Wl,-rpath-link,/tmp/y2-gpu-libs \
    -Wl,-rpath,/usr/lib -Wl,--allow-shlib-undefined \
    -lEGL -lGLESv2 -lgbm -ldrm -lstdc++ -lm -ldl -pthread -lrt
scp firmware/poc/podium-emulator root@10.42.0.1:/usr/bin/podium-emulator
ssh root@10.42.0.1 'chmod 0755 /usr/bin/podium-emulator; \
    /etc/init.d/S90conduit restart'
```

### Lima GPU presenter

The player's Mali-400 MP2 uses Mesa's Lima driver. The image does not ship
`lima_dri.so`, so the matching Mesa 26.2.4 build is installed at
`/usr/lib/dri/lima_dri.so`; the base image already provides EGL, GLES2, GBM
and libdrm. Build the probe and the front end with the same cross toolchain;
the host needs the device's `libz.so.1` and `libexpat.so.1` beside the link
(`/tmp/y2-gpu-libs`), and `expat_external.h`/`libsync.h` in
`/tmp/y2-gpu-include`.

```sh
$CC -O2 -Wall -Wextra -Wno-unused-parameter \
    -I/tmp/y2-gpu-include -I/usr/include/libdrm \
    -o /tmp/podium-gpu-probe firmware/poc/podium-gpu-probe.c \
    -L/tmp/y2-gpu-libs -Wl,-rpath-link,/tmp/y2-gpu-libs \
    -Wl,-rpath,/usr/lib -Wl,--allow-shlib-undefined \
    -lEGL -lGLESv2 -lgbm -ldrm -lstdc++ -lm -ldl -pthread -lrt
MESA_LOADER_DRIVER_OVERRIDE=lima LD_LIBRARY_PATH=/usr/lib \
    /tmp/podium-gpu-probe /data/podium/gpu-probe.ppm
```

The probe reports `EGL 1.5`, `GL renderer: Mali400`,
`OpenGL ES 2.0 Mesa 26.2.4` and a non-trivial readback (65,351
non-background pixels on the Y2). The front end's GPU path uploads the guest
RGB565 surface, draws the scaled quad, reads the result back and copies it
into a 480x360 XRGB KMS dumb buffer; the presenter then page-flips that buffer
through the MediaTek DRM controller. On failure it closes the presenter and
falls back to `scale_frame()` plus the fbdev pan. `PODIUM_GPU=0` disables the
GPU path and `PODIUM_GPU_FAIL=1` forces the fallback for a test.

The page-flip path is real, but on this kernel the display import of the Lima
buffer is not: `card1` rejects the DMA-BUF with `EINVAL`, and the EGLImage FBO
rejects `glReadPixels` with `GL_INVALID_OPERATION`. Rendering to the EGLImage
FBO then times out, and a linear-only GBM allocation wedges Lima. The working
path therefore renders to an ordinary RGBA FBO, reads it back, and copies to
the MediaTek dumb scanout buffer. That copy makes the GPU path **higher**
overhead than the CPU scaler here; the measured 2026-12-01 result over 11 real
guest frames in one boot is:

| Path | CPU/frame | Frame latency |
| --- | ---: | ---: |
| CPU scaler (default) | 12,614 us | 21,592 us |
| GPU presenter (`PODIUM_GPU=1`) | 14,540 us | 23,422 us |
| Forced fallback (`PODIUM_GPU_FAIL=1`) | 12,822 us | 23,539 us |

The GPU path is therefore not a lower-CPU result on this hardware; it is a
working accelerated presentation path with a mandatory MediaTek copy. It is
kept selectable, but the measured faster CPU scaler is the default. The probe,
the GPU-presented frames and the fallback were all checked on the live Y2. A
future kernel that accepts the Lima DMA-BUF on `card1`, or a MediaTek buffer
the GPU can render into directly, would remove the copy.

The runtime log is `/data/podium/run/runner.log`; the front end log is
`/data/podium/logs/emulator.log`. The front end draws `RETAILOS BOOTING` while
the guest has not produced a frame, switches to the guest's frame when one
arrives, and draws `GUEST STOPPED` if the runtime exits without one.

### Current guest state

The locally available 5.5G RetailOS image boots, creates its task set, and
reads the virtual volume, but it has not presented a frame yet. An earlier
interpreter run eventually jumped to the boot-ROM address `0x0f000100`; the
JIT run is still in the task and driver startup at the tested twelve seconds
of wall time, which is only about 1.8 seconds of guest time. The main
remaining blocker is therefore first-boot time, not an immediate fault: the
32 MB volume and the firmware partition are read during this pass at the
emulated CPU's speed.

The JIT now runs on this kernel. The guest cannot map the lowest 8 KiB, so
the generated code checks every guest load/store against `0x2000` and takes
the bus path for page 0; the interpreter remains available with
`PODIUM_INTERP=1`. The frame pipe, scaler and input path are verified with a
synthetic 320x240 frame.

### Guest runtime build

The guest runtime is built from `firmware/runner` by `tools/build-poc.sh`; it
is the program deployed at `/data/podium/guest/runner-y2`, not part of the
flashable package. These flags are the ones the deployment image was built
with, so a rebuild changes only the source edits:

```sh
CC=firmware/.cache/tools/arm-gnu-toolchain-*/bin/arm-none-linux-gnueabihf-gcc
$CC -std=gnu99 -O2 -marm -march=armv7-a -static -D_FILE_OFFSET_BITS=64 \
    -I firmware/runner -Wall \
    -Wl,-Ttext-segment=0x20000000 -Wl,-z,noseparate-code \
    -o firmware/.cache/poc/runner-y2 firmware/runner/*.c
```

ARM mode is required: a Thumb build (`-mthumb`) crashes with SIGSEGV right
after "cpu: JIT on" (2026-12-01), and without `-D_FILE_OFFSET_BITS=64` the
vPod partition's offsets past 2 GiB wrap.

```sh
```

The link address is part of the contract, not a tuning choice. When the kernel
allows it, the runner maps the guest's low 64 MB window (page 0 included) at
address 0, so the runner's own text must not live there. `0x20000000` is clear
of every fixed guest range (the low window, DRAM and its aliases, IRAM). If a
rebuild omits `-Wl,-Ttext-segment`, the ARM toolchain links at `0x00010000`,
inside the page-0 window: `main()` notices the overlap, restarts itself for a
new layout up to 30 times, and exits with `a host mapping uses a guest address
range after 30 starts`. The runtime then never starts; the deploy gate detects
it and rolls back.

At start the runtime names its guest-DRAM backing. The expected line is
`DRAM_BACKING_OK memfd` (followed by `loader: guest DRAM is 64 MB of RAM
(memfd)`): the player's Linux 6.18 kernel has `memfd_create`. The runtime tries
`/dev/ashmem` only if a memfd cannot be created, and it refuses to start if
neither RAM mechanism works; it never falls back to the flash-backed file
except with `DRAM_FILE=1`, which exists for A/B measurement and says so in the
log. `DRAM_BACKING=memfd|ashmem|anon|none|file` forces one path for diagnosis
(`anon` is refused because an anonymous mapping cannot be aliased). The host
proof of every path is `firmware/.cache/poc/test/run-dram-backing-tests.sh`;
this host has no `/dev/ashmem`, so that branch runs against a labelled memfd
shim there. Deploying and measuring on the player is
`firmware/poc/deploy-and-measure.sh`; it also refreshes the trap-tax module
(`S85user-debug`, `y2_udebug.ko`) and records the trap cost, microSD sectors,
guest traps and audio gaps alongside the scroll and audio numbers. Add
`MODE=rockbox:<id> PLAYBACK=0` to measure a Rockbox build from the same command
(its playback route is different, so leave the audio navigation off).

## Root filesystem patch

Work on a copy of the release, never on the release itself. With the conduit
binary and `S90conduit` in the same directory as `Y2ROOT.img`, one debugfs
session applies every change:

```
rm /etc/init.d/S90reborn
write podium-conduit /usr/bin/podium-conduit
write S90conduit /etc/init.d/S90conduit
sif /usr/bin/podium-conduit mode 0100755
sif /usr/bin/podium-conduit uid 0
sif /usr/bin/podium-conduit gid 0
sif /etc/init.d/S90conduit mode 0100755
sif /etc/init.d/S90conduit uid 0
sif /etc/init.d/S90conduit gid 0
```

Then update the `ANDROID` payload's `raw.size_bytes` and `raw.sha256` in
`manifest.json` and run `firmware/build-package.py` against the patched release.
The builder injects the owner key into `Y2DATA.img` and writes the manifest,
sums and flash scripts.

## Flash and test

The package writes only BOOTIMG, RECOVERY, ANDROID and USRDATA. Put the player
in boot-ROM mode (power off, hold both volume buttons, connect USB) and run
`flash-mtkclient.py` from the package with `MTK` pointing at the local
mtkclient.

After boot, the panel shows the conduit screen. SSH is `root@10.42.0.1` over
USB with the key embedded in `Y2DATA.img`; the conduit log is at
`/data/podium/logs/conduit.log`.

## Wireless audio

`podium-wireless` sends the player's 44.1 kHz stereo PCM to a network
receiver over AirPlay 1 (RAOP), DLNA/UPnP AVTransport, or CastV2. The source
is the ALSA tap, so Reborn and the vPod guest keep their own UIs and audio
paths unchanged. The tap is a small `LD_PRELOAD` library (`podium-wireless-tap.c`)
loaded into the `aplay` sink and into Reborn; it copies each `snd_pcm_writei`
to `/run/podium/wireless.sock` without ever blocking the player. The sender
binds that socket only while a receiver is selected.

The menu entry is **Tools > Wireless audio** in Iridium, and **Wireless audio**
on the vPod radio top page. It discovers SSDP/mDNS receivers, starts one,
shows the protocol, and stops it. A receiver can also be entered directly as
`airplay:HOST:PORT`, `cast:HOST:PORT` or `dlna:URL`; this is the reliable path
when a receiver answers HTTP but not multicast discovery.

### Per-fork configuration

The guest firmware, Reborn and each Rockbox build keep their own settings:
retailOS on its virtual disk, Reborn in `/data/reborn`, stock Rockbox in
`.rockbox` and a fork in `.rockbox-<id>` on the vPod drive. The state this
project adds is separate and selected from `/data/podium/mode` (or
`PODIUM_MODE`):

| Foreground system | Mode value | Extension directory |
| --- | --- | --- |
| vPod OS (retailOS) | `ipod` | `/data/podium/config/ipod` |
| stock Rockbox | `rockbox` | `/data/podium/config/rockbox` |
| Rockbox fork `id` | `rockbox:id` | `/data/podium/config/rockbox-id` |
| Reborn | `linux` | `/data/podium/config/reborn` |

Each directory holds `audio-route`, `wireless/` (receiver list, state and
logs), `home/` (`HOME`) and the XDG `state`, `cache` and `share` directories.
`PODIUM_CONFIG_DIR` overrides the selection. The front end, Reborn watcher and
wireless sender export the same contract, so a Bluetooth route or receiver
list selected in one system cannot leak into another. The stock firmware, its
UI, Reborn's start script and the Rockbox images are not modified.

```sh
CC=firmware/.cache/tools/arm-gnu-toolchain-*/bin/arm-none-linux-gnueabihf-gcc
$CC -O2 -Wall -Wextra -D_GNU_SOURCE -pthread -idirafter /usr/include \
    -L/tmp/y2libs -Wl,-rpath,/usr/lib -o firmware/poc/podium-wireless \
    firmware/poc/podium-wireless.c -lssl -lcrypto -lm
$CC -O2 -Wall -Wextra -D_GNU_SOURCE -shared -fPIC \
    -o firmware/poc/podium-wireless-tap.so firmware/poc/podium-wireless-tap.c -ldl
```

The sender links the device's OpenSSL 4 (`libssl.so.4`, `libcrypto.so.4`);
copy those two libraries from the player beside the build for the ARM link,
as this project does not carry them. The installer ships the binaries and the
tap at `/usr/bin/podium-wireless` and `/usr/lib/podium-wireless-tap.so`.

Tested live on the Y2, through the actual Wireless menu page with scripted
keys: SSDP and mDNS listed the test DLNA renderer, the XBOX and a test RAOP
service; selecting the DLNA renderer published `sending DLNA Iridium Test
Renderer`. A WAV through the player's default ALSA sink with the tap arrived
at the receiver as 575,488 frames (2,301,952 bytes), peak 5999, RMS 3014, and
the receiver ended `RECEIVER_AUDIO_OK`; local `aplay` returned 0 during and
after sending. AirPlay to the test RAOP receiver published `sending AirPlay`
and arrived as 246,400 frames (985,600 bytes), peak 5999, RMS 4167, ~439 Hz.
The Living Room TV previously reported `CurrentTransportState=PLAYING`,
`Status=OK` and `Speed=1`. Cast was then proven against a host receiver:
CASTV2 TLS, `LAUNCH`, `LOAD`, `PLAY` and heartbeats completed, and the
receiver measured 436,224 frames (1,744,896 bytes), peak 5999, RMS 4240,
~439 Hz from the test tone. On the live Y2 the actual Wireless page selected
the Cast row while Reborn played track 333; the receiver measured 950,272
frames (3,801,088 bytes), peak 368, RMS 159.2 from Reborn's `S16_LE` audio,
and Reborn kept playing after the sender stopped. The sender deliberately
refuses encrypted RAOP (`et` without 0) and receivers that do not advertise
PCM (`cn` without 0) rather than guessing a codec or key.

The host-side end-to-end proof is `tools/wireless-test-receiver.py`: it
answers SSDP, serves a MediaRenderer description and AVTransport control,
fetches the sender's live WAV, and reports received frames, peak, RMS and the
test tone's frequency. It also answers the RAOP RTSP handshake and measures
the L16 RTP stream. `RECEIVER_AUDIO_OK` and `RECEIVER_RAOP_AUDIO_OK` mean
non-silent PCM arrived. `tools/cast-test-receiver.py` is the Cast v2 TLS
receiver; it answers `LAUNCH`/`LOAD`/`PLAY` and heartbeats, fetches the WAV
and ends `RECEIVER_CAST_AUDIO_OK`. Run them on a computer on the same LAN,
select the matching row in the menu, and watch the logs; `--http-port` changes
the HTTP port if 8080 is occupied. For AirPlay, publish the service with
`avahi-publish-service "Iridium Test RAOP" _raop._tcp 5000 cn=0 et=0`; for
Cast, publish `_googlecast._tcp` or enter `cast:HOST:PORT` directly. The
receivers are test tools and are not installed on the player.

The deterministic live Cast run used a 440 Hz MP3 in Reborn's own queue, not
`aplay`: the receiver measured 693,248 frames (2,772,992 bytes), peak 177,
RMS 124.6 and 438.4 Hz (expected 440 Hz, 5 Hz tolerance), ending
`RECEIVER_CAST_AUDIO_OK`. Reborn advanced from 6,896 ms to 17,950 ms across
the stop. The only shipped automated suite,
`firmware/.cache/poc/test/run-dram-backing-tests.sh`, exited 0 with
`ALL PASS`; the live Reborn library was 220 tracks before and after.

## Guest audio: chunk size and the guest clock

Rockbox and its forks (PodBox, RockPod) played loud static while the Apple
firmware was clean. The capture (`AUDIO_TEE`, raw S16_LE stereo from the
guest's DMA) showed what the guest emitted was already noise, and
`AUDIO_DUMP=1` showed why: the PP502x audio DMA takes its size from the whole
16-bit field of `DMA0_CMD`, and Rockbox's FIQ advances its buffer pointer by
`(cmd & 0xffff) + 4`, while the model masked the field with `0xfffc`. Rockbox
asks for `44100 >> 6` = **689** bytes and then the remaining 335 of its 1 KiB
buffer, so every chunk lost one byte: after the first chunk each stereo pair
straddled two samples, which is the static. The Apple firmware moves 4608-byte
chunks, a multiple of 4, so the mask never showed there.

`dma_bytes()` in `dev_dma.c` now returns the whole field for the I2S channel
and the word-aligned count for every other peripheral. Measured on the player
(after redeploy): the same track's capture went from peak 32768 / RMS 12470 /
spectral flatness 0.78 (noise) to flatness 0.12 (music), the DMA log shows
689 + 335 = 1024 contiguous bytes at 0x4f20 -> 0x51d1 -> 0x5320, and jumps at
the 1024-byte boundaries match the overall median (no splices).

**Open: real time.** The guest clock itself runs at ~43% of wall time on this
box. Rockbox's own position advanced 13 s in 30 s of wall time, `aplay`
underruns, and `AUDIO_TEE` grows at 76-80 KB/s instead of 176.4 KB/s. It is not
the PCM path (paused Rockbox shows the same 45% guest-time rate); the
emulator's per-interrupt host cost is charged as non-guest time, and Rockbox's
5.8 ms audio chunks take many more interrupts than the Apple firmware's 26 ms
ones. Making the guest clock keep pace is runtime work, not an audio-format
fix.

## Deliberately not done

- The conduit does not handle audio, power, storage or networking. Y2Linux
  starts those services first.
- The emulator front end does not decode audio. The guest runtime and vPod
  seed are part of the flashable package; `podium-emulator-test` remains only a
  development harness for the panel/input seam.

### Where a tick and a trap go: `TICK_PROF=1`

`TICK_PROF=1` in the runner's environment times each SIGALRM tick and each
guest trap by section (handler entry, timer check, COP slice, IRQ entry and
`run_ahead`, `schedule`, housekeeping, handler exit) and prints two extra
status lines every two seconds:

```
prof:  ticks 241 faults 330 | enter 543 us timers 1092 cop 8897 irq 2666 sched 9 house 6045 exit 843
fprof: faults 332 | enter 609 us run 1930822 sched 1422 rest 6738 exit 878
```

Measured on the player, stock Rockbox playing a 320 kbit/s track, finished
before the investigation below:

- Idle at the main menu: 4 ticks and 4 traps per 2 s, guest time 1999 ms of
  2000 ms wall, housekeeping 10.9 ms. The clock model is right when the guest
  sleeps.
- Playing: guest time still 1980-1990 ms of 2000 ms wall, so the *clock* keeps
  pace; 241 ticks and 332 traps per 2 s; a tick costs 0.08-0.13 ms, and the
  guest trap costs **1.93 s of every 2 s** in `run_ahead`.
- The trap cost is the interpreted stretch: a guest that mixes device polls
  with its work (the audio decoder reading the DMA registers) never takes
  `RUNAHEAD_IDLE` fast instructions in a row, so each trap runs to
  `RUNAHEAD_MAX` (200000 instructions, about 5.8 ms) before control returns to
  the JIT. Guest audio arrives at 74-79 KB/s where S16_LE 44.1 kHz stereo
  needs 176.4 KB/s, and `aplay` reports underruns.
- Bounding that stretch by host time (250 us, checked every 4096 instructions,
  never while the pc is in page 0) raises guest JIT steps from 18.6 M to 39 M
  per 2 s but leaves the audio rate at 74-75 KB/s: the remaining limit is guest
  decode throughput, not handler overhead. That change was measured and then
  backed out; the profiling stays.
