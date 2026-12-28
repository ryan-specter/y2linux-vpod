# Runtime and HAL: how close to bare metal

This document describes how retailOS (iPod Video 5.5G firmware) runs on the
Innioasis Y2, where its time goes today, and the plan to make it run with
less overhead while Y2Linux supplies the hardware the iPod never had. Every
number here was measured on the Y2 (Cortex-A7, 4 cores, up to 1.3 GHz,
Linux 6.18) on 2026-11-29 unless marked as an estimate.

## 1. What the runtime already is

The runtime is not a full-system emulator. It is a user-space
paravirtualisation layer:

| Guest activity | How it runs on the Y2 |
|---|---|
| Ordinary ARM instructions of both iPod cores (menus, database, drawing, MP3/AAC decode) | Natively on the A7 |
| Loads and stores to iPod SDRAM/IRAM | Natively: guest memory is mapped at the iPod's own addresses |
| Interrupt masking in the two shared mask helpers | Native paravirtual stubs, no trap |
| Other privileged instructions (MRS/MSR, exception return) | Trap (SIGILL), emulated on a virtual CPU |
| Device registers (timers, interrupt controller, disk, video chip, I2C) | Trap (SIGSEGV), emulated by device models |
| Code just after a trap, code in guest page 0 (below 0x2000) | Template JIT or interpreter inside the trap handler |

The PP5022 cores run at about 80 MHz with no FPU or SIMD; one A7 core
executes the same instructions natively roughly an order of magnitude faster
(estimate from clock and pipeline, not measured). For CPU-bound guest work the
Y2 is therefore already faster than the original hardware. Guest time is held
to real time on purpose, so the UI and audio keep the iPod's own pacing.

## 2. Measurements

| Workload | Wall time | User CPU | Kernel CPU |
|---|---|---|---|
| Cold boot to the first frame | 11 s | 4.0 s | 4.5 s |
| 10 s of continuous wheel scrolling in the menus | 10 s | 1.69 s | 1.58 s |
| Idle on a menu | 10 s | ~0.1 s total | |

- One trap round trip (signal delivery plus return) costs **~154 µs** with the
  boot image as shipped, and **4.2–4.3 µs** once `user_debug` is 0 (measured by
  the runtime's own calibration on the same device: `one trap costs 4292 ns`).
  The difference is the kernel's per-fault register report, not the signal
  itself. The runtime can be started with the level cleared until the next
  reboot, so the cheap number is available without flashing; a boot image
  without `user_debug=31` makes it permanent.
- The host profile during scrolling is dominated by the signal entry
  function and the syscall stub, not by guest code or the device models.
- The kernel log holds thousands of user register dumps from the runner.

**Cause:** the Y2Linux kernel command line contains `user_debug=31`. On ARM
this makes the kernel print a register dump for every user undefined
instruction and every user page fault, including faults the process handles.
Every guest trap therefore pays for formatting a log record. A signal round
trip on this class of core is normally a few microseconds to a few tens of
microseconds. About half of all CPU time was this logging before the
trap-tax module cleared the level.

The deploy command now enforces and reports this: it refreshes
`S85user-debug` and `y2_udebug.ko`, applies the module, and reads the runner's
own calibration (`cpu: one trap costs N ns`) before and after. Over 30 µs it
warns that the window includes the kernel's report. The same run records the
microSD sectors read and written, the audio bytes lost, the largest audio gap
sampled, and the guest trap count, so the RAM-backed DRAM change is separated
from the kernel's logging and the guest's own disk traffic.

The guest trap-site profile during scrolling (share of trap and timer
samples):

| Guest block | Share | What it is |
|---|---|---|
| 0x084640 | 38 % | RTOS "run on system stack" helper: `mrs CPSR`, set I, `msr CPSR`, … , clear I, `msr CPSR` — two privileged traps per call |
| 0x000100, 0x0000c0 | ~16 % | Exception entry code in guest page 0, which the host cannot map, so it always runs through the JIT |
| 0x07ccc0, 0x0cfb00 | 7 % each | memset/byte-copy and string helpers that happen to be running when the 1 ms timer signal lands |

## 3. The layers, from cheapest to most invasive

### Layer A — remove the trap tax (configuration)

Drop `user_debug=31` from the kernel command line of the Y2 boot image.
No runtime code changes. Expected effect: kernel CPU falls from about half
of the total to a small fraction, boot to first frame shortens, and battery
life improves. Requires rebuilding and flashing BOOTIMG, so it is an owner
decision.

### Layer B — more paravirtualisation in the loader (runtime)

The loader already rewrites privileged instructions in the image when it
loads it. Extend it:

1. **Inline interrupt-mask sequences.** Recognise the
   `mrs rX, CPSR` / `orr|bic rY, rX, #0x80|0xC0` / `msr CPSR_c|fsxc, rY`
   idiom wherever it appears (the block at 0x084640 is the hottest example)
   and replace it with a branch to a host stub that edits the shadow CPSR, the
   same mechanism the two mask helpers use today. Only an unmask that lets a
   pending interrupt in still traps.
2. **Hot device-access helpers.** Replace the firmware's small register
   accessors for the timers, the interrupt controller and the video chip with
   hypercalls into the device models, so a timer read is a function call, not
   a page fault.
3. **Exception entry.** Relocate the vector stubs (0x0–0x200) to a mapped
   alias and redirect the vectors, so interrupt entry runs natively.

Each item is measured with the trap-site profile before and after. The goal
is a trap rate low enough that the trap cost no longer shows in the profile.

**Measured result for the first item (2026-11-30).** With the profiler on, a
50-step scroll puts 45–48 % of samples at `0x084640`, the
run-on-system-stack helper. Its first two instructions are
`mrs r2, CPSR` / `orr r3, r2, #0x80` / `msr CPSR_fsxc, r3`; the helper's
callback runs with interrupts on and the pair is restored before it returns.
The pair was replaced by one native stub in the paravirtual page
(`PV_MASK_SAVE`): the stub builds the same `r2`, `r3` and shadow mask word and
returns to `0x084650`.

A/B on the device, same 60-step scroll, same binary, stub on and off:

| Configuration | Traps in the scroll window |
|---|---|
| pair left as traps (2 paravirtual functions) | 483–586 |
| pair redirected to the stub (4 functions) | 3,545 |

The redirect is a loss: entering the stub page makes the runtime stop the JIT
and take a native round trip, which costs more than the two traps it removes.
The patch is kept in `pv.c` behind `PODIUM_PV_MASK` for the day the entry path
is cheap (for example a stub called through a direct function pointer from the
JIT), and is off by default.

The lesson that carries to the other inline sites: a paravirtual hook only
pays when it removes a *whole function entry* (as the two mask helpers do),
not when it replaces one instruction inside a hot function.

### Layer C — high-level replacement of whole drivers (HAL)

Some guest drivers exist only to drive iPod chips the Y2 does not have.
Rather than emulate the chip register by register, hook the driver's entry
point and do the job with Linux:

| iPod function | Y2 implementation |
|---|---|
| Disk (ATA) | Already a virtual disk; can become a direct sector-copy hypercall |
| LCD/video chip frame updates | Already captured as whole frames and scaled 1.5× to 480×360 |
| Audio DAC (I2S/DMA) | Guest PCM is already produced (44.1 kHz stereo, continuous); route it to ALSA |
| Codec volume (I2C) | The guest's master (0x18/0x19) and headphone (0x1a/0x1b) attenuation are summed and applied to the Y2's Master level; full volume is unity (0 dB) and the bottom step mutes it. The same value sets the Bluetooth level. The guest PCM is not rescaled |
| Power chip (battery, charger) | Already fed from `/sys/class/power_supply`; the battery icon and the charging screen work |
| Piezo clicker | The runtime already emits a click event per wheel step; play it through the haptic motor or as a short sample |
| Click wheel and buttons | Already mapped from the Y2 evdev devices; one detent moves one item |

### Layer D — hardware virtualisation (out of reach for now)

The A7 has the ARM virtualisation extensions, which would let the guest run
in a real VM with true privileged instructions and cheap MMIO exits. The
current Y2Linux kernel is built with `CONFIG_KVM=n`, and the bootloader would
have to enter the kernel in HYP mode. Both are unverified on this board.
Layers A–C remove most of the overhead without that risk, so D is not
planned.

## 3a. Where the audio actually goes (measured 2026-11-30)

The guest's PCM leaves the runtime through two paths, both in `dev_i2s.c` and
`dev_dma.c`: a DMA transfer that waits for the I2S FIFO request (the fast
path), and CPU stores straight into `IIS_FIFO_WR` (buffered and flushed).
`PODIUM_AUDIO_DEVICE` selects the ALSA PCM; pointing it at ALSA's `file:`
plugin captures the exact bytes the guest produced, with no speaker involved.

With playback started in retailOS and the stream dumped:

- Output rate **178.6 KB/s** over a 10 s window — real time for 44.1 kHz,
  stereo, 16-bit, 0 KB reported lost, largest gap 81–90 ms.
- **99.8 % of the samples are exactly zero.** The non-zero content is one
  624-sample (14 ms) segment, identical each time, repeating about once a
  second; the rest is digital silence.

So the sample format, rate and pacing are correct, and the "static" is not
corruption: the guest plays the same small fragment and then outputs nothing.
The fault is upstream of the I2S — the decode/refill path (which buffer the
DMA reads, and whether the FIQ that refills it runs) — not the ALSA sink and
not the sample format.

`AUDIO_DUMP=1` (dev_dma.c) prints every audio DMA start and the same buffer
when its transfer ends, with the RAM address and how many bytes are not zero:

```
audio: start 1.0 ram 17bdc760 count 9216 nonzero 0 guest 9160246 ms
audio: end   1.0 ram 17bdc760 count 9216 nonzero 0
audio: start 1.0 ram 17bdeb60 count 9216 nonzero 0 guest 9160316 ms
audio: end   1.0 ram 17bdeb60 count 9216 nonzero 0
audio: start 1.0 ram 17bdc760 count 9216 nonzero 1534 guest 9160369 ms
audio: end   1.0 ram 17bdc760 count 9216 nonzero 1534
```

Three facts follow. The guest ping-pongs exactly two 9216-byte buffers
(52 ms each) at the right rate, so the DMA engine and its interrupt are
working. The count is identical at start and at end, so the guest is **not**
streaming into a buffer while it plays — a model that copied at the end would
see exactly the same zeros. And the buffer is genuinely empty when the
transfer starts, with a partially decoded fragment about once a second.

Therefore the missing audio is produced before the DMA: the decode path that
should fill those two buffers is not filling them. Both firmware images decode
in software (the Broadcom RPC table in `dev_bcm.c` has no audio codec entry),
so the next measurement is inside the guest's decoder — which is where the
`PROFILE` histogram and a write watch on the two buffer addresses point.

With a track genuinely playing (Now Playing, elapsed time advancing, 1 of 27)
the staging buffers are still zero at every start, and the profiler shows the
UI loop rather than a decoder: `084640`/`11c4c0`/`0cfb00` with no hot decode
function. A `WATCH_WRITE` on the buffer pages logs only two stores, both just
*before* the buffer (a header at `+0x74c`, value `0x40018`), and no store into
the buffer itself. So the firmware runs its player UI and its audio clock, but
the code that should decode into the staging pair never writes it.

The DMA engine was reading a memory-to-memory transfer's source as a device
register (`dev_access`), which returns zero. `dma_run` now reads the source
through `mach_ram_read` first and falls back to `dev_access` only when the
address is not guest RAM, and `DMA_TRACE=1` prints each distinct
memory-to-memory pair (`dma: mem-to-mem <src> -> <dst> <bytes>`) so the use is
visible in a run. This is a plain model bug either way; whether it is *the*
audio bug needs one run with a confirmed Now Playing state to see the pairs.

Starting a track by script needs one step per wheel detent and a screenshot
between steps, because a press that arrives while the list is redrawing is
dropped and the guest accelerates repeated detents. The sequence that reaches
playback in retailOS is: `C` on the main menu (Music), then `e` three times
(Playlists -> Artists -> Albums -> Songs), `C` to open the list, `C` to play the
top song, waiting about 2.5 s after each key; a capture after each step is the
only reliable check of where the cursor landed. Rockbox moves 1-2 rows per
injected detent, so its menu cannot be driven blind.

## 3a-bis. The interpreter, not the hooks, is the cost

A status line from a plain boot is decisive:

```
traps=23575 interp=61052439 exec=11561 irq=3621 sleep=1978 gt=37182ms
```

61 M instructions ran through the *interpreter* in 37 s while the JIT executed
1.5 M blocks. The reason is guest page 0: the runner could not map address 0
(the kernel's `vm.mmap_min_addr` is 4096), so every exception vector and every
scrap of code in the first 8 KB runs interpreted, and the profile confirms it —
`0000c0` alone is 27 % of samples. That is the real performance ceiling; no
hook can approach it.

The kernel here lets root lower `vm.mmap_min_addr`, and `mach_page0()` now
records whether the mapping at 0 succeeded. When it did, `is_direct()` in the
JIT and the interpreter accepts page 0, the JIT compiles blocks there, and
`fix_native_pc()` stops redirecting it to the alias. When it did not, every
path behaves exactly as before. The runner asks for the setting itself at
start (`allow_page0()`); one boot attempt still failed with the setting at 0
and the errno is not yet known, so the next run prints it.

`update_direct()` also claimed page 0 as directly accessible even when the
fallback mapping excluded it; the bit is now set only when the mapping at 0
really exists, so a direct[] bit never promises the host can reach the page.

A second, unrelated hazard found the same way: stopping a guest must never
kill `podium-usbd` or `podium-radio`. They own the USB gadget, and closing
MTP's FunctionFS takes the UDC down, dropping the console until the cable is
replugged. Test scripts stop `podium-emulator`, `runner-y2` and `aplay` only.

## 3a-ter. What the counters really mean, and where the time goes

`interp=` in the status line is **not** interpreted instructions: it adds every
instruction `run_ahead()` executes, JIT-compiled ones included. It is the work
done outside the main native loop (interrupt delivery, idle wake, handler
entry). A page-0 instruction that cannot be compiled is counted separately as
`p0=`; on this build `p0=0`, so guest page 0 has been compiling natively through
its `0x04000000` alias all along. Mapping address 0 itself is refused with
`EINVAL` for both a 64 MB window and a single page, as root, with
`vm.mmap_min_addr=0`, so that route is closed on this kernel — and unnecessary,
because the alias route works.

The host costs, measured with `HOSTPROF=1` (500 us samples of the runner's own
pc, symbolised with `addr2line`/`nm`) during a 10 s scroll:

- 51 % of guest time is `0x084640`, the firmware's interrupt entry stub: set the
  I bit, save the context, switch to the system stack, call the handler, restore.
  That is the firmware's own OS tick.
- Host side: the vDSO is absent on this kernel, so `clock_gettime` is a real
  system call, ~7 us here. `strace -c` over 5 s of scrolling counted 22,932
  `clock_gettime64` calls (66 % of syscall time). `timers_usec()` and
  `timers_resume()` now read the value cached once per batch
  (`cpu_refresh_guest_time()`), which removed about 7 % of those calls; audio,
  DMA and disk deadlines still read the exact clock.
- The display path used to write `frame.ppm` (518 KB + rename, up to four times
  a second) on every dirty frame, although the app takes its frames from
  `frameout`. It is now behind `FRAME_PPM=1`: a 20-detent scroll writes 17
  frames fewer and the flash sees no frame traffic at all.

Interaction baseline on this build (20 wheel detents, 0.3 s apart, menu list):
67-84 host clock ticks, 0.7-0.8 s of CPU, every detent delivered, one frame each.
Idle menu: ~5-6 % of one core. Boot: the launcher must be told to start the
iPod firmware; it reads `/data/podium/mode` and auto-starts only when
`/data/podium/autoboot` exists (`conduit: selected ipod` in
`/data/podium/logs/conduit.log`).

## 3a-quater. Guest DRAM was on the flash

The runtime's guest DRAM is 64 MB mapped at the guest's own addresses. The
source chose its backing with `#ifdef __ANDROID__` around `<linux/ashmem.h>`,
but the runtime is built with the plain ARM Linux cross compiler, which never
defines `__ANDROID__`: the ashmem branch was compiled out of every build on the
player. `strings` on the deployed binary confirms it — neither the branch's
log line nor any ashmem string is present. The runtime therefore fell through
to `guest-dram.bin` on `/data` and mapped it `MAP_SHARED`, so the kernel wrote
the guest's dirty pages back to the card continuously, and a guest store to a
page under write-back waited for the flash. That is the stall the audio path
already recorded (up to 150 ms per event) and the reason the interface feels
slow while the guest's own CPU counters look idle rather than busy: the guest
is waiting, not computing.

The player runs Linux 6.18.56-y2linux (measured; docs/USB-BRIDGE.md), so
`memfd_create` (in Linux since 3.17) is available. No device capture names
`/dev/ashmem`; on this kernel the memfd path is the one that runs, and the
ashmem branch is a portability fallback for older Android kernels that offer
that device instead. Both are fd-backed shared memory, which is what guest
DRAM needs because the same 64 MB is mapped at several guest addresses. A
plain anonymous mapping is RAM but cannot be mapped at a second alias: the
aliases would see unrelated pages, so it is not a DRAM mechanism.
The runtime now chooses in `runner-src/dram_backing.c`: memfd first, ashmem
second, and if neither works it refuses to start instead of opening
`guest-dram.bin`. `DRAM_FILE=1` is the only route to the file, for an A/B
measurement, and the log marks it as such. A normal start logs
`DRAM_BACKING_OK memfd` and `loader: guest DRAM is 64 MB of RAM (memfd)`; the
snapshot copies DRAM to and from `guest-dram.bin` only on save and load.

`runner-src/dram_backing.c` has a host proof,
`firmware/.cache/poc/test/run-dram-backing-tests.sh`: it links the runtime's
own translation unit and confirms from `/proc/self/maps`, not only from the
log, that the pages are `/memfd:guest-dram`, that the base at `0x10000000` and
the alias at `0x14000000` share bytes, that the file is entered only with
`DRAM_FILE=1`, and that `anon` and "no mechanism" are refused loudly. The
host has no `/dev/ashmem`; a labelled `LD_PRELOAD` shim (`test/ashmem-shim.c`)
makes the device a memfd so the module's real ashmem branch runs, and the map
shows `/memfd:ashmem-shim` with the alias sharing bytes, while the unshimmed
run still refuses. That proof also caught a real bug: the fallback used ioctl
type byte 0x61 where Android's ABI uses `__ASHMEMIOC` 0x77; it now uses 0x77.
The full ARM runtime cannot execute on this computer, so the mapping proof
uses the same source file it links.

`firmware/poc/deploy-and-measure.sh` is the single command for the player: it
takes the stale lock, installs both binaries with `.new`/md5/`mv`, requires the
`DRAM_BACKING_OK memfd` line (an absent or file-backed line rolls both
binaries back and aborts), and records the boot time, the trap cost, the
20-detent scroll, the microSD sectors and a 60 s audio window before and
after. Measurement is pending: the player was off the USB bus when this was
built, so §8 has no post-fix numbers yet.

## 3b. Whole-function hooks (HLE)

The measurement in §2 settled the shape of an accelerator here: replacing one
instruction inside a hot function loses, because entering the host page costs
a JIT stop and a native round trip. Replacing the *whole body* of a function
that runs thousands of times a second is the opposite case, and `hle.c` makes
that a general mechanism:

- a table of guest entry points, each with the three words its function starts
  with and a native implementation;
- the loader writes the same two-word indirect jump the mask stubs use at the
  entry, aimed at a trap word in the host page (`PV_HLE + 8 * index`);
- the handler runs the native function with the guest's registers and returns
  to the caller's `lr`.

The default is none: nothing is hooked unless `HLE=` names it, and a hook is
installed only when the entry's first words match the recorded ones, because a
wrong hook corrupts guest memory without any visible failure. A default run is
unchanged. The `memcpy`/`memmove` hooks were once installed when `HLE` was
unset; that default is gone, so the reference boot is unmodified guest code.

The first hook is the firmware's `memmove`. The image at `0x07cb94` starts with
the overlap decision (`subs r3, r0, r1` / `cmpcs r2, r3` / `bls <forward>`),
uses `ldmdb`/`stmdb` word loops with byte tails, takes `dst` in r0, `src` in r1
and the count in r2, and leaves r0 advanced — so callers cannot depend on a
return value. The profile of an idle screen put about half its samples in that
function's byte tail, which is what makes it worth replacing: a host `memmove`
moves the same bytes in one call.

Checked on this computer, with the dispatcher compiled for the host and a fake
RAM (not on the device):

```
installed=1
jump=e51ff004 target=0f000200 trap=e7f000f0
handled=1
same=1 r0=10000100 pc=11112222      (64 bytes copied, r0 = dst, pc = lr)
overlap_ok=1 pc=33334444            (dst = src + 8 behaves as memmove)
foreign=0                           (a pc outside the hook slots is not claimed)
```

Recorded: the hook showed no gain (`AGENTS.md`, 2026-12-12), so hooks stay
opt-in and an unset `HLE` leaves the image unmodified. To repeat the A/B on
the player: run the same workload with and without
`HLE=memmove HOOK_STATS=1`, comparing `PROFILE` samples and wall time.

## 4. Features beyond the iPod

All of these follow one pattern: the guest UI stays the iPod's own, and a
**hypercall** (a reserved trap word the loader places in an injected menu
handler) asks a Linux service to do the work.

| Feature | Linux side (present on the Y2 image) | Guest side |
|---|---|---|
| Speaker / headphone output | ALSA card `Y2Audio`, headphone jack events on its own input device | Existing audio path |
| Bluetooth audio | BlueZ (`bluetoothctl`) and an ALSA Bluetooth bridge | Existing audio path, routed by the host |
| Bluetooth pairing menu | BlueZ D-Bus API | Injected Settings ▸ Bluetooth list: scan, pair, forget |
| Wi-Fi menu | `wpa_supplicant`, `iw` | Injected Settings ▸ Wi-Fi list: networks, passphrase entry with the wheel |
| Computer sync | USB gadget (configfs is live: ECM + MTP today) exporting the iPod disk as mass storage | The guest's own "do not disconnect" state, driven from the USB connect pin |

Menu injection needs the firmware's menu and list controller structures
reverse engineered first. That is the main reverse-engineering task of this
phase. Sync needs the iPod disk to become a real block image instead of a
folder assembled in memory, so the host can export the same bytes over USB.

### 4.1 Settings hook map (iPod Video 5.5G image, addresses as loaded)

Established by disassembly; runtime confirmation pending.

| Address | Role |
|---|---|
| `0x1bf774` | Settings row constructor. Stores class pointer `0x0066ec80` at object +0, copies the descriptor's first byte (row kind) to +4, reads the row's 16-bit preference id (pid) from descriptor +26, and looks up that row's handler. pid `0` and `0x7a01` skip the lookup. |
| `0x1d3050` | `find_settings_handler(pid)`: lookup in the handler map at `0x108708b4`; returns 0 when none is registered (the firmware then logs "Could not find settingsHandler for pid"). |
| `0x13b544` | Map insert `(map, key, value)`; `0x13b564` is the lookup. |
| `0x1d32d0` | `register_settings_handler(handler, pid)`: inserts into the map at `0x108708b4`. |
| `0x1d3180`–`0x1d31fc` | Boot-time registration of the handlers for pid `0x8`, `0x80` (a 0x4c8-byte object) and `0x2b00` (a 0x8c-byte object). |

A handler is an object whose first word is its class table; the row calls
through it (offsets `0x8c` and `0x90` are used for value get/set). Adding a
Bluetooth or Wi-Fi row therefore needs: one more row descriptor in the
Settings menu's row list, one handler object whose class table forwards to a
hypercall, and one extra `register_settings_handler` call at boot. The row
list itself is located next, from guest RAM while the Settings menu is shown
(search for live objects whose first word is `0x0066ec80`).

UI strings are compiled into the image as one packed, NUL-padded block per
language (English around `0x4b0000`–`0x4b5000`); the resource volume holds only
fonts and the VideoCore programs (`h264dec.vll`, `aacdec.vll`, ...). Video
playback is decoded by those VideoCore programs, so it needs a host-side
decoder behind the video chip model before movies can play.

## 5. Order of work

1. Owner decision: rebuild BOOTIMG without `user_debug=31` (Layer A).
   Re-measure.
2. Audio to ALSA, with headphone/speaker switching and clicker feedback
   (Layer C). These are host-side changes only.
3. Loader paravirtualisation of inline mask sequences and the vectors
   (Layer B), driven by the trap-site profile.
4. Persistent disk image plus mass-storage export for computer sync.
5. Menu-injection reverse engineering, then the Bluetooth and Wi-Fi menus.

## 5a. The power button is the Hold switch, and who owns the light

The Y2 has no Hold switch, so a short press of its power button is one flick
of the iPod's: the front end sends an absolute state (`L` hold on, `U` hold
off) to the runtime, which drives the modelled switch line (port A bit 5, low
= on). Absolute, not a toggle, so a guest resumed from a snapshot can never end
up with the switch in the other position from the one the front end shows. A
long press never reaches this path: that is the platform's hardware reset.

Power toggles hold and never sends a guest key of its own. Locking leaves the
panel as it is; a lit screen stays lit, and the guest's own backlight timeout
decides when it goes dark. Unlocking a dark panel relights it at the guest's
last brightness so the player is usable again.

**Powering on from off.** The stock loader starts Linux as soon as it sees a
Power press, before userspace can time the press. The initramfs program
`/sbin/y2-offline-charge` (`firmware/poc/iridium-offline-charge.c`, run by
`/init` before the splash and storage) gates normal boots whose loader reason
is a user power-on: reason 0 (cold Power press), 1 (power-on at plug-in) or 3
(charger reset with Power held). Software restarts and watchdog resets (reason
4), forced boots (reason 6), RTC/META/other reasons, recovery images
(`y2.recovery=1`, `recovery_image=1`) and charger-mode boots (loader modes 8
and 9, which keep the offline charging screen and its 2 s hold) start at once.
The panel stays dark while the gate waits. The hold is measured against Linux
monotonic time, which starts at Linux boot and therefore after the physical
press: Power still down at 1.5 s of uptime, or released at or after that point,
completes the gate and lets init continue. A key already up at the first look
(a press released before userspace opened input) or released before 1.5 s
powers the player off again through `reboot(RB_POWER_OFF)`. Because the press
precedes Linux, the physical hold is at least 1.5 s and in practice about two
seconds; holding longer starts the player without waiting for release. If the
PMIC key device is missing or unreadable, the gate is skipped so a boot is
never blocked. Host test: `firmware/poc/tests/test-charge-boot.py`; not yet
verified on a Y2, because the gate ships in the BOOTIMG and RECOVERY initramfs
(`sbin/y2-offline-charge`, `firmware/iridium_channel.py`) and needs a package
rebuild and flash.

While no running guest owns the panel (no runner, or a started guest that has
not presented a visible frame yet, including hidden black frames; the boot,
restart, stopped and error screens), a Power press that would lock is ignored.
A press that would unlock still works. This stops a lock pressed during
startup from changing the guest's boot state or locking the owner out of the
boot screen. Normal toggling resumes at the guest's first visible frame.

**The light has two owners and they must not fight.** The guest firmware owns
the backlight (it writes the level, and its own screen timeout turns it off).
The front end lights the panel only when the guest cannot: a button press on a
locked, dark screen lights the guest's last frame so the owner can see the
screensaver, and the press is swallowed (with its repeats and release) so the
guest does not dismiss it. The wheel never wakes a locked screen. The wake uses
the guest's brightness setting (never its idle dim) and the guest's own
backlight timeout once learned (5 s until then).

**Brightness belongs to the guest.** The front end stores
`/data/iridium/backlight-level` only when the guest's level settles after the
owner's own key or wheel input, and only after the boot session has settled
(5 s). The guest's boot level, fade steps and its idle dim (OSOS level 3) are
never stored. The front end's last-level state also ignores a drop with no
owner input, so a dark-screen wake, a host menu and a guest restart light the
panel at the guest's brightness setting, never at the dim. The guest's own
Preferences keep brightness and the backlight timer across restarts;
`iridium-profile` never overlays an older profile copy on a newer drive
Preferences or Rockbox config (see STORAGE.md).

On an unlocked guest, any button or wheel input wakes the panel at once and
also goes to the guest, as on a real iPod. The guest's rising backlight level
is applied immediately, with no settle delay. A request to darken that arrives
inside a host wake window is remembered and applied when the window ends; if
the guest is lit, the panel is left to the guest and its own timeout takes
over. A guest start replaces the exported guest-power state with `booting`,
and the runner's screen-off state is a fallback only after the new guest has
lit the panel and the grace has passed, so a stale state from the previous
guest cannot darken the boot screen.

While hold is on, the front end drops every other guest key and wheel input,
lit or dark, and refuses the Quick Menu chord (**Menu + Select**) and the
upscale chord (**Left + Right + Play/Pause**). Power still toggles hold, and
the volume screenshot chord still works. There is no host hold-Menu exit:
outside the chords above, every button press and hold, Menu included, goes to
the guest so the firmware sees it. The Quick Menu's **Advanced > Shut down
iPod** row stops the guest and returns to the selector. Menu + Select opens
the Quick Menu on the boot, restart, stopped and error screens too, so the
owner can reach that row when no guest owns the panel.

**Real iPod Classic check.** The Classic user guide says "Turn on the
backlight: Press any button or use the Click Wheel." It also says the Hold
switch disables the controls. The guest-side rules match that model: with
hold off, a button or wheel press wakes the backlight and reaches the
firmware; with hold on, the runner drops guest input and the guest's own
timeout turns the backlight off. The host adds deliberate divergences. First,
on a real Classic the transflective LCD stays readable with hold on and the
backlight off, so a locked press does nothing; on the Y2 the panel needs the
backlight, so a face-button press on a locked dark screen lights the guest's
locked frame and is swallowed, while the wheel never wakes it. Second, while
hold is on the front end drops every other guest key and wheel input, lit or
dark, so a guest's own policy for locked input is not exercised. Third, the
Y2 power button acting as the Hold switch is a host mapping, not a Classic
control.

**Verification.** Host: `sh firmware/poc/tests/test-emulator-hal.sh` compiles
the real `firmware/poc/podium-emulator.c` with `main` renamed, redirects the
backlight, guest-power, brightness and click paths to temp files, fakes
`CLOCK_MONOTONIC`, and drives synthetic evdev events and a fake I2C wheel
controller through `handle_event()`, `wheel_pad_poll()`, `hal_event()` and
`hal_poll()`. It passes these checks: Power only toggles hold and never
changes the panel or sends Menu; a locked dark button wake uses the last
nonzero brightness and the learned timeout (5 s fallback), applies on the
first `hal_poll` with no settle delay, swallows press/repeat/release, and
darkens on the timeout; locked dark wheel input (step keys and pad touch)
never wakes or reaches the guest; unlocked dark button and wheel input wakes
immediately and reaches the guest; hold blocks lit input; guest hold changes
sync; stale guest-power does not darken a just-lit panel; a new guest start
replaces stale guest-power with `booting` and keeps the boot screen lit;
Power is ignored during startup, after a hidden black frame, with no running
guest and on a stopped guest's screen, and resumes at the first visible
frame; Menu press and hold reaches the guest with no host leave; Menu +
Select opens the Quick Menu once (a stopped guest's screen included) and
swallows the later chord-key releases; Left + Right alone opens nothing;
rising guest backlight levels apply immediately; and a later button press
views the locked screensaver again. The gesture test
`sh firmware/poc/tests/test-overlay-gate.sh` checks that Menu + Select opens
the Quick Menu, Left + Right + Play/Pause toggles upscaling in any key order,
Left + Right alone stays guest navigation, hold refuses both chords, and a
chord begun under the lock cannot complete after unlock.
Device: not verified on this build. The Y2 at Y2_ADDRESS did not answer
ping or SSH on 2026-12-18, so this build was not deployed or tested on the
player. A host run of the real Classic guest (a host build from the current
dirty runner tree; the shipped ARM runner is the live-tested `c5ef5a88...`;
RepriseOS 0.5.5 with lock-screen.rvx) reached its first visible frame with
hold applied at 0 s, at 5 s and unlocked after 1 s; the guest itself starts
with hold on, so the fix keeps the front end from trapping the owner. The ARM
cross-compile and package rebuild are checked in the r7 evidence.

## 6. Open questions

- The Bluetooth and Wi-Fi radios need their firmware blobs on the image;
  whether the current image loads them is not yet verified.
- Whether the bootloader enters the kernel in HYP mode is unknown; the boot
  messages that would say so are pushed out of the kernel log by the trap
  dumps.
- Desktop sync software identifies the device from USB descriptors and the
  disk's device-information files; the exact set it checks for a 5.5G has
  not been verified on the Y2.

## 7. Status of the hardware mapping (2026-11-30)

How each part of the iPod Video reaches Linux now. "Native" means the guest's
own code runs on the Y2's CPU and the device access is answered by one call
into Linux; "modelled" means a register-level model still runs per access.

| iPod part | Now | Linux side |
|---|---|---|
| CPU (ARM7TDMI-class code) | native on the Cortex-A7; only privileged instructions and device accesses trap | — |
| Interrupt masking (irq_disable/restore) | paravirtualised (pv.c), no trap | — |
| Display (BCM2722 / VideoCore surfaces) | modelled protocol; frames in one copy per present (DMA burst) | front end scales to fbdev |
| Audio (I2S + DMA, PP502x) | modelled DMA; PCM to a pipe | ALSA (speaker/headphones) or BlueALSA (Bluetooth), switched by route file |
| Clicker (piezo GPO) | the guest volume is applied to the music first, then the tick is mixed at a fixed level: a 2.5 ms decaying click at 8 of 32767 (0.024% of full scale) on the speaker, a Bluetooth sink and headphones alike; the guest's Clicker mode (Off/Speaker/Headphones/Both) is the only gate, and the level does not follow the music volume on any route | speaker, headphones or Bluetooth |
| Disk (IDE/ATA, DMA) | modelled ATA; sectors from a real block device (microSD partition) | /dev/mmcblk1p2, also the USB disk |
| USB (ARC device controller) | stubbed; disk mode is Linux's own gadget | configfs mass storage with iPod identity |
| Click wheel | modelled serial packets from Y2 key events | evdev (wheel driver, keypad) |
| Battery / PMU (PCF50605) | modelled ADC from Linux battery state | /run/y2/power.json |
| Backlight | event to the front end | sysfs backlight |
| Radio menus | hypercall (semihosting op 0x100) or the Bluetooth note | podium-radio over BlueZ, wpa_supplicant |
| Timers / clock | modelled from host monotonic time | — |

Next candidates for direct hooks, in order of measured cost (profile with
the runner's trap counters during list scrolling): the display present path
(surface copy and scaling), the click-wheel interrupt handler work, the
timer interrupt rate, and the ATA command path (a read becomes one pread).

## 8. Audio path: what is measured (2026-11-30)

No track has played yet, so the sink has never received a sample frame and
the host capture file stays absent. What is established about each stage:

| Stage | Measurement |
|---|---|
| Library on the disk folder | `podium-library <disk> <manifest> /media/sd/Music` reports `27 tracks`, writes `iPod_Control/Music/F00..` and rewrites the iTunesDB; the menu then lists the tracks |
| Guest boot on the disk folder | stalls at the boot splash: 10 frames in 150 s, CPU idle at pc `0x000dee20`, audio 0 KB; `DISK_WRITE=1` does not change it |
| Guest boot on the disk image (the microSD vPod partition) | reaches the main menu in 38 s, 40 frames |
| Importing into the vPod partition from Linux | not possible on the player: `podium-drive mount` accepts only a drive *file*, and this kernel has no loop devices, so the FAT volume inside the partition cannot be mounted here |
| I2S/DAC register traffic | the staging ring is programmed by the guest on boot; the sink reports `audio … KB` whenever the guest runs, but every byte so far is produced with no track decoded |
| Interaction baseline (unchanged) | 20 wheel detents at 0.3 s apart → 21 frames presented, one per detent |

### 8a. Disk backends: only the block device reaches the menu (2026-11-30)

A track cannot play until the library sits on a disk the guest can boot from.
Every file-backed disk was tried, with the media and database in place:

| Attempt | Result |
|---|---|
| disk image of 8 GiB | `runner: open disk: Value too large for defined data type` — the runner is a 32-bit binary and refuses files that large |
| 1.03 GiB image, 16 KB clusters (67,668 clusters, above the FAT32 minimum), 27 tracks + iTunesDB + `Device/SysInfo` | the guest reads the volume (the note hook reports `Bluetooth.txt`, `Search.txt`, …) but boot stalls: 4 frames in 45 s, CPU idle at pc `0x000dee20`, no menu |
| the same image without `AUDIO_OUT` | same stall |
| disk folder with `PODIUM_DISK_MB=2048`, a valid FAT32 cluster count | same stall |
| disk folder with `DISK_WRITE=1` | same stall |
| microSD vPod partition (`/dev/mmcblk1p2`, the boot used every day) | main menu in 38 s, 40 frames |

The stall follows the *storage backend*, not the library, the volume size, the
capture wiring or the write flag: a host-file-backed disk (folder or image)
never reaches the menu, while the block device does. Playback therefore has to
run on the partition that boots, and the 27 tracks have to be written into its
FAT volume. The player offers no way to do that from Linux: it has no loop
devices and no mtools, and `podium-drive mount` accepts only a drive *file*.
The host can reach those bytes only through USB disk mode, which takes the USB
port. Until the file-backed disk path is repaired or the tracks are written
through disk mode, retailOS cannot play a track and the audio sink receives
nothing; the interaction baseline is unaffected (20 detents at 0.3 s apart →
21 frames, one per detent, re-measured after this pass).

### 8b. What the stall is not (2026-11-30, second measurement pass)

Four candidate causes were eliminated on the running player by measurement:

| Candidate | Test | Result |
|---|---|---|
| the library or database content | image built with the same geometry and **no** music, no iTunesDB, no `SysInfo` | stalls identically: 4 frames, no menu |
| cluster size / FAT32 minimum | 1.03 GiB volume with 16 KB clusters (67,668 clusters) and with 32 KB clusters | both stall |
| the data path for image files | read the reader: an image file is opened directly and served by the same `pread` path as the block device (`vdisk_read` only synthesises an MBR/FAT for *folder* disks) | the image path is byte-identical to the working one |
| disk activity at the stall | runner built-in disk log (`DISK_LOG=1`) | the guest issues **no** block reads at all before it stops: it never reaches the point of using the disk |

The last row moves the question earlier in the boot: the guest stops after drive
identification, before its first sector read. With `MMIO_TRACE` on the stalled
boot, the CPU is in a loop that reads the interrupt status (`0x60004000` = 1,
TIMER1 pending), reads the coprocessor status, writes the sleep bit
(`PROC_CTL 0x60007000 = 0x80000000`) and repeats — a wait that is never satisfied,
not a crash. The same firmware on the microSD partition leaves that wait and
reaches the menu, so the difference is in what the drive reports before the
first read (IDENTIFY data and geometry), not in the sectors themselves.

The runner's `IDENTIFY` reply is fixed text plus the sector count taken from the
drive; that count is the one value that differs between the file and the
partition. A file of 2 GiB or more cannot be tried as-is: the 32-bit runtime
fails to open it (`open disk: Value too large for defined data type`), so the
largest comparable image is just under 2 GiB (4,190,000 sectors). That image was
built and being booted when the player dropped off the USB bus; the result is
unknown and the run has to be repeated.

### 8c. The guest's own USB reaches a computer (2026-11-30, third pass)

With PodBox (a Rockbox build) running on the vPod partition, one 60-second
session gave the USB controller to the runtime's bridge. The computer read the
guest's own descriptors and kept the device for the whole session:

| Item | Measurement |
|---|---|
| Host's view | `05ac:1209 Apple, Inc. iPod Video`; manufacturer `PodBox`, product `PodBox media player` |
| Interfaces | Mass Storage (class 8, SCSI) first, then Audio control + two streaming interfaces and HID |
| Host driver | `usb-storage` bound (`scsi host1: usb-storage 7-1.1:1.0`) |
| No disk appeared | the host's `apple_mfi_fastcharge` driver reset the device twice (`reset high-speed USB device number 24`) instead of letting the SCSI scan complete |

This is the first session that stayed enumerated for the full minute; the
earlier Rockbox session stopped answering after about thirty seconds. What is
still missing is a usable block device on the computer, which the host-side
reset loop prevented. To repeat: boot a guest, give the bridge the port, and on
the host unload `apple_mfi_fastcharge` (or add a udev rule that ignores this
Vendor/Product pair) before the session; then check for `/dev/sdX` and copy a
file both ways.

One session did not restore the player: the bridge script's rebind lost the
race with Y2Linux's platform service daemon, which had been paused for the
session and stayed paused, so SSH did not return. The corrected sequence is in
`firmware/poc/podium-usb` (pause the platform daemon while the controller is
changed, retry the bind) and `firmware/poc/bridge-session.sh` (restore from an
EXIT trap); both still have to be deployed.

Wheel accuracy, measured in the same pass: one key from the front end moves the
guest by `WHEEL_UNITS` (8). The stock firmware turns eight units into one list
item, while Rockbox's clickwheel driver divides by four and moved two rows per
click. The front end now sets `WHEEL_UNITS=4` for Rockbox guests and leaves 8
for the stock firmware; measured one click → one row and six clicks → six rows
in PodBox.

The Classic stock shape is one 8-count packet per physical notch. A 24-count
packet also moved the list one row in the 2026-12-12 measurement, but it was
three guest clicks: the list steps once per event, while volume and Coverflow
use the event's magnitude and moved three steps. The 8-count packet was measured
in the real Classic guest and moves the Language list exactly one row per key,
so volume and Coverflow also receive one click. Rockbox keeps its separate
4-count override, which leaves its audio and video wheel behavior unchanged.
