# Y2 vPod vs real iPod classic vs Colima VM: memory, CPU, GPU/HAL, display, and the keyboard flicker (2026-12-27/28)

Read-only comparison and code study. Nothing was flashed, no Y2 input was sent
from this lane, and no firmware was edited. `guide-screens` was driving the Y2
for captures during the later probes (from 00:12Z), so those probes are marked
as taken while it was busy. The numbers used for CPU, process and display
state were taken at 23:58Z-00:03Z with the Y2 idle on the RepriseOS "Connected"
screen, and again at 00:16Z for RSS only. The evidence is this file only.

## 1. What the three systems are

| | Real iPod classic | Y2 running vPod (RepriseOS) | Colima VM |
| --- | --- | --- | --- |
| Hardware | Samsung S5L8702 SoC; one ARM926EJ-S (ARMv5TEJ); 64 MiB DRAM; hardware 2D layer compositor at `0x38900000`; LCD controller at `0x39200000`; 320x240 panel (`docs/CLASSIC-6G.md`) | Innioasis Y2: MediaTek MT6582, 4 x ARMv7 (Cortex-A7) with NEON; 948,120 kB RAM; GC9503V 480x360 MIPI-DSI panel; Mali-400 GPU (Lima); MediaTek DRM display controller | macOS Virtualization.Framework VM, aarch64, 2 vCPU, 4 GB RAM; runs Docker build/test images; no Y2 panel, DRM or GPU of its own |
| What runs the iPod software | OSOS/RepriseOS natively on the S5L8702, including its hardware compositor and LCD controller | `runner-y2` emulates the S5L8702 machine and runs `reprise.bin` (JIT/interpreter in `firmware/runner/`); `podium-emulator` owns the Y2 panel and scales the guest's 320x240 frames to 480x360 | The same runner and emulator can run under a test rig in Docker, but only for pixels/tests; there is no hardware scanout to tear |
| Role in this project | Reference device: the same 2.0.5 firmware, its real CPU and display path, and the RVUD USB debug bridge | The product: emulated iPod on real Y2 hardware | Development and test host: builds, host tests, ARM cross builds and headless/rig guest runs |

Colima is not a performance reference for the Y2. Existing rig notes show how
far apart they are: the Colima guest rig ran a page slide at about 0.9 fps
host time (`docs/evidence/2026-12-23-scroll-and-slide/README.md`), while the
Y2 runs the same firmware at real speed. Its value here is that it has no
480x360 single-buffer scanout, so any flicker that needs the Y2 panel path is
absent there by construction.

## 2. Measurements

### 2.1 Y2 (Iridium Full, RepriseOS guest, idle at Connected)

Taken with read-only SSH commands (root over Wi-Fi; credentials not recorded
here). Commands:

```
uname -a; grep -E 'MemTotal|MemFree|MemAvailable|Buffers|Cached|Swap' /proc/meminfo
nproc; grep -E 'model name|Hardware|Features' /proc/cpuinfo
ps -eo pid,ppid,rss,vsz,pcpu,comm --sort=-rss
top -b -n 2 -d 1
for f in virtual_size bits_per_pixel stride name modes blank; do cat /sys/class/graphics/fb0/$f; done
ls -la /dev/dri; ls /sys/class/drm
grep -hE 'present:|panel:|gpu:|presenter:' /data/podium/logs/emulator.log
cat /run/podium/panel-state
```

| Item | Reading |
| --- | --- |
| Kernel | `Linux y2linux 6.18.56-y2linux-1.0.0-beta.9.3.71 #1 SMP armv7l` |
| CPUs | 4, ARMv7 rev 3, NEON/vfpv4, ~65 Hz panel refresh (see below) |
| RAM | MemTotal 948,120 kB; MemAvailable 678,480 kB; MemFree 285,328 kB; no swap |
| `runner-y2` | RSS 209,812 KiB at 23:59Z and 205,316 KiB at 00:16Z (about 200-205 MiB, 22% of RAM); VmSize 573,296 KiB; 4 threads |
| `podium-emulator` | RSS 5,320 KiB (4,968 KiB in `top`), 3 threads (main, presenter, scaler worker) |
| `podium-conduit` | RSS 3,228 KiB, 2 threads |
| CPU use, idle Connected screen | `/proc/PID/stat` over 3 s: runner 118 ticks (about 39% of one core), emulator 25 ticks (8%), conduit 1 tick (0.3%). `top` snapshot: 12% usr, 15% sys, 72% idle; load 1.50 |
| Panel | `/dev/fb0` = `mediatekdrmfb`, 480x360, 32 bpp, stride 1920, `virtual_size=480,360`, blank 0 |
| DRM | `/dev/dri/card0` (Lima), `/dev/dri/card1` (mediatek-drm), `/dev/dri/renderD128`; `card1-DSI-1` status connected |
| Panel refresh | `dmesg` `Y2SCAN` vblank counters: 16 at 0.831 s, 83 at 1.861 s, 150 at 2.891 s, 218 at 3.941 s -> 64.8-65.1 Hz, frame period 15.4 ms |
| Scaling mode | `upscale=1 enhance=1` in `panel-state`; log: `panel: upscale on (480x360 sharpened)`, `panel: enhance on (Catmull-Rom, 0.3 definition, contrast and black level)`, `gpu: CPU scaler (flag off)`, `presenter: multicore worker started` |
| Present cost (logged by the emulator) | 113 frames: avg latency 17,604 us, avg CPU 15,777 us; 48 frames: 15,922 / 15,530 us; 39 frames: 15,734 / 14,354 us. Earlier doc value: 12.6 ms and 21.6 ms (`docs/HOW-IT-WORKS.md` section 3) |
| Backlight at measurement | 23 (the owner's stored brightness, not forced 32) |
| Guest display pipeline | `runner-y2` composes five S5L8702 layers in software (`disp_compose()`), hashes the UI layers every 16 ms, waits 1 ms after DISP register writes, and sends at most one 320x240 RGB565 frame per 15.5 ms (`s5l.fb_dirty && now - last_present >= 15500`) |
| `panel-state` at idle | `frames_read=55 presented=55 dropped=0 queued=55 done=55 busy=0 active=1 dark=0 lit=1 held=0 guest_off=0 seq=55` (before guide-screens restarted the emulator at 00:12Z) |

### 2.2 Real iPod classic (RepriseOS 2.0.5, USB Debug on, Disk Mode off)

Connected over USB on the same Mac as the Y2 vPod. Both report serial
`000A2700137F2820`; `tools/classic-probe rvud devices` lists:

```
1:4  iPod  serial 000A2700137F2820  no RVUD        (Y2 vPod's USB gadget)
1:5  iPod  serial 000A2700137F2820    RVUD v2      (real iPod classic)
```

Read with `python3 tools/classic-probe rvud --bus-address 1:5 ...`:

| Item | Reading |
| --- | --- |
| CPU / RAM (contract) | S5L8702, one ARM926EJ-S ARMv5TEJ, 64 MiB DRAM (`docs/CLASSIC-6G.md`) |
| RVUD INFO | version 2, firmware `0x660eb6ff`, core `0xe214ffbc`, transfer max 4096, display pipe `0x38900000`, clock 1,000,000 Hz |
| Guest heap | 6,160,768 of 54,288,352 bytes free (6,164,600 free in the 23:58Z read; about 11% free) |
| INFO flags | `0x00000000`: Disk Mode is off, so the guest owns USB and stays on its own screen while RVUD answers |
| Extensions | 42 records listed; live heaps sum 529,552 bytes, peaks sum 597,696 bytes. Largest live: `homebrew` 54,528, `codec` 52,784, `extension-manager` 43,000, `wifi` 38,424, `vorbis` 33,336, `scripts` 30,464, `bluetooth` 30,040, `appearance` 27,480 |
| Screen capture | `rvud screen` returned 3 text records (`Search`, `No Search Results`, `Search`). RVUD's SCREEN request returns the guest's UI text records, not pixel frames |
| Display hardware | Integrated 2D compositor (`0x38900000`) reads five DRAM layer descriptors and blends RGB565/ARGB layers; the LCD controller scans 320x240; clickwheel controller `0x3C200000`; PMU PCF50635; CS42L55 codec + MeCCA/SM1 DSP |

Memory comparison: the runner process that emulates the whole iPod on the Y2
uses about 205 MiB RSS, roughly four times the real iPod's entire 64 MiB DRAM
and about 24 times the guest's 54 MB heap. The real guest itself fits in a
54.3 MB heap; the runner adds the translated guest state, JIT code, layer
buffers and frame copies.

### 2.3 Colima VM

```
colima ssh -- sh -c 'uname -a; grep MemTotal /proc/meminfo; nproc; cat /proc/loadavg'
colima status
docker run --rm vpod-build sh -c 'uname -m; nproc; grep MemTotal /proc/meminfo'
```

| Item | Reading |
| --- | --- |
| Host | macOS Virtualization.Framework, aarch64, runtime Docker, virtiofs mount |
| Kernel / memory | `Linux colima 6.8.0-117-generic ... aarch64`; MemTotal 3,999,656 kB (4 GB); MemFree 1,230,832 kB; MemAvailable 3,498,908 kB; no swap |
| CPUs | 2 vCPU; load 0.00 |
| Containers | `vpod-build` (Debian 12 bookworm, aarch64, 2 CPU, 3,998,004 kB MemTotal), `vpod-arm:soft`, `vpod-video-rig:latest`, `debian:bookworm` and others; none has the Y2's mediatek-drm, GC9503V panel or `/dev/fb0` scanout |

Colima's runner/emulator runs are headless or rigged: the emulator draws into
an ordinary RAM buffer (`podium-emulator --headless` or test harness) or the
rig records frames; there is no 480x360 scanout racing the CPU scaler.

## 3. Display and presenting paths

### Real iPod classic

* Guest firmware writes its UI into DRAM layer buffers and updates five layer
  descriptors. The hardware 2D compositor at `0x38900000` composites them for
  the LCD controller at `0x39200000`; the LCD scans the result out at panel
  rate. No host process, no 1.5x scaling and no CPU copy sits between the
  guest's picture and the glass.
* The same 2.0.5 code runs on both the real iPod and the Y2 vPod, so the
  guest's own drawing logic (including the keyboard) is the same; only what is
  between the DRAM layer and the glass differs.

### Y2 vPod: guest side (`runner-y2`)

* `firmware/runner/s5l8702.c:3704` `disp_compose()` blends up to five UI
  layers plus a video layer into a 320x240 RGB565 `s5l.fb`.
* Compose policy (`s5l8702.c:4477-4512`): a DISP register write starts a 1 ms
  settle window (`disp_write_us < 1000`), a periodic poll runs every 16 ms
  (skipped when the NEON layer hash is unchanged), and compose plus
  `frameout_send()` are held to at least 15.5 ms apart. `frameout.c:169`
  writes one whole frame message to `frames.fifo`; a newer frame replaces an
  older one that has not started yet, and the reader always gets whole frames.
* So the guest hands over complete 320x240 snapshots at up to about 64.5 Hz.
  The runner itself is not what draws directly to the Y2 panel.

### Y2 vPod: host side (`podium-emulator`), the flicker path

* `podium-emulator.c:615-630` `struct panel` holds one `mapping` (the mmap of
  `/dev/fb0`), `mapping_bytes = stride * height` (691,200 bytes),
  `pixels = mapping`.
* `panel_open()` (lines 833-899) maps `/dev/fb0` and logs
  `panel: 480x360 stride 1920 bpp 32`. There is no second buffer.
* Guest frames: main loop queues the newest 565 frame to `g_pres`; the
  presenter thread (`presenter_worker`, lines 1144-1175) expands it to XRGB
  and calls `panel_present_guest()` (lines 1000-1054). With the default CPU
  path that calls `scale_frame()` -> `ir_scale_frame(..., enhance=1)`, which
  on ARM NEON calls `ir_fast_scale_frame()` (`iridium-scaler.h:946`). That
  function splits the 360 output rows at the middle: the presenter thread
  writes the top half while a second `scale_worker` thread writes the bottom
  half, both straight into `panel->pixels` (the live scanout mapping).
* `panel_present()` (lines 902-911) then calls `FBIOPAN_DISPLAY` with the
  current `var` (yoffset 0). On `mediatekdrmfb` this cannot switch buffers:
  `/sys/class/graphics/fb0/virtual_size` is `480,360`, so
  `yres_virtual == yres`. The kernel generic fbdev helper fills
  `yres_virtual = fb->height` and rejects any larger value in
  `drm_fb_helper_check_var()`; generic fbdev emulation is single-buffered.
  The pan call with yoffset 0 is a successful no-op, which is why no
  `panel: pan failed` line appears.
* Timing: the panel's own refresh is about 64.9 Hz (15.4 ms per frame, from
  the kernel `Y2SCAN` vblank log). One CPU present measured 15.7-17.6 ms
  latency and 14.4-15.8 ms CPU in `emulator.log`. That is **longer than one
  whole panel frame**. While those 15.7-17.6 ms of row writes land in the
  live scanout buffer, the panel scans the same memory: the top of the frame
  is new while the bottom is still old (or the other way with the two
  scaler threads). The tear is visible on every present and its position
  moves with the relative phase of the ~65 Hz scan and the presenter.
* All the other emulator drawing (boot splash/throbber, messages, the
  restored guest frame after the radio menu) goes through the same
  `scale_frame()` + `panel_present()` path, so those pages tear the same
  way, but a still page hides it; a keyboard redraw does not.
* GPU path: `iridium-gpu.c` can present through Lima (`card0`) and MediaTek
  KMS (`card1`) using two dumb scanout buffers and `drmModePageFlip` with a
  flip event, and it restores `orig_crtc` on close. It is off by default
  (flag `/data/iridium/gpu-presenter` or `PODIUM_GPU=1`), and the earlier
  measured cost was 14.5 ms GPU vs 12.6 ms CPU (`docs/HOW-IT-WORKS.md`
  section 3.2). `emulator.log` here says `gpu: CPU scaler (flag off)`.
* `fast_scale_frame()` at `podium-emulator.c:819-823` is **defined but never
  called**. It is dead code. The `ir_fast_scale_frame()` it wraps is still
  used, through `ir_scale_frame()` (`iridium-scaler.h:946`). So the unused
  wrapper is not part of the bug, but it is safe to delete.

### Colima VM

The same runner/emulator code runs in containers on Colima, but the panel
device is absent or headless. Frame drivers write the full 480x360 frame to a
file or RAM and the test reads complete files: no scanout races the writer.
That is why the keyboard flicker is reported on the Y2 and not in the Colima
tests, and why a Colima test can still check the guest's frame contents.

## 4. Flicker isolation

The reports are "flickering keyboard symbols" and "buggy rendering" on the Y2
vPod. There are two real causes and one non-cause. They stack.

### Cause 1 (main, Y2 only): the host scales into the live single-buffered scanout

Facts from this run: `virtual_size=480,360` (one buffer); `panel_present()`
cannot page to a second buffer; the CPU scaler writes the 480x360 frame in
place for 15.7-17.6 ms while the panel scans at 64.9 Hz (15.4 ms per frame).
The writes outlast a full refresh and come from two threads (top half on the
presenter, bottom half on the scale worker). Any bitmap that changes (the
keyboard's blue lens, selected key label, typed characters) is therefore seen
part-new, part-old while it is drawn; moving the wheel makes the tear line
travel, which the eye reads as symbols flickering. `docs/HOW-IT-WORKS.md`
section 3.1 already names this single-buffer path as the cause of the 240p
keyboard flicker; the Y2 numbers above confirm the race is structural, not
timing luck: present time (15.7-17.6 ms) is longer than the panel period
(15.4 ms).

Why the same redraw does not flicker on the real iPod: the LCD controller
scans the guest's DRAM layers through the hardware compositor; there is no
15 ms host rewrite of the panel memory. The firmware's drawings appear on
the glass as the LCD scans them.

### Cause 2 (guest keyboard, smaller): a two-phase strip redraw 1 ms apart

The shared RVX keyboard (`repriseOS-extensions/extensions/shared/keyboard.c`)
draws its letter strip in two steps when the strip edges cut a key:

* line 618: `int alone = rv_gfx_clip()->width <= strip_at.width + 2;`
* lines 622-631: when `!alone`, any key whose glyph crosses `strip` or `end`
  sets `cut = 1` and is **skipped** for this draw.
* lines 634-635: `if (cut && k->blink && !k->strip) k->strip =
  rv_timer_start(k->owner, 1, 0, strip_again, k);` - 1 ms later
  `strip_again()` invalidates `strip_at`, and the next draw has `alone == 1`
  so the edge letters are drawn.

That leaves a 1 ms window in which the layer lacks the clipped edge letters.
On the real iPod the window lives 1 ms in layer RAM and only a small band of
one 15.4 ms scan could catch it (the strip row is a fraction of a millisecond
of scan). On the vPod, `runner-y2` only samples layers on a 15.5 ms present
grid (`s5l8702.c:4496-4502`); when the first draw lands just before a compose
and present, the whole host frame carries the missing edge letters for one
frame time (~15.5 ms), then the second draw arrives. That is a visible
one-frame flash of missing edge symbols, separate from Cause 1. The r9 notes
already recorded this ("the shared guest keyboard also skips clipped edge
keys and redraws the strip 1 ms later", `comms/20261227T1252Z-buffy-r9-published.md`).

### Not the cause

* **Guest instruction speed / CPU load**: the runner is idle at the Connected
  screen (~39% of one core, 4 threads ready) and the presenter is slow
  because of the scaler and scanout race, not because the emulated CPU is
  saturated at that moment. Real iPod heap is 54.3 MB total and it does not
  flicker; the runner's 205 MiB RSS is memory, not frame pacing.
* **`fast_scale_frame()` being unused**: dead wrapper; the real NEON fast
  path is called from `ir_scale_frame()` and runs.
* **GPU presenter**: off (`gpu: CPU scaler (flag off)`).
* **Frameout splitting frames**: `frameout.c` only sends whole messages and
  replaces unstarted older frames; the reader never sees half a 320x240
  frame. The half-drawn frame is created on the Y2 host side, not in the
  guest transport.

## 5. Proposed fix (smallest correct change)

### 5.1 Recommended: RAM shadow buffer plus vertical-blank copy in `podium-emulator.c`

Do not scale into the live scanout. Scale and draw into a RAM shadow buffer
of the same size, wait for the panel's vertical blanking with
`FBIO_WAITFORVSYNC`, then copy the whole 691,200-byte frame to `/dev/fb0` in
one burst. `drm_fb_helper_ioctl()` implements `FBIO_WAITFORVSYNC` for DRM
fbdev emulation (the only fbdev ioctl it implements); the copy starts at
blanking and a 691 KB linear copy is several times faster than the 360-row
panel scan, so the beam only ever sees a complete old frame or a complete new
one. If the ioctl fails (another DRM master, older kernel), the code copies
immediately and logs once, so the old behaviour remains as a fallback. The
fb0 device stays the visible buffer, so `podium-radio` (which draws to fb0
while a guest runs), `iridium-screenshot` (which reads fb0), `capture_frame()`
and `panel_state_write()` keep working without changes.

Hunks against the current tree (line numbers move; anchors are the code):

```diff
--- a/firmware/poc/podium-emulator.c
+++ b/firmware/poc/podium-emulator.c
@@ struct panel {
     uint8_t *mapping;
     size_t mapping_bytes;
     uint32_t *pixels;
+    uint8_t *shadow;        /* off-screen frame; panel_present copies it at vblank */
     int width;
     int height;
     int stride;
@@ panel_open(), after the mmap succeeds
     panel->pixels = (uint32_t *)panel->mapping;
+    /* mediatekdrmfb exposes one 480x360 scanout buffer (yres_virtual ==
+     * yres), so FBIOPAN_DISPLAY cannot show a second buffer. Compose into RAM
+     * and copy to fb0 at vertical blanking: the panel must never scan the
+     * 15-18 ms CPU scale while it is half drawn. */
+    panel->shadow = calloc(1, panel->mapping_bytes);
+    if (panel->shadow)
+        panel->pixels = (uint32_t *)panel->shadow;
     logline("panel: %dx%d stride %d bpp 32", panel->width, panel->height,
             panel->stride);
@@ static void panel_present(struct panel *panel)
-    struct fb_var_screeninfo var = panel->var;
-
     if (panel->fd < 0)
         return;
+    if (panel->shadow) {
+        static int vsync_warned;
+        int zero = 0;
+
+        /* drm_fb_helper_ioctl implements only FBIO_WAITFORVSYNC. Starting the
+         * 691 KB copy at blanking keeps it ahead of the panel scan, unlike the
+         * 15-18 ms scaler writes that used to race the beam. */
+        if (ioctl(panel->fd, FBIO_WAITFORVSYNC, &zero) < 0 && !vsync_warned) {
+            vsync_warned = 1;
+            logline("panel: FBIO_WAITFORVSYNC failed (%s); copying without vsync",
+                    strerror(errno));
+        }
+        memcpy(panel->mapping, panel->shadow, panel->mapping_bytes);
+        return;
+    }
+    struct fb_var_screeninfo var = panel->var;
+    var.activate = FB_ACTIVATE_NOW;
     if (ioctl(panel->fd, FBIOPAN_DISPLAY, &var) < 0)
         logline("panel: pan failed: %s", strerror(errno));
@@ static void panel_close(struct panel *panel)
     if (panel->gpu)
         iridium_gpu_close(panel->gpu);
+    free(panel->shadow);
     if (panel->mapping) {
```

Notes:

* Headless panels and the host tests that build `struct panel` by hand never
  set `shadow`; they keep writing straight to `pixels`, so
  `test-emulator-hal.sh` and `test-emulator-ui.sh` expectations are
  unchanged.
* The GPU path does not use `panel_present()`; if a GPU present fails and the
  code falls back to `scale_frame()` + `panel_present()`, the shadow copy
  takes over automatically.
* Trade-off: a present now waits on average half a panel frame (~7.7 ms) for
  the next vblank, and the copy adds roughly 0.5-1 ms of CPU. The presenter
  thread is separate from input, so key response is not delayed; displayed
  frames can be up to one panel period later. If that latency is not
  acceptable, or if a 691 KB copy still tears under heavy CPU load, use 5.2.
* Add a small test: build a `struct panel` with `mapping`, `shadow`, `fd` set
  to a pipe/eventfd (so `FBIO_WAITFORVSYNC` fails with ENOTTY), different
  contents in the two buffers, call `panel_present()`, and assert `mapping`
  now equals `shadow` and the function returned without `pan`. Also run the
  existing `test-emulator-hal.sh`, `test-emulator-ui.sh`,
  `test-iridium-240p.sh`.
* Checked on the host only: the four hunks were applied to a temporary copy
  of the current `podium-emulator.c` and compiled in Docker `vpod-build`
  against `tests/test-emulator-hal.c`. All existing tests passed, and a
  temporary extra test with a pipe fd (so `FBIO_WAITFORVSYNC` fails with
  ENOTTY) confirmed `panel_present()` copies `shadow` to `mapping`
  (`PASS: shadow frame is copied to the mapped panel`). The hunks are not
  applied to the tree (parent owns the file) and were not run on the Y2.
* On the Y2, compare `present: totals ... avg_latency_us` before/after (it
  should go up by about 7-8 ms) and check `emulator.log` for the
  `FBIO_WAITFORVSYNC failed` line. Open the Wi-Fi password keyboard and
  move the wheel across the keys and watch for half-drawn rows.

### 5.2 If a real double buffer is wanted: KMS page flips on `/dev/dri/card1`

The fbdev route cannot double buffer: `mediatekdrmfb` has one 480x360
buffer and the kernel rejects `yres_virtual > fb->height`. The proven
alternative is the one `iridium-gpu.c` already uses: open `/dev/dri/card1`,
`drmSetMaster()`, find the connected connector/CRTC/mode 480x360, create two
or three dumb buffers (480x360, 32 bpp, pitch 1920), add FBs, set the CRTC to
one, and for each frame scale into the next buffer then
`drmModePageFlip(..., DRM_MODE_PAGE_FLIP_EVENT, ...)`. `present_direct()`
and `wait_flip()` in `iridium-gpu.c` are the working template; the
`iridium_gpu_close()` path shows how to restore `orig_crtc` and drop master.
Three buffers avoid waiting for the previous flip before starting the next
scale; two buffers add up to one vblank of wait per frame. This needs more
than a buffering change because `podium-radio`, `iridium-screenshot` and
`capture_frame()` read or write `/dev/fb0`:
`radio_poll()`, `fm_confirm_dialog()` and `fm_player_run()` fork
`podium-radio`, which draws to fb0, so each fork would have to restore the
original CRTC first and re-set the scanout after the child exits; screenshots
and `--capture` would need the active buffer's pixels (a mirror copy to fb0,
or a snapshot file the helper reads) and the close path must restore fb0
before the conduit repaints. Given those extra moving parts, 5.1 is the
smaller change that removes the tear; 5.2 is the fallback if the copy ever
proves too slow on the Y2.

### 5.3 Guest keyboard strip: draw the strip in one pass (separate small fix)

In `repriseOS-extensions/extensions/shared/keyboard.c` `kb_draw_tray()`, the
edge keys that are skipped when `!alone` (lines 622-631) are why the second
1 ms redraw exists. The smallest reliable fix is to make the strip draw
atomically instead of in two frames: either clip the edge glyphs
horizontally to the strip (so they can be drawn in the same pass even when
the redraw clip is wider than the strip), or have the owner invalidate the
strip rect and draw it in that clip first, then the rest of the tray. Check
that no `rv_timer_start(..., 1, 0, strip_again, ...)` remains for the normal
case. This file belongs to the keyboard lane; it is a guest-side polish that
matters after Cause 1 is fixed. Verify with a frame dump of the guest's
`frames.fifo` while pressing an edge key: two consecutive frames must both
contain all strip letters. This is not required to fix the Y2 tear.

## 6. RepriseOS USB Debug: what it gives and how to use it safely

`docs/REPRISE-USB-DEBUG.md` has the wire protocol. What was used here, and
why it matters:

* With Debugging on and **Disk Mode off** (`INFO flags & 1 == 0`), the guest
  keeps the USB port; it does not show the Connected screen and the debug
  endpoint still answers on EP0 (vendor requests `0xC0`/`0x40`, magic
  "RVUD"). That lets the real iPod be measured while it runs its own UI.
* Read-only requests used: `INFO (0xD0)`, `extensions` (INFO plus `READ`
  `0xD1` of the extension list records), `clock (0xD9)`, `screen` (`0xD7`
  arm, `0xD8` read). `screen` returns text records with positions, not
  pixels, so it cannot show pixel-level flicker; it does show the guest's
  own UI state.
* `disk-mode on` (`0xE8`) would let a computer mount the iPod and change
  what is on screen; it was not sent. `input` (`0xD4`) was not sent from this
  lane. `write`/`reset`/extension toggles were not used. Nothing in this
  study flashed or changed the Y2; Y2 mode was `reprise` throughout.
* Because both iPods answer with the same serial, always address the real
  iPod explicitly: `--bus-address 1:5` (check `rvud devices` again if the
  bus/address changes; the vPod has no RVUD).

## 7. Not checked / limits

* No camera or high-speed video capture was taken of the real iPod keyboard,
  so the claim that the 1 ms edge-key redraw is invisible there is from the
  hardware contract and timing, not from a recorded pixel stream. RVUD
  SCREEN gives text records only.
* The shadow/vsync hunks were compiled and host-tested only on a temporary
  copy, not applied to the tree and not run on the Y2 here (this lane owns
  evidence only, and `guide-screens` was driving the Y2 from 00:12Z). The
  KMS alternative was not compiled at all. They are code-reviewed against
  the current `podium-emulator.c` and kernel `drm_fb_helper.c` behaviour
  only.
* `FBIO_WAITFORVSYNC` on this exact Y2 kernel was not called in a test;
  the kernel's `drm_fb_helper_ioctl()` implements it, and the hunk logs and
  falls back if it returns an error.
* Colima was measured as a VM (CPU, RAM, kernel, Docker images), not timed
  against the Y2 in the same test; the earlier ~0.9 fps rig figure comes from
  `docs/evidence/2026-12-23-scroll-and-slide/README.md`.
* Y2 CPU/process numbers were taken while the guest sat on the RepriseOS
  Connected screen. A busy screen (animations, video) will use more runner
  CPU; the presenter cost measured across three emulator runs was
  15.7-17.6 ms regardless of that.

## 8. Implementation after this study

Section 5.1 is now applied to `firmware/poc/podium-emulator.c`: `struct panel`
has a `shadow` buffer, `panel_open()` composes into it when allocation
succeeds, `panel_present()` waits with `FBIO_WAITFORVSYNC` (one warning log on
failure) and copies the whole shadow frame to `panel->mapping`, and
`panel_close()` frees it. A NULL shadow keeps the old `FBIOPAN_DISPLAY` path
for headless panels and host tests. The new host test
`firmware/poc/tests/test-panel-shadow.sh` (with `test-panel-shadow.c`) checks
the copy with a pipe fd (ENOTTY from the vsync ioctl) and the no-shadow
fallback.

Host checks in Docker `vpod-build`: `test-panel-shadow.sh` PASS;
`test-emulator-hal.sh` all tests passed; `test-emulator-ui.sh` ok;
`test-iridium-240p.sh` PASS (55 frames). Not checked on the Y2: the panel was
not driven, so the vsync ioctl result, the added present latency and the
visible keyboard redraw are still to be seen on the player.

Section 5.3 is also applied in `repriseOS-extensions/extensions/shared/keyboard.c`
(commit `be081fd5`): `kb_draw_tray()` draws every key in one pass and draws a
key only when its whole label fits inside the strip window, so the 1 ms
`strip_again` redraw and the half-cut edge labels are gone. The two extensions
that link the shared keyboard were rebuilt with the fix and packaged in
`2a821d35` (`wifi.rvx` 22,988 bytes, `youtube-music.rvx` 35,204 bytes; guest
`MANIFEST.sha256` and `REPRISE-VERSION` updated; `tools/classic-inputs` 35
files ok). The new strip was not viewed on a Y2 or a rig.
