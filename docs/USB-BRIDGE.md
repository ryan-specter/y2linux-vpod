# One hardware contract, and USB the guest owns

This document records what the compatibility layer has to provide so that both
supported guests — the retail iPod firmware and Rockbox — run on the same code
path, how USB presentation is meant to work, and what has actually been
measured. Measurements are from the Y2 (Cortex-A7, 4 cores, Linux 6.18.56,
480x360 32 bpp panel, `musb-hdrc` UDC) on 2026-11-29.

## 1. One layer, not one per guest

Both guests are machine code for the same silicon: PP5022 cores, the same power
management unit on I2C, the same ATA controller, the same LCD controller, the
same click-wheel. A model written for one is a model of the hardware, not of a
product. The same PMU, GPIO, IDE, LCD and timer models boot the retail firmware
to its menu and Rockbox 4.0 to its menu with no guest-specific branch.

The rule this document defends:

- A device model implements the chip, from the register level up.
- Nothing in the layer may test which guest is running.
- Where a guest needs behaviour the chip would not do by itself (a battery that
  changes, a disk that is a file), the model reads the *host* as its input, so
  every guest sees the same truth.

The power hook follows that rule. `power_tick()` in `dev_i2c.c` reads the
kernel's battery (`/sys/class/power_supply/BAT0`, voltage and charger status)
and answers the guest's PMU ADC reads from it. Measured on the device:

```
host BAT0: 4074 mV, Charging
runner:    power: host battery 4086 mV, charging -> adc 696
```

Rockbox's status bar shows a full battery with its charging bolt, where before
the hook it showed a fixed 71 % and no charger.

## 2. How the guest's USB has to work

The iPod's port is a device controller that the running firmware programs: the
firmware supplies descriptors and runs its own protocol on the endpoints. Disk
mode, syncing, and accessory traffic are three uses of that controller, not
three features of the hardware. The layer must therefore let the guest be the
USB device and put that device on the real wire:

```
guest firmware --(USB registers)--> controller model --> bridge --> UDC --> host
```

The bridge must not understand the protocol. It forwards endpoint traffic, so
the guest's own storage stack speaks SCSI/BOT to the computer and the layer has
no second implementation to keep in step.

## 3. What the trace actually showed

The runtime's MMIO trace is enabled with `MMIO_TRACE` and writes
`$RUNNER_TMP/mmio-trace.log`. It had never produced a file for two reasons found
this session:

1. The front end sets `RUNNER_TMP` to `<run dir>/<guest>/` (for example
   `/data/podium/run/rockbox/`), which did not exist. `fopen` failed and the
   tracer disables itself silently — no error anywhere.
2. `MMIO_TRACE` was absent from the runner's environment when the session was
   started through the service script; it must be exported before the front end
   starts so the runner inherits it.

With the directory created and the variable exported, a real trace of Rockbox
with USB power present lands: 22,134 lines, 23 distinct device addresses.

| Page | Accesses | What it is |
|---|---|---|
| `0x60001000` | 10,347 | timers |
| `0x60000000` | 9,809 | GPIO |
| `0x60007000` | 5,645 | clock / power |
| `0x6000d000` | 2,025 | GPIO bank |
| `0x7000c000` | 1,242 | **click-wheel / keypad page** (`DEVREG_WHEEL`, I2C window at its first 256 bytes) |
| `0x60004000` | 947 | interrupt controller |

Two facts correct earlier assumptions:

- `0x7000c000` is the wheel/keypad block, not USB. Its registers behave as a
  register file (`0x7000c000` is written `0x02`, `0x20`, `0x80`, `0xa0` and read
  back the same values; `0x7000c004` takes `0x10`/`0x11` as an endpoint or
  device select; `0x7000c00c` reads back key data such as `0xaa`).
- **No USB controller registers are accessed at all.** A run with USB power
  present and one without it touch exactly the same 23 addresses: the
  difference between the two address sets is empty.

Consequently Rockbox reaches its UI with USB power present — `presents 5` to
`presents 10` across runs — and the earlier observation of it blocking at
`pc=0x03e917e0` with `presents 0` did not reproduce on this build; it came from
a session whose snapshot and trace state were not what they appeared to be. No
`dev_usb.c` was written, because the trace contained no USB accesses to model:
writing one from memory of the chip would be invention, and the evidence says
the guest does not reach that path in this configuration.

## 4. What the kernel can and cannot do for the host side

Measured on the device:

- `configfs` is mounted and `libcomposite` is built in: `/sys/kernel/config/
  usb_gadget/y2` exists with `idVendor 0x0525 idProduct 0xa4aa`, one
  configuration `c.1`, and functions `ecm.usb0` (the debug network link this
  work is done over) and `ffs.mtp`.
- The UDC is `musb-hdrc.4.auto`, bound to that gadget.
- **There is no mass-storage function**: `mkdir .../functions/ms` returns
  `EINVAL`, `usb_f_mass_storage` and `g_mass_storage` are not in
  `/lib/modules/6.18.56-y2linux…`, and `modprobe` fails for both. A
  file-backed block gadget is therefore impossible through configfs on this
  kernel.
- The only general gadget mechanism present is **FunctionFS** (`ffs.mtp` is a
  live instance, mounted at `/dev/ffs-mtp`).

So host-visible storage needs a userspace FunctionFS gadget: a daemon that
takes the UDC's endpoints, presents a mass-storage interface with descriptors
of its choosing, and moves endpoint data. That is a large piece of work and it
has one hard precondition on this board: **it must take the UDC away from the
`y2` gadget**, i.e. away from the ECM link that carries the only remote console.
Any attempt loses the session until the cable is replugged or the gadget is
restored.

## 5. The procedure for the host-side test (needs the owner)

Because the test costs the console, it is not attempted unattended. On a
console the owner controls:

```sh
# 1. stop the console link's gadget and park the UDC
echo "" > /sys/kernel/config/usb_gadget/y2/UDC

# 2. build a gadget that carries the storage function (FunctionFS)
mkdir -p /sys/kernel/config/usb_gadget/ipod
cd /sys/kernel/config/usb_gadget/ipod
echo 0x05ac > idVendor      # the vendor the guest's descriptors use
echo 0x1262 > idProduct
mkdir -p strings/0x409 configs/c.1/strings/0x409
echo "iPod" > strings/0x409/product
mkdir functions/ffs.ums
ln -s functions/ffs.ums configs/c.1/
mount -t functionfs ums /dev/ffs-ums
# 3. start the bridge daemon, then attach
echo musb-hdrc.4.auto > UDC
```

The daemon must be running and its endpoint file descriptors open before `UDC`
is written, or enumeration stalls. To restore the console, `echo "" > UDC` on
the `ipod` gadget, rebind `y2`, or replug the cable.

That daemon now exists (`usb_bridge.c`, driven by `podium-usbd`), so the
host-visible path is implemented through raw-gadget rather than the kernel's
own functionfs mass-storage function. The next section records the first
native Mac mount and write.

## 6. The disk-mode restart loop, and what fixed it

Connecting the player to a computer that keeps the drive mounted (Finder,
Windows Explorer, iTunes) made the vPod restart in a loop. The daemon's log
showed the cycle plainly:

```
computer connected: disk mode (ipod) on /dev/mmcblk1p2
podium-usb: /dev/mmcblk1p2 is on USB as a disk
leaving disk mode (ipod)
podium-drive: no drive
drive check reported problems
podium-usb: disk removed; the iPod system is starting
computer connected: disk mode (ipod) on /dev/mmcblk1p2
```

Two faults made it self-sustaining:

- Leaving disk mode unbinds and rebinds the gadget, and while it is unbound the
  controller reports `not attached`. The daemon took that as "the cable is
  out", cleared its after-eject guard, saw the computer again two polls later
  and re-entered disk mode — stopping the guest it had just started. It now
  waits until the gadget has been bound again before counting `not attached` as
  a real unplug, and needs three such polls.
- `podium-drive check` tested the drive *file* even when the drive is the card's
  vPod partition, so every leave logged `no drive` and reported a problem. It
  now resolves the drive the same way `podium-drive path` does and checks a
  partition directly (`fsck.vfat`), reporting nothing it cannot examine.

One test rule follows from the same area: eject the disk with the SCSI `eject`
command (or the desktop's Eject), never with a USB port power-off. The latter
switches the host port off, and this board does not re-power it on its own.

## 7. A mounted Mac, and the command-block race

The bridge now carries a real macOS mount of the running guest's disk. Two
failures had to be fixed after enumeration:

- The host's `GET_MAX_LUN` was answered by the bridge after a timeout, but the
guest's own answer was still in flight. A late guest answer is discarded by
request serial, so it cannot be sent as the answer to the next control request.
The host still gets `0` even when the guest never answers, which is what lets
macOS start its mass-storage driver.
- Bulk-Only alternates a 31-byte command block with a data phase whose length
the guest announces with its TD. A command block that arrived while the guest
was moving between phases could be handed to a 512-byte data TD: the guest saw
31 bytes of a 512-byte phase and answered with a status-1 CSW (residue 481),
and macOS removed the disk. The fix is not to drop by TD length: the guest
posts its TDs in protocol order, so the oldest queued host packet is delivered
to the oldest TD and a short packet is reported when their lengths differ. A
31-byte CBW can legitimately complete a 16 KiB TD as a short transfer, and the
following data stays queued for the guest's next TD. A bus reset clears both
queues, so an unprimed command block cannot resurface in the next session. The
bridge also logs a failed CSW (`SCSI CSW status ...`) so a guest that refuses a
command is visible in the log rather than looking like a dead cable.

A cable-out is a transfer teardown, not only a port bit. The guest can be
between a command block and its data phase when the computer goes away; if the
controller leaves `USBSTS.INT`, the endpoint-complete bits, `SETUPSTAT`,
`EPSTATUS` or an armed TD behind, retailOS's USB task spins on the
level-triggered IRQ with interrupts masked. It then stays on its "Do not
disconnect" screen, uses a whole core and heats the board (observed at 93% CPU,
70 C and ~64k IRQs/s). `arc_disconnect()` drops PORTSC, clears those status
registers and both transfer queues, and leaves only the B-session-end status
for the guest's unplug handler. The host test covers an armed IN pipe, an
armed OUT pipe, a queued command block and a clean reconnect.

When the guest's USB still refuses the host's disk commands, `podium-usbd`
switches once to Linux's disk mode with the guest's identity instead of leaving
the computer in a reset loop. The fallback pauses the platform's gadget daemon
while `podium-usb` applies the iPod ids and strings; without that pause the
daemon rebinds `Y2Linux / Y2` between the unlink and the bind, and the computer
sees a network device with no disk. Ejecting the volume leaves disk mode, cold
boots the guest, and gives the port back to its USB stack.

Verified on 2026-12-04 with a Mac, through the retail guest's own SCSI path:
`diskutil list` showed `Apple_partition_scheme`, `Apple_MDFW` and
`Apple_HFS IPOD` on `disk5`; after `fsck_hfs` reported the volume OK,
`diskutil mount disk5s3` gave `/Volumes/IPOD` (96 GiB free), a 19-byte file
written under `Import/` read back with the same bytes
(`md5 5a3387113226f7671bf1c548efd0edaf`), and `diskutil eject disk5` reported
the disk ejected. The Y2's Wi-Fi stopped answering during the repair, so the
on-player copy was not re-read over SSH. The earlier 2026-12-03 test used the
Linux fallback's `FDisk_partition_scheme` / `DOS_FAT_32 IPOD` and `disk5s2`;
that remains a separate path, not the native result.

### A CSW from before a bus reset

A firmware that is in the middle of a command when the computer resets the bus
still finishes it and queues the CSW. Sent later, that CSW became the answer
to the computer's first command of the next session: TEST UNIT READY got a CSW
carrying the interrupted READ's tag and residue (`SCSI CSW status 1, residue
24576` right after `to guest: bus reset`). macOS treats that as a phase error
and recovers with another reset, the next command fails the same way, and the
log fills with EP 0x82 stall/timeout errors and resets every one or two
seconds; the guest's stall attempts then meet a busy endpoint (`usb_ep_set_halt
returned -11` in the kernel log). The controller model now treats the device
as unconfigured from a bus reset until the next SET_CONFIGURATION: IN data the
guest queues in that window completes to the guest and is logged as `IN 0x82:
N bytes queued before SET_CONFIGURATION; dropped`, never sent.
`test-usb-in-chunks` (`run_csw_after_reset`) covers it.

### Short data, then a stall

A device that has less to send than the computer asked for sends what it has,
stalls bulk-IN, and sends the CSW once the computer clears the halt. The Apple
identity pages always end this way: 252 bytes for an allocation of 255. The
guest's data and its stall reach the bridge one after the other, but the data
is still in flight on the Y2's controller (the endpoint worker's synchronous
write, or the FIFO) when the stall arrives, and musb refuses a halt on a busy
endpoint (`-EAGAIN`). The halt was then never set, the guest never got the
clear it waits for before its CSW, and the computer timed out on every page.
`usb_bridge_ep_stall()` now waits, up to 250 ms, for the endpoint's queued
write to finish and retries `-EAGAIN` before setting the halt, so the order on
the wire is data, stall, CSW, as on a real iPod.

The bridge logs the identity read page by page (`CBW INQUIRY evpd 1 page
0xNN`, `INQUIRY page 0xNN: the guest answered N bytes (header)`, `CSW status S
residue R`) and keeps the payloads of pages `0xC2` onward, joined in page
order, as `/run/podium/checkpoint-guest.xml`, so the identity the guest gave a
computer can be compared with SysInfo and the USB serial (see USB-SYNC.md).

## 8. Status

| Piece | State |
|---|---|
| Shared PMU/I2C/GPIO/IDE/LCD/timer models | working; both guests boot through them |
| Battery and charger from the host | done; verified on the device |
| Auto-start boots the remembered system | done |
| `dev_arc.c` controller model | written: queue heads, transfer descriptors, priming, setup, reset, cable pin |
| `usb_bridge.c` host bridge | written on `/dev/raw-gadget`; takes the UDC when `/run/podium-usb-bridge` exists |
| Runner wiring | the USB page decodes to `arc_access`; `usb_bridge_poll()` runs in housekeeping |
| On-device enumeration | live 2026-12-04: a Mac enumerated the retail guest's APM and mounted, wrote and ejected its HFS+ volume; the Y2's Wi-Fi listener dropped during the host repair |
| Disk-mode presentation | working on the vPod partition; restart loop fixed (section 6) |
| Guest's own USB stack on the port | mounted on macOS on 2026-12-04: `diskutil mount disk5s3` gave `/Volumes/IPOD`, a small write/readback passed, and `diskutil eject disk5` ejected the disk. The same runner (md5 `7a15...`) enumerated again after a power cycle and served INQUIRY, TEST UNIT READY, READ CAPACITY, a one-block READ(10) and MODE SENSE, then the cable dropped. Cable-out now tears down the guest's USB status and transfers (`arc_disconnect`), and the guest runs under the 1.04 GHz thermal ceiling. A Finder/iTunes database sync, a large write and a real host mount after the change are still unverified |
| The iPod's second configuration | the guest presents it itself (149 bytes: audio control, audio streaming with the isochronous endpoint in alternate setting 1, and HID). The bridge reserves every endpoint number an alternate setting declares before it assigns any, so the HID pipe cannot be given `0x81` and hand a host two endpoints at one address; an interface the controller cannot serve is dropped rather than shipped malformed (host-tested) |
| Apple's identity channels | the guest's own SCSI EVPD pages (`0xC0`, `0xC2`+) and Apple's vendor read (`0x40`, `wValue` 2, 4 KiB chunks) are forwarded to the guest and logged with the chunk and length; the charging form of `0x40` is acknowledged by the bridge |
| A host on the port vs the simulated accessory | the FM remote is withdrawn and the connector's detect contact opens while a host is on the guest's USB port; it returns when the host leaves (host-tested) |
| Port ownership while a guest runs | the guest keeps the port until it exits: no fault path stops it to hand the computer Linux's disk. `/data/podium/usb-linux-disk` and the Quick Menu row are the only deliberate handovers |
| Port ownership (one owner, guest exclusive) | `podium-port`, host-tested |
| Interfaces the controller cannot serve | dropped whole, header rewritten, host-tested |

## 9. Open questions

- Whether the guest's USB stack initialises against the model without a real
  cable event first. The model raises the connect pin and `PORTSC`/`USBSTS`
  together, which is what the guest's own initialisation expects, but only a
  run with the UDC in hand answers it.
- How the guest's disk mode and Linux's disk mode should hand over. While a
  guest owns the port, its own SCSI implementation serves the disk; the
  Linux-side mass-storage function must stay out of the same partition.
- Whether the UDC can be handed back and forth without a re-enumeration the
  host cannot recover from. Only a watched test answers that.
