# 2026-12-19 iTunes clock -> network time resync and guest clock keeping (r9)

## Result

Built first-install package r9:

- Folder: `firmware/out/Iridium-1.0.0-beta.9.3.53-r9-first-flash/`
- Archive: `firmware/out/Iridium-1.0.0-beta.9.3.53-r9-first-flash.zip`
- Archive size: **195,166,186 bytes**
- Archive SHA-256:
  `a2c7154b51bd7dbf09bbdd2ec4bc9b90ad020af0820a0099db597aec868eb0eb`
- Image SHA-256:
  - `Y2ROOT.img`: `b8b173f53ea38c968516d40a9b41e1434ffcdcbd43805194feaa7e5b16794cff`
  - `Y2DATA.img`: `be57864b7c25218a98b8aaeaa92f63ea6a8a5523ced66c3f25191a7806e95f04`
  - `BOOTIMG.img`: `deb02ae2cf6dcbe51efd16adbefea1ef1b26428af5285a24ae0dbc2dafee6896`
  - `RECOVERY.img`: `86291e4718a0df6dc5600cb0ca4aaba1ec22fb54f4f13e0877c586c214d0f73f`
- `SHA256SUMS` SHA-256:
  `9cb76489f0419e293d837075f8a4c669646982d66675d5cda274388bbd1791e9`
- `manifest.json` SHA-256:
  `fd405c4364dcd34e2c6728865999f366d64a39fd0c0663a0d9464189c0b01e6a`

Revision 9 (update sequence `21009`, channel `1.0.0-beta.9.3.53-iridium.9`),
stamp `vpod-979f0d0c8d5b9237`, 492 vPod files. r8 remains in `firmware/out`.

## What changed

- **Network time resync after an iTunes clock set.** `s5l8702_clock_from_write_buffer()`
  now starts `/usr/bin/iridium-time-sync` in the background (double fork, no
  zombie, does not delay the USB transfer) after it sets the host clock and
  saves the RTC. The new helper `firmware/poc/iridium-time-sync`:
  - when `/run/y2/network.json` reports `"state":"Online"`: runs
    `/etc/init.d/S43y2-time stop` then `start`, so a fresh BusyBox `ntpd`
    steps the host clock from its first network reply at once (a daemon that
    was already running can keep an old clock for minutes);
  - when offline (or no network record): stops the old `S43y2-time` daemon, so
    the platform's Online watcher starts a fresh one when Wi-Fi connects.
  - logs each action to `/data/podium/logs/time-sync.log`.
  The script is shipped at `/usr/bin/iridium-time-sync` (mode 0755) by
  `install-vpod.py`.
- **Guest kept in keeping.**
  - S5L8702 guest RTC window `0x59..0x5f` now uses a pure helper
    `host_clock_pmu_bcd()` and returns host local BCD time on every read
    (seconds, minutes, hours, weekday, day, month, year). The guest therefore
    follows both the iTunes WRITE BUFFER time and a later NTP step without
    storing a stale copy.
  - The Video/PP502x PMU RTC (`dev_i2c.c`) now watches the host wall clock
    against `CLOCK_MONOTONIC` with `host_clock_stepped()`; when the host clock
    jumps (iTunes or NTP), it drops a guest-set `rtc_offset` so that RTC also
    follows the host clock.
- **Tests.**
  - `test-host-clock.sh` adds guest RTC BCD vectors for known UTC instants
    (including one hour later to show the step is followed), invalid-register
    checks, and wall-clock step detector vectors (steady, forward step,
    backward step, tolerance).
  - New `test-time-sync.sh` checks the helper with stub S43 and
    `network.json`: Online (compact and spaced JSON) calls `stop` then `start`
    and logs the restart; Offline and missing network file call `stop` only;
    missing S43 exits 0 quietly.
  - Test harnesses `test-power.c`, `test-accessory.c` and `test-usb-remap.c`
    gained the `s5l8702_clock_from_write_buffer()` stub needed when linking
    `usb_bridge.c` without the S5L machine. `test-s5l8702.sh` still passes.
    `host_clock.h` helpers are `static inline` to avoid unused-function
    warnings in harnesses that include the header for another machine.
- **Docs.** `docs/STORAGE.md` describes the automatic resync and guest clock
  keeping.

## Verification

- `docs/evidence/2026-12-19-itunes-time-sync-r9/verify.log`:
  - `shasum -a 256 -c SHA256SUMS`: 28 files OK.
  - `unzip -tq`: no errors; `e2fsck -fn` exit 0 on `Y2ROOT.img` and
    `Y2DATA.img`; `install.md` and `VPOD-FLASH.md` identical.
  - `/usr/bin/iridium-time-sync` in `Y2ROOT.img` is mode 0755, 1321 bytes and
    matches the local script byte-for-byte. Runner
    `03762db2650e12112c4cfbe643a40cbc` (seed runner and image match), with
    strings `host clock set from iTunes WRITE BUFFER...` and
    `/usr/bin/iridium-time-sync`. `iridium-profile`, `iridium-fatlabel`,
    `iridium-vpod`, `iridium-rbupdate`, `iridium-keychain`, `podium-conduit`
    match local builds; seed stamp `vpod-979f0d0c8d5b9237`, 492 vPod files.
- `docs/evidence/2026-12-19-itunes-time-sync-r9/host-tests.log`: host-clock,
  time-sync, profile, fatlabel and rbupdate-ipod6g tests passed; syntax and
  `git diff --check` passed.
- Additional host harnesses run this turn: `test-s5l8702.sh` PASS,
  `test-power.sh` ok, `test-accessory.sh` ok, `test-usb-remap.sh` ok.
- ARM build via Docker Debian bookworm (`tools/build-poc.sh`) exit 0; notes
  and package log in this folder.

## Reproduce

Remove any existing `firmware/out/Iridium-1.0.0-beta.9.3.53-r9-first-flash/`
folder and `.zip` first.

```sh
sh tools/build-poc.sh
export PATH="/opt/homebrew/opt/e2fsprogs/sbin:/opt/homebrew/sbin:/opt/homebrew/bin:$PATH"
TMPDIR="$PWD/firmware/.tmp" python3 firmware/make-flash-package.py \
  --release firmware/.cache/rel/Y2Linux-1.0.0-beta.9.3.53-first-install \
  --ipsw firmware/.cache/ipod/iPod_25.1.3.ipsw \
  --rockbox firmware/.cache/rockbox/rockbox-ipodvideo-4.0.zip \
  --classic-rockbox firmware/.cache/rockbox/ipod6g/rockbox-ipod6g-4.0.zip \
  --classic-reprise firmware/.cache/reprise-0.5.5.bin \
  --classic-osos firmware/guest/classic-2.0.5/osos.bin \
  --classic-rvx firmware/.cache/rvx-seed-20261218 \
  --classic-version firmware/.cache/reprise-0.5.5-version.json \
  --classic-view firmware/.cache/classic-view-20261217 \
  --classic-fw firmware/.cache/classic/qemu/Firmware-38.9.0.5 \
  --radio-firmware firmware/.cache/radiofw \
  --ssh-on --key ~/.ssh/y2_ed25519 --iridium-revision 9 \
  --systems reprise,rockbox --no-desktop --no-reborn --no-packages --no-youtube \
  --out firmware/out
```

## Not verified

- The Y2 at `192.168.1.78` was unreachable on 2026-12-19 (ping at 15:34Z: 100%
  loss). r9 was not flashed or booted, and no live iTunes sync, WRITE BUFFER
  capture, ntpd restart, NTP step or guest clock display was observed on the
  unit.
- The resync helper is tested against a stub `S43y2-time` and stub
  `network.json`; the real BusyBox `ntpd` step timing and the platform's
  Online restart path are confirmed from existing platform code/tests, not
  measured on hardware here.
- Guest clock display in RepriseOS/Rockbox was not captured live. The S5L8702
  RTC window test proves the model returns the new host local time after a
  step, but a guest that caches its own time until it next reads the RTC is
  not proven to repaint immediately.
