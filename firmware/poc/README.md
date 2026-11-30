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
- `podium-emulator` — compiled front end, installed at
  `/usr/bin/podium-emulator` and started by the conduit.
- `podium-emulator-test.c` — the synthetic 320x240 panel/input harness; a
  development tool, not the runtime.

## Build

The cross compiler is expected outside git, in
`firmware/.cache/tools/arm-gnu-toolchain-*/bin/arm-none-linux-gnueabihf-gcc`.

```sh
arm-none-linux-gnueabihf-gcc -O2 -static -Wall -Wextra \
    -o firmware/poc/podium-conduit firmware/poc/podium-conduit.c
arm-none-linux-gnueabihf-strip firmware/poc/podium-conduit
```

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
and presents each frame at 480x360 with the same two-pass 1.5x bilinear scale
used by the development harness. Wheel detents become `q`/`e`, the five
buttons become the runtime's press/release bytes, and the Y2 battery state is
forwarded as the runtime's power message.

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
$CC -O2 -marm -march=armv7-a -static -Wall -Wextra \
    -o firmware/poc/podium-emulator firmware/poc/podium-emulator.c
scp firmware/poc/podium-emulator root@10.42.0.1:/usr/bin/podium-emulator
ssh root@10.42.0.1 'chmod 0755 /usr/bin/podium-emulator; \
    /etc/init.d/S90conduit restart'
```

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
`flash-mtkclient.sh` from the package with `MTK` pointing at the local
mtkclient.

After boot, the panel shows the conduit screen. SSH is `root@10.42.0.1` over
USB with the key embedded in `Y2DATA.img`; the conduit log is at
`/data/podium/logs/conduit.log`.

## Deliberately not done

- The conduit does not handle audio, power, storage or networking. Y2Linux
  starts those services first.
- The emulator front end does not decode audio, and the guest runtime is not
  part of the flashable package. `podium-emulator-test` remains only a
development harness for the panel/input seam.
- The guest has not yet reached its first frame; it is still in early boot.
  The observed bad-pc stop at `0x50503530` and the JIT's low-memory assumption
  are tracked as the next runtime work.
