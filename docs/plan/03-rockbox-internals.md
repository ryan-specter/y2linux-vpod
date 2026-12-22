# Rockbox internals and the vPod HAL contract

Scope: Rockbox on the two iPod targets the vPod machine carries — `ipod6g`
(Classic 6G/7G, S5L8702) and `ipodvideo` (5G/5.5G, PP5022) — and the Rockbox
forks shipped with Iridium. This is the subsystem map another engineer needs to
find the exact driver, know what the hardware must answer, and see where the
vPod model is still thin.

Citation conventions:

- `RB/<path>:<line>` — the checkout in `firmware/.cache/rockbox-src`
  (commit `d9a4405`). **Partial checkout:** only `apps/` and `firmware/` are
  present. `bootloader/`, `lib/rbcodec/`, `firmware/common/` and
  `firmware/usbstack/` are absent, so claims that live there are marked
  **UNKNOWN (not in checkout)** and must be re-read before they are relied on.
- `VP/<path>:<line>` — this repository.
- Facts marked **UNKNOWN** are not verified here. Do not promote them into the
  hardware map until a file/offset or a live trace proves them.

The shipping guest binaries are `firmware/.cache/rockbox/ipod6g/rockbox.bin`
(745,876 bytes, Rockbox 4.0, zip dated 2025-03-31) and the two Video forks
under `firmware/.cache/rockbox/forks/`.

---

## 1. One tree, two machines

Rockbox is one source tree with per-target configuration headers. The two iPod
targets differ in almost every driver below the application layer.

| Fact | `ipod6g` | `ipodvideo` | Source |
| --- | --- | --- | --- |
| Model | Apple iPod Classic/6G, model 71 | Apple iPod Video, model 5 | `RB/firmware/export/config/ipod6g.h:8-10`, `ipodvideo.h:7-10` |
| CPU | S5L8702, ARM926EJ-S | PP5022, dual ARM7TDMI | `ipod6g.h:185`, `ipodvideo.h:178` |
| Storage | ATA/CE-ATA, LBA48, UDMA 4 | ATA, LBA48 | `ipod6g.h:13-21`, `ipodvideo.h:13` |
| Display | 320x240 RGB565, 160 dpi | 320x240 RGB565 | `ipod6g.h:85-90`, `ipodvideo.h:55-60` |
| Wheel | S5L8702 wheel controller, absolute position | OPTO I2C wheel, absolute position | `ipod6g.h:76-79,202`, `ipodvideo.h:129,216` |
| Codec | CS42L55 (`HAVE_CS42L55`) | WM8758 | `ipod6g.h:137`, `ipodvideo.h:98` |
| PMU | PCF50635 | PCF50605 | `RB/firmware/drivers/pcf50635.c`, `pcf50605.c` |
| USB | DesignWare DWC2 OTG | ARC/ChipIdea OTG | `ipod6g.h:249-254`, `ipodvideo.h` USB section |
| USB ids | `05ac:1261` | `05ac:1209` | `ipod6g.h:251-252` |
| Recording | yes, mic + line-in | yes, mic + line-in | `ipod6g.h:25,31`, `ipodvideo.h:19` |
| FM tuner | **not built** (`CONFIG_TUNER` commented out) | remote tuner enabled | `ipod6g.h:180`, `ipodvideo.h:173` |
| Headset remote | Mikey at I2C `0x72` | none/other | `ipod6g.h:275` |
| Hardware video | VPU-B H.264 decoder | none (software) | `ipod6g.h:63` |
| Piezo clicker | `HAVE_HARDWARE_CLICK` | `HAVE_HARDWARE_CLICK` | `ipod6g.h:218` |
| CPU scaling | adjustable | adjustable (PP) | `ipod6g.h:221` |
| Boot file | `rockbox.ipod` | `rockbox.ipod` | `ipod6g.h:223-224` |
| Plugin/codec RAM | 2 MiB / 512 KiB | build-defined | `ipod6g.h:149-150` |

Two consequences drive the plan:

1. **Rockbox Classic is not a port of Rockbox Video.** The S5L8702 target has
   its own clocking, VIC, DMA, I2C, ATA, PCM, USB and power drivers. The vPod
   Classic machine is therefore a second HAL, not a flag on the Video one.
2. **Feature parity is a build-configuration fact, not only a HAL fact.** The
   6G build has no FM tuner because `CONFIG_TUNER` is commented out, and no USB
   audio because the target does not define `HAVE_USB_AUDIO`. No HAL work can
   add a feature the guest binary was not built with. Where the owner asks for
   parity, the answer is either a rebuilt Rockbox or a vPod-side extension, and
   the plan must say which.

---

## 2. Boot path

Rockbox's real boot chain on hardware is: boot ROM → NOR bootloader →
`/.rockbox/rockbox.ipod` → payload. The vPod front end **skips the bootloader**
and hands the payload image directly to the runner:

- `VP/firmware/poc/podium-emulator.c:92` `ROCKBOX_IMAGE` and `:212` build
  `/data/podium/rb/<id>/rockbox.bin`; `:171` selects the guest.
- The runner loads the flat binary and starts it at its entry
  (`VP/firmware/runner/s5l8702.c` image load; the Classic loader is the same
  machine used by retail).

So the bootloader, its USB mode and its dual-boot menu are **not exercised** by
vPod. Only the payload's own C runtime and `main()` run. That is acceptable for
booting, but it means any Rockbox feature that lives in the bootloader
(installing a new image, bootloader USB recovery, holding a key at power-on)
is out of scope unless vPod provides an equivalent.

The payload's own order, verified:

1. `system_preinit()` — `RB/firmware/target/arm/s5l8702/system-s5l8702.c:765`:
   `syscon_preinit`, `gpio_preinit`, `i2c_preinit(0)`, hibernation check,
   `pmu_preinit`, `miu_preinit`. Any of these failing spins forever, which is
   why the model must answer every one.
2. `main()` → `init()` — `RB/apps/main.c:400-480`:
   `system_init`, core allocator, kernel, IRQs on, `lcd_init`, fonts, logo,
   `button_init`, `powermgmt_init`, `backlight_init`, language, `storage_init`,
   `pcm_init`, `dsp_init`, `settings_load`/`apply`, dircache, tagcache,
   `tree_mem_init`, `playlist_init`, `audio_init`, skins, `usb_init`.
3. `system_init()` — `RB/.../system-s5l8702.c:239-278`: disables the SM1 gate,
   `clocking_init`, GPIO/I2C/PMU preinit, `gpio_init`, `eint_init`, `vic_init`,
   `dma_init`, UART, then enables the wheel, timer, timer32, ATA and MMC VIC
   lines explicitly.
4. `root_menu()` — `RB/apps/main.c:247`, defined at `RB/apps/root_menu.c:962`;
   it never returns. Every later feature is reached through its menu tree.

**ROLO** (Rockbox Loader, in-guest firmware update) is
`RB/firmware/rolo.c:230` `rolo_load()` and `:354` `rolo_restart()`. It reads a
new `rockbox.ipod` from disk into RAM, disables caches/MMU and jumps. On vPod
the reboot itself exists (`mach_request_reboot()` in
`VP/firmware/runner/machine.h:55`), but a ROLO that executes a freshly loaded
image has not been proven on the player. Treat in-guest Rockbox update as
**UNKNOWN** and test it before advertising it.

---

## 3. Storage, filesystem and library

Rockbox owns the whole storage stack. The HAL only sees ATA sectors, which is
the right boundary: the guest's FAT, database and settings stay the guest's.

| Layer | Implementation | What the HAL must answer |
| --- | --- | --- |
| ATA/CE-ATA | `RB/firmware/target/arm/s5l8702/ipod6g/storage_ata-6g.c`: reset `:85`, waits `:103-160`, IDENTIFY `:541`, power-up `:652`, read `:1026`, SMART `:1256` | task file, 512-byte logical sectors, LBA48, DMA/PIO status, IRQ 29 |
| Video ATA | `RB/firmware/target/arm/pp/ata-pp5020.c`, common `RB/firmware/drivers/ata.c:818` | PP IDE at `0xC3000000` |
| Partitions | `disk_mount_all()` in `RB/apps/main.c:656`; FAT driver | one whole-disk layout, MBR/FAT32 or APM/HFS+ view |
| Directory cache | `HAVE_DIRCACHE`, `init_dircache()` called `RB/apps/main.c:463-466`; implementation **UNKNOWN (not in checkout; upstream `firmware/common/dircache.c`)** | nothing; pure guest RAM |
| Tag database | `RB/apps/tagcache.c`: file names `:144-159` (`database_idx.tcd`, `database_%d.tcd`, `database_tmp.tcd`, `database_state.tcd`), build `:5196` | sector reads/writes only |
| Playback buffer | `RB/apps/buffering.c:4379` `buffering_init()`, `RB/apps/playback.c` track loader | none |
| Config | `RB/apps/settings.c:200` load, `:628` save; config lives in `/.rockbox/config.cfg` | none |

The `.rockbox` layout in the shipped 4.0 zip is the contract vPod must keep
intact when it maps a build's folder: `backdrops/`, `codecs/`, `codepages/`,
`docs/`, `eqs/`, `fonts/`, `icons/`, `langs/`, `recpresets/`, `rocks/`,
`themes/`, `wps/`, plus `config.cfg` and the `database_*.tcd` files.

Two vPod-specific rules follow:

- **Never let two builds share one `/.rockbox`.** `VP/firmware/runner/rb_root.c`
  maps `/.rockbox-<id>` to the guest's view of `/.rockbox` at the FAT directory
  entry level. That is the correct place: the guest writes its own config and
  database, and the exchange is undone on write. Keep this mapping as the only
  mechanism; do not special-case file names.
- **The volume format must be what the guest expects.** Rockbox 6G mounts the
  FAT32 iPod volume; retail/Reprise mount an APM/HFS+ volume plus their own
  resource partition. The same disk cannot be natively both, so the VMware-style
  read-only FAT view of an HFS+ volume (documented in `docs/COVERAGE.md`) is a
  HAL feature Rockbox depends on. It is host-tested, not proven under a long
  Rockbox session.

`MAX_VIRT_SECTOR_SIZE 4096` (`ipod6g.h:207-210`) is a Rockbox feature, not a
HAL requirement: the guest multiplies 512-byte physical sectors itself. The
model must keep reporting 512-byte logical sectors (see the comment at
`VP/firmware/runner/s5l8702.c:88-92`).

---

## 4. Audio path

The guest decodes; the HAL only carries PCM and answers the codec. This is the
single most important difference from the retail Classic path, where vPod
decodes compressed frames in the host because the retail OS uses the SM1 DSP.

Chain, verified where the file exists in this checkout:

1. `audio_init()` — `RB/apps/main.c:472` → `playback_init()`
   `RB/apps/audio_thread.c:176`.
2. Playback engine `RB/apps/playback.c` owns the playlist, track load, buffer
   watermarks and the codec thread handoff.
3. Buffering `RB/apps/buffering.c` streams file data into the audio buffer.
4. Codec thread `RB/apps/codec_thread.c`: `load_codec()` `:457`, `run_codec()`
   `:511`, seek `:555`, unload `:574`. Codec implementations are upstream in
   `lib/rbcodec/codecs/` (confirmed on Rockbox master: `a52.c`, `aiff.c`,
   `wma.c`, `cook.c`, …); **UNKNOWN (not in this checkout)** for the exact 4.0
   `ipod6g` set.
5. DSP (EQ, crossfeed, compressor, replaygain, channel modes, resample, dither,
   limiter) is `dsp_init()` at `RB/apps/main.c:456`; the implementation is
   upstream `lib/rbcodec/dsp/*` (`dsp_core.h` is included by
   `RB/apps/rbcodec_helpers.c:22`), **UNKNOWN (not in checkout)**. Do not assume
   a stage order; read `dsp.c` before documenting it.
6. PCM out: `RB/firmware/target/arm/s5l8702/pcm-s5l8702.c` — I2S setup
   `:88-89` (`I2STXCON_SETUP 0x0b100001`, `I2STXCOM_START 0x6`), rate
   `sink_set_freq()` `:200`, DMA callback `:133`, start/stop `:126-198`.
   I2S base is `0x3CA00000` (`RB/firmware/export/s5l87xx.h:1225`).
7. Codec chip: `RB/firmware/target/arm/s5l8702/ipod6g/cscodec-6g.c` —
   `audiohw_init()` `:29`, I2C address `0x94` `:37-47`, reset on PDAT3 bit 3
   `:51`, clock gate `CLKCON3` `:57`. The CS42L55 register sequence is in
   `RB/firmware/drivers/audio/cs42l55.c` (present in this checkout).
8. Video codec: WM8758 on I2C `0x1A`, `RB/firmware/target/arm/pp/wmcodec-pp.c`.

What the guest expects from the HAL, and where vPod stands:

| Audio feature | Guest implementation | HAL contract | vPod status |
| --- | --- | --- | --- |
| Playback PCM | `pcm-s5l8702.c` + PL080 | I2S TX FIFO, DMA completion, sample-rate dividers | modelled, live on the player for Rockbox (docs/ROCKBOX-DRIVERS.md) |
| Sample rates 8–48 kHz | `ipod6g.h:34-36` | codec clock and I2S divider follow the write | modelled (`sink_set_freq`, `frameout_state` audio rate) |
| Volume | `audiohw_set_volume` → CS42L55 | I2C bytes, not a host mixer | modelled, but the CS42L55 register set must be checked for every write |
| Mute / pause | codec + PCM stop | I2S stop and codec mute | modelled |
| Gapless / encoder delay | playback + codec metadata | none (guest-side) | n/a |
| Pitch / speed | DSP resampler | none | n/a (CPU cost only) |
| EQ / crossfeed / compressor / replaygain | DSP | none | n/a |
| Recording (mic, line-in) | `HAVE_RECORDING` (`ipod6g.h:25`), `INPUT_SRC_CAPS` (`:31`); `RB/apps/recorder/recording.c`; `pcm_rec_dma_*` `pcm-s5l8702.c:405-457` | I2S RX, codec ADC, dock line-in | **partial**: I2S RX and `acc_capture_frame()` exist in `VP/firmware/runner/dev_i2s.c:445`; the codec ADC and dock line-in are not proven |
| FM radio | 6G build has no tuner (`ipod6g.h:180`); Video has `CONFIG_TUNER IPOD_REMOTE_TUNER` (`ipodvideo.h:173`) | tuner on the 30-pin remote | Video remote modelled in `VP/firmware/runner/dock.c`; 6G feature absent by build |
| Clicker | `piezo_init()` (`HAVE_HARDWARE_CLICK`), `piezo-6g.c`, PWM period 91 / form `0x80` | piezo register or a sound the user hears | modelled: a synthesized tick mixed into outgoing PCM, gated by the guest's route (`VP/firmware/runner/dev_i2s.c:114-190`) |
| USB audio | `USB_DRIVER_AUDIO` exists in `RB/firmware/usb.c:225`, but the 6G target does not define `HAVE_USB_AUDIO` | isochronous endpoints | not a 6G feature; bridge support **UNKNOWN** |

**Rule:** never decode audio for Rockbox. If a Rockbox track is silent, the
fault is in the I2S/codec model or the guest's own decode/CPU budget, not a
missing host decoder. Adding a host decoder would hide a HAL bug and diverge
from the guest's real behaviour.

---

## 5. Display and UI

- Panel driver: `RB/firmware/target/arm/s5l8702/lcd-s5l8702.c` —
  `lcd_init_device()` `:866`, `lcd_update_rect()` `:562`, `lcd_blit_yuv()`
  `:658`, sleep/awake `:818-827`, shutdown `:810`. Panel port is
  `0x38600000` (`RB/firmware/export/s5l87xx.h:1512-1514`).
- The 6G Rockbox build writes the panel directly. The retail OS uses the DISP
  compositor at `0x38900000`; vPod models both (`VP/firmware/runner/s5l8702.c`
  `DISP_BASE` and `LCD_BASE`). A Rockbox screen therefore proves the LCD path,
  not the retail compositor, and vice versa.
- Themes/skins: `RB/apps/gui/wps.c`, `RB/apps/gui/skin_engine/*`; backdrops
  `RB/apps/gui/backdrop.c`. Pure guest software.
- Backlight: `RB/firmware/target/arm/s5l8702/ipod6g/backlight-6g.c` through PMU
  registers `0x28`/`0x29`; vPod `mach_backlight()`.
- Hold: `button_hold()` reads GPIO; vPod models the GPIO and the guest's own
  hold policy.
- Performance note: Rockbox draws a 320x240 framed buffer, then vPod scales
  1.5x to 480x360. Any frame-rate claim must name which side is slow: guest
  drawing (CPU) or host composition. Measure with the runner's presents/`gt`
  counters, not by eye.

---

## 6. Input: the click wheel in detail

The wheel is where "works" and "feels like an iPod" diverge, so the constants
matter. All from `RB/firmware/target/arm/ipod/button-clickwheel.c`:

| Constant / behaviour | Value | Line |
| --- | --- | --- |
| Wheel data register | `WHEELRX` (`0x3C200000+0x18`) on S5L8702 | `:57-59` |
| Clicks per rotation | 96 | `:64` |
| Sensitivity (counts per scroll event) | 4 (6 on nano) | `:70-72` |
| Valid 6G packet | `(status & 0x800000ff) == 0x8000001a` | `:121` |
| Buttons | select `0x100`, right `0x200`, left `0x400`, play `0x800`, menu `0x1000` | `:123-131` |
| Touch | bit `0x40000000` | `:133` |
| Position | `(status >> 16) & 0x7f`, 0..95, clockwise increasing | `:138` |
| Untouch timeout | 150 ms | `:54` |
| Repeat timeout | 250 ms | `:53` |
| Acceleration off timeout | 250 ms | `:52` |
| Velocity | clicks/s converted to degrees/s, filtered `(15*old+v)/16` | `:190-198` |
| Post | `wheel_keycode` OR `repeat`, data `(1<<31) \| (1<<24) \| velocity` | `:237-242` |
| Absolute position | `HAVE_WHEEL_POSITION` stores `wheel_position` | `:326` |

The driver subtracts positions with ±48 wrap correction, so a jump of more
than half a rotation is read as a reverse jump. It also requires a 4-count
delta before it emits an event; a smaller packet is not lost, because the next
packet is measured from the last accepted position, but the event rate and the
velocity calculation change. Those facts define the HAL's packet shape:

- **A 4-count accumulated delta is the event unit.** Splitting a detent into
  2-count packets halves Rockbox's event rate and changes its acceleration.
- **A packet must not jump 48 counts or more**, or direction flips.

The front end already encodes this contract per guest:

- `VP/firmware/poc/podium-emulator.c:4203-4215`: Rockbox gets
  `WHEEL_UNITS=4`; Classic Rockbox also gets `WHEEL_PACKET=4`, `WHEEL_SCALE=1`
  and `WHEEL_SETTLE=0`, because Rockbox has no dead zone to fill and a settle
  movement would be a row.
- The stock Classic keeps the 8-count/2-count-packet shape with a 4-count
  settle (`VP/firmware/runner/s5l8702.c:1213-1248`).
- The regression this prevents: "eight units moved two rows" in Rockbox
  because its driver divides by four (`podium-emulator.c:4200-4204`).

Other input:

- Buttons are decoded from the same wheel packet, not a separate GPIO.
- `HAVE_WHEEL_ACCELERATION` (`ipod6g.h:77`, `WHEEL_ACCEL_START 270` at `:78`,
  `WHEEL_ACCELERATION 3` at `:79`) means Rockbox computes list acceleration
  itself from wheel velocity. The HAL must not add a second acceleration
  layer.
- Mikey headset remote: `RB/firmware/target/arm/s5l8702/ipod6g/mikey-6g.c`,
  I2C `0x72`; **no vPod model** (docs/ROCKBOX-DRIVERS.md calls it a gap). Its
  absence costs play/pause and volume on a wired headset under Rockbox.
- Car/dock remote for Video: vPod's `VP/firmware/runner/dock.c` models the
  accessory side of the 30-pin link, which is what Rockbox's serial/iAP path
  talks to.

---

## 7. Power, battery and thermal

| Function | Rockbox | HAL | vPod status |
| --- | --- | --- | --- |
| PMU register file | `RB/firmware/target/arm/s5l8702/ipod6g/pmu-6g.c:298` `pmu_init`; `RB/firmware/drivers/pcf50635.c` | I2C0 `0xE6` byte protocol | modelled (`s5l8702.c` I2C/PMU) |
| Power on/off | `power-6g.c:48` `power_init`, `:34` `power_off` | PMU rails / reset | modelled; power-off requested through `mach_request_poweroff()` |
| Charging state | `power-6g.c:136` `charging_state`; `powermgmt-6g.c` | charger detect, ADC | modelled, host-tested |
| Battery curve | `adc-6g.c` | PMU ADC channels | modelled; channel 7 must read "no accessory" (a retail fix that also protects Rockbox) |
| RTC | `rtc-6g.c` through PMU | PMU RTC registers | modelled |
| CPU frequency | `HAVE_ADJUSTABLE_CPU_FREQ`, `clocking-s5l8702.c` | PLL/clock gates | register writes accepted; whether execution speed changes is **UNKNOWN** |
| Sleep / hibernation | `system_preinit` checks `pmu_is_hibernated()` | PMU hibernation flag and wake source | **partial**; a Rockbox sleep/resume cycle is not proven |
| Thermal | none (guest has no zone) | host governor | vPod's `podium-thermal` caps the guest; not a Rockbox feature |
| Clicker volume | piezo PWM | see §4 | modelled |

---

## 8. USB

Rockbox's USB stack is the guest's own; vPod forwards it through the bridge.

- `RB/firmware/usb.c:212-228` enables the function drivers: mass storage, HID,
  serial, audio, iAP depending on settings and build. On 6G the config declares
  `HAVE_USBSTACK` (`ipod6g.h:249`), HID mouse (`:250`), USB ids `05ac:1261`
  (`:251-252`), DWC2 (`:245-247`) and bootloader USB mode (`:253`).
- The DWC2 target driver is `RB/firmware/target/arm/s5l8702/usb-s5l8702.c`:
  charger detect `:44-90`, clocks `:117-175`, IRQ `:177`, `usb_enable()` `:194`,
  `usb_detect()` `:204`, insert/remove `:209-228`, `usb_init_device()` `:231`.
- Video uses `RB/firmware/target/arm/usb-drv-arc.c` at `0xC5000000`.
- Mass storage is the path that has been measured on the player: Rockbox
  enumerates through the bridge and a Mac/Linux host mounts the volume
  (`docs/COVERAGE.md`, handoff log 2026-12-12 15:57Z). Read-only export works;
  a large write and eject/replug were not completed.
- HID, serial (`logf`) and iAP are **not verified** through the bridge. The
  bridge can drop interfaces its controller cannot serve; that policy is right,
  but each dropped interface is a Rockbox feature that silently disappears and
  must be listed in the gap table.

---

## 9. Plugins and applications

- Plugin ABI: `RB/apps/plugin.h:214` (`struct plugin_api`), loader
  `RB/apps/plugin.c:910` `plugin_load()`, `:1210` `plugin_open()`.
- Buffer: 2 MiB plugin buffer, 512 KiB codec buffer (`ipod6g.h:149-150`).
- The source tree contains `doom`, `mpegplayer`, `h264_player`, `pictureflow`,
  `rockboy`, `pdbox` (Pure Data), `lua`, `puzzles/*`, `fft`, `eq_optimizer`,
  viewers and games (`RB/apps/plugins/`).
- What the **shipped 4.0 `ipod6g` zip** contains is narrower: 404 `.rock`
  files, including `mpegplayer.rock` and `pictureflow.rock`, but **no
  `h264_player`** (checked with `unzip -l`). Treat the source plugin list and
  the shipped plugin list as different facts.
- Two plugins matter to the HAL:
  - **`h264_player`** is source-only in this build and uses the 6G VPU
    (`HAVE_HW_VIDEO_DECODER`). vPod has no VPU model, so it cannot work until
    either the VPU is modelled or its buffers are routed to a host decoder.
    Retail video is not a precedent: its helper (`podium-video`) serves retail's
    `mplayer.vll` only.
  - **`mpegplayer`** is shipped and decodes MPEG-1/2 in software. It is
    CPU-bound; on the Y2 the guest runs natively, so it may work, but the frame
    rate is unmeasured.
- Themes, WPS and fonts are data files in `.rockbox`; no HAL work.

---

## 10. The forks: PodBox and RockPod

They are Rockbox builds, not separate operating systems, and the copies held
here are **Video/5G builds**:

- `firmware/.cache/rockbox/forks/podbox/rockbox-ipodvideo-5g.zip`
- `firmware/.cache/rockbox/forks/rockpod/rockbox-ipodvideo-5g.zip`
- Each installs `.rockbox/rockbox.ipod` (the Video format). Neither ships an
  `ipod6g` `rockbox.bin`. This is recorded in `docs/CLASSIC-6G-FIRMWARES.md:81-88`
  and is easy to get wrong.

What they change: branding, themes, defaults and fork patches on top of
Rockbox Video. They do not add a new HAL contract; they exercise the PP5022
machine. Their per-build folders are kept apart by `VP/firmware/runner/rb_root.c`
(`/.rockbox-<id>`), and the front end selects the image by id
(`VP/firmware/poc/podium-emulator.c:212-222`).

Implication: "RockPod/PodBox on Classic" is not a configuration that exists
today. Either the fork publishes an `ipod6g` build, or the request is really
"Rockbox 6G with that look", which is a theme/settings package, not a fork.

**Correction, 2026-12-22 (source read, not yet run):** RockPod targets the
Classic first. Its source (`github.com/nuxcodes/rockpod`, shallow clone at
`/Users/ryan/Documents/GitHub/rockpod`, commit `951d17c0`, 2026-08-28)
builds `ipod6g` by default (`build-hw.sh`: "iPod Classic 6G/7G (default)")
and its README lists a `rockbox-ipod6g.zip` release; its S5L8702 changes
touch `storage_ata-6g.c`, `power-6g.c` and `powermgmt-6g.c`, and it gates
USB charging itself, so it is a second Classic Rockbox for the USB rows,
not a theme. Only the copies held here are Video builds. No PodBox source
or Classic build was found (web search, 2026-12-22).

---

## 11. HAL mapping table

Status words: **live** = seen working on the player; **modelled** = implemented
and host-tested, not necessarily in a live Rockbox session; **partial** = some
of the contract is missing; **gap** = no model.

| Rockbox subsystem | Driver | vPod model | Status | Gap / next check |
| --- | --- | --- | --- | --- |
| CPU, CP15, MMU/caches | `RB/firmware/target/arm/s5l8702/crt0.S`, `system-s5l8702.c` | `VP/firmware/runner/cpu.c`, `s5l8702.c` | live | Thumb/ARM switching and cache maintenance are accepted, not emulated; measure only if a guest misbehaves |
| Clocks/gates | `clocking-s5l8702.c` | `s5l8702.c` `CLKCON` | modelled | Frequency changes do not change execution speed (**UNKNOWN** impact) |
| VIC | `kernel-s5l8702.c` | `s5l8702.c` VIC0/1 + EDGEIC | live | Keep the one-read/one-ack/one-clear invariant |
| Timers | `timer-s5l8702.c` | `s5l8702.c` | live | Channel 8 has no status by design |
| PL080 DMA | `dma-s5l8702.c`, `pl080.c` | `s5l8702.c`, `dev_dma.c` | live | — |
| GPIO/EINT | `gpio-s5l8702.c` | `s5l8702.c` | live | — |
| I2C0 | `i2c-s5l8702.c` | `s5l8702.c` | live | Byte trace instrument exists |
| PMU PCF50635 | `pmu-6g.c`, `pcf50635.c` | `s5l8702.c` | modelled | Sleep/resume and charger edges need a live Rockbox test |
| CS42L55 codec | `cscodec-6g.c` + `RB/firmware/drivers/audio/cs42l55.c` | `s5l8702.c` I2C bytes | modelled | Verify every register write/read pair; no host mixer shortcut |
| I2S/PCM out | `pcm-s5l8702.c` | `VP/firmware/runner/dev_i2s.c` | live | Mic-check Rockbox separately from retail |
| I2S/PCM in (recording) | `pcm-s5l8702.c:405-457` | `dev_i2s.c:445` | partial | Codec ADC and line-in path unproven |
| LCD | `lcd-s5l8702.c` | `s5l8702.c` LCD port | live | — |
| Backlight | `backlight-6g.c` | `s5l8702.c`, `mach_backlight` | modelled | Brightness range and fade |
| Wheel | `button-clickwheel.c` | `s5l8702.c` + `dev_soc.c` | live | Keep the 4-count Rockbox contract; test wrap and reversals |
| Buttons/hold | `button-clickwheel.c` | `s5l8702.c` GPIO | live | — |
| Mikey remote | `mikey-6g.c` (I2C `0x72`) | none | **gap** | Model the 8-register chip, route headset keys |
| ATA/CE-ATA | `storage_ata-6g.c` | `s5l8702.c` | live | 4K sector and LBA48 edge cases |
| USB DWC2 | `usb-s5l8702.c` | `VP/firmware/runner/dev_dwc2.c` | modelled | MSC live; HID/serial/iAP unverified |
| UART/dock | `serial-6g.c`, `ipod_remote` | `dock.c`, `acc.c` | modelled | FM remote for Video; 6G has no tuner |
| RTC | `rtc-6g.c` | PMU RTC | modelled | Clock drift across sleep |
| Piezo clicker | `piezo-6g.c` | `dev_i2s.c` synthesized tick | live (retail), modelled for Rockbox | Confirm route/mute rules under Rockbox's own setting |
| VPU/H.264 | `vpu-6g.c`, `h264_player` | none | **gap** | Either model VPU-B or route the plugin's buffers to the host decoder; neither exists |
| TV/composite out | `videoout-6g.c` | none | **gap** | Out of scope until a user asks |
| NAND/FTL (nano) | `ipodnano3g/nand-*.c` | none | **gap** | Only if a nano guest is added |
| Crypto (SHA1/AES) | `crypto-s5l8702.c` | `s5l8702.c` | modelled | Used by signed updates/games, not Rockbox |

---

## 12. How to verify a Rockbox claim on this project

Rockbox is a second guest, so every claim needs the same evidence ladder as
retail (`docs/MENTAL-MODEL.md` §7):

1. **Boot / status**: boot `rockbox.bin` through the front end and read the
   runner status line. A healthy idle is `pc=08083844`, IRQs climbing, sleep ≈
   IRQ (`docs/CLASSIC-6G-FIRMWARES.md:121-127`). A frozen IRQ count and one
   drawn frame is the panic signature.
2. **Input**: inject keys with `iridium-testkeys` or the wheel model, then read
   the guest's own screen. Do not trust the runner's counters alone.
3. **Screen**: `tools/panel-shot` from the host, plus a camera frame of the
   panel when the claim is about what a person sees.
4. **Audio**: `tools/audio-mic-check` with real music at low volume. Rockbox
   and retail use different codecs and different decode paths, so a retail
   pass is not a Rockbox pass.
5. **Timing**: use the runner's presents/`gt` counters over a genuine
   animation; a per-key list move presents once per change and is not a frame
   rate.
6. **Persistence**: play a track, change volume, set a theme, reboot, and prove
   the setting survived in `/.rockbox-<id>/config.cfg` without contaminating
   another build's folder.

The device lock and the deploy rules in `AGENTS.md` apply exactly as for
retail: stop only the guest processes, deploy with `.new` + md5 + `mv`, and
journal the result.

---

## 13. Highest-leverage Rockbox gaps for vPod

Ordered by user-visible impact per unit of work:

1. **Video decode.** The shipped build's video is software `mpegplayer`; the
   source-only `h264_player` needs VPU-B, which has no model. Measure
   `mpegplayer` first (it may already be usable), then decide between a VPU
   register model (`VP/firmware/runner/s5l8702.c`, `dev_*`) and a host decode
   bridge keyed to the plugin's buffers. The retail bridge is not reusable
   as-is.
2. **Mikey remote (`0x72`).** A headset's play/pause and volume do nothing
   under Rockbox. Add the register file to `VP/firmware/runner/s5l8702.c` and
   route the Y2 jack/Bluetooth keys.
3. **USB HID / serial / iAP verification.** MSC works; the other Rockbox USB
   functions are untested. Prove or list each dropped interface in
   `VP/firmware/runner/usb_bridge.c` and the front end's remap policy.
4. **Recording and line-in.** `HAVE_RECORDING` is built; the codec ADC and dock
   input are unproven. Model the CS42L55 ADC path in `dev_i2s.c`/`s5l8702.c`
   and test with a real source.
5. **Sleep/resume.** Rockbox hibernation depends on PMU state that the model
   only partly provides. A suspend/resume cycle with playback is the test.
6. **CPU frequency fidelity.** `HAVE_ADJUSTABLE_CPU_FREQ` writes are accepted
   but may not change execution speed. Measure a frequency-sensitive workload
   (mpegplayer, PictureFlow) before claiming parity.
7. **ROLO / in-guest update.** Loading a new `rockbox.ipod` from disk and
   restarting is unproven. Test `rolo_load`/`rolo_restart` with a real image.
8. **Wheel edge cases.** Wrap at 95→0, reversals, and packets smaller than 4
   counts. The front end's 4-count contract is correct; add a regression test
   that runs the Rockbox decoder against the model's packets.
9. **Panel scaling and frame pacing.** Rockbox draws 320x240; vPod scales to
   480x360. Measure guest draw time and host compose time separately, or
   "Rockbox is slow" will be misattributed.
10. **Fork builds.** PodBox/RockPod are Video-only. Either obtain `ipod6g`
    builds or state plainly that fork support on Classic is a theme, not a
    firmware. Update `docs/EXPERIENCES.md` and `docs/CLASSIC-6G-FIRMWARES.md`
    together so the claim cannot drift.

---

## 14. Open questions (named, not guessed)

- Where is `dircache` in the full tree, and does its cache size depend on the
  reported DRAM size? (Not in this checkout.)
- Which codecs does the 4.0 `ipod6g` build actually include, and what are their
  IRAM/RAM sections? (`lib/rbcodec/codecs/SOURCES` and the linked codec list are
  missing here; the build's own `rockbox.map` in
  `firmware/.cache/rockbox/ipod6g/maps/` can answer it.)
- Does the 6G Rockbox build use the DISP compositor for YUV video, or does
  `lcd_blit_yuv` write the panel directly? Read `lcd-s5l8702.c:658` and the
  `lcd-asm-s5l8702.S` path before modelling VPU output.
- What exactly does `power_off()` write on the PMU, and does the vPod model
  latch it in a way a later boot can distinguish from a reset?
- Is Rockbox's `usb_serial` (`logf`) usable through the bridge, and would it
  collide with iAP on the same endpoints?
