# The HAL contract: what a firmware-neutral hardware layer owes a guest

Status: 2026-12-14. This page is the contract. `HAL-INTEGRATION.md` decides where
a feature enters; this page says what the layer must guarantee for **any** guest,
including one that does not exist yet.

The test of this contract is simple: take a firmware nobody has seen, boot it, and
let it reach its own UI with no patch, no name check and no host-drawn screen. If
the contract below holds, that works. If it does not, no amount of per-firmware
patching will scale.

## 1. The four layers

| Layer | Contains | May know | May not know |
|---|---|---|---|
| **L1 hardware contracts** | registers, bits, timings, packet formats, bus protocols | silicon only | any firmware name, version, address inside a firmware image |
| **L2 device models** | wheel, PMU/RTC, display, audio, ATA, USB, dock | L1 only | guest code addresses |
| **L3 host services** | time, power, disk broker, USB presentation, decoding sinks | L2 interfaces | guest internals |
| **L4 front end** | selector, panel sink, input capture, Quick Menu, settings | L3 interfaces | guest internals |

A dependency that points the other way is a defect. The guest's own RTXC calls,
its scheduler and its drivers stay inside the guest; only **hardware effects**
cross the boundary. That is why the layer is portable across firmwares: it never
models their software.

## 2. Six invariants

1. **No firmware-name branch.** Branch on state, a register value or a protocol
   fact. The one allowed exception is the front end choosing which image to boot.
2. **No address inside a firmware image in L1-L4.** A guest code address may
   appear only in a test, an evidence file or a RE note. If a model needs a guest
   address to work, the model is wrong.
3. **Unmapped reads return reset values, never zero.** Zero is a valid value that
   quietly changes behaviour. Reset values are what the silicon gives.
4. **Every access is accounted for.** A read or write to an unlisted window fails
   the run (`12-coverage.md`). "It booted" is not a proof.
5. **Presentation is the guest's.** The host scales and displays; it never
   authors a menu, a HUD or a scrubber.
6. **Every accelerator names its fallback.** If turning the accelerator off
   changes a frame, a sound or a byte the guest reads, it is not an accelerator.

## 3. Adaptive models, not firmware detection

The same question usually has two or three legitimate hardware answers. A real
device serves all of them at once; that is why unknown firmware works.

| Question | Adaptive answer |
|---|---|
| Which RTC window does the guest read? | serve every plausible window with consistent local time |
| Which byte order for a time value? | store one canonical value, convert per window |
| Which USB FIFO path does the stack use? | serve both, and count which one is used |
| Which wheel scale does the guest expect? | publish position, touch and angle; let the guest divide |
| Which disk geometry does it assume? | report the real volume's geometry and identity |

An adaptive model is not a compatibility hack: each answer is independently
correct for real silicon. The ledger records which path was taken, so a firmware
that only uses one is still measurable (`12-coverage.md` §4).

## 4. The seam ladder

Take the lowest tier that fully works. This is `HAL-INTEGRATION.md` §2, repeated
because it is the rule that keeps the layer proud of itself:

| Tier | Change | Allowed when |
|---|---|---|
| T0 | model the chip | always, and the default |
| T1 | replace a service behind the guest's own interface | the guest already has a stable interface |
| T2 | patch words in the loaded copy | a guest defect the model cannot satisfy |
| T3 | run one guest function natively | hot, exact contract, T0/T1 insufficient |
| T4 | stub a function entry through the virtual CPU | only a whole entry, proven by A/B |

The **reference boot** is the gate: no `HLE`, no `IMAGE_PATCHES`,
`PODIUM_NO_PV=1`. Every feature must pass it. A feature that only works with a
hook is an accelerator, and must say what it accelerates and what the fallback
proves.

## 5. The guest-facing contracts

Each contract has one owner file and one test. A fix lands in the owner, not at
the call site.

| Contract | Owner | Test |
|---|---|---|
| Wheel position, touch, angle, buttons | wheel module + front-end config | `test-wheel-pad`, `test-wheel-direction.sh` |
| Volume and routing | `dev_i2s.c`, `s5l8702.c` output | `test-s5l8702` |
| Clicker | `dev_i2s.c` | `test-s5l8702` |
| Display composition | `s5l8702.c` `disp_compose` | `test-s5l8702` §9b, `tools/panel-shot` |
| USB device model | `dev_dwc2.c` | `test-usb-remap.sh`, `test-usb-in-chunks.c` |
| USB presentation | `usb_bridge*.c`, `podium-usbd` | `test-usb-presentation.sh`, `test-usbd-adopt.sh` |
| Disk and identity | `podium-drive`, `podium-usb`, `vdisk.c` | `test-drive-path.sh`, `test-host-matrix.py` |
| Database | `podium-library`, `sign-db.py` | `test-itunesdb.sh` |
| Time | PMU/RTC model + host time service | `test-s5l8702` time section, Clock screen |
| Power and battery | PMU model | `test-s5l8702`, `test-thermal.sh` |
| Accessory and FM | `dock.c`, `podium-radio.c` | `test-dock.sh` |

## 6. States the layer must define

An unknown firmware will drive the machine into these states. Each must be
defined, observable and recoverable.

| State | Entry | Exit | Observable |
|---|---|---|---|
| Cold boot | reset vector | guest UI | first frame, no panic |
| Warm boot / ROLO | guest jumps to a new image | guest UI | firmware bytes unchanged |
| Guest-initiated power off | PMU write | selector, input alive | selector frame, wheel moves it |
| Sleep / standby | PMU suspend | resume with state | 20 cycles, position preserved |
| Charger attach | VBUS | guest charging screen | bolt icon, gauge agrees |
| USB attach | host reset | guest USB screen, then sync | ready line, host mount |
| USB detach | host or cable | guest usable again | guest answers input within 2 s |
| Charger-only (passthrough off) | toggle | guest stays usable | no "Connected" screen at all |
| Disk full / read error | ATA error | guest error screen | clean refusal, no hang |
| Battery empty | gauge | shutdown | clean power-off, no corruption |
| Malformed media | decoder error | guest skip or message | no crash |

## 7. The extension surface (T0/T1 only)

Enhancements must benefit an unmodified guest, so they live in the HAL:

- host time source (NTP when online) written into the RTC model;
- host Wi-Fi and Bluetooth services behind the guest's own settings rows;
- host media ingest (YouTube, downloads) into the shared library, visible as
  ordinary tracks;
- USB passthrough as a switch, not a firmware change;
- the Quick Menu as an overlay in the front end, gated by the hold switch.

The seam ladder applies to each: an extension may add a row to the guest's menu
only where the guest already has a menu surface, and may never draw the guest's
content. Per `HAL-INTEGRATION.md`, T2-T4 are for defects and speed, not features.

## 8. Portability

- The guest is a 32-bit little-endian ARM with a fixed physical map.
- A host pointer never enters guest memory; machines use guest addresses only.
- A new host adds a CPU backend and a frame sink. It does not fork a machine.
- Service interfaces are plain C and byte buffers; no Linux type in a machine
  header.
- A 64-bit, ARM64, x86 or big-endian host runs the interpreter and must produce
  the same guest image bytes and the same frame bytes.

## 9. Failure policy

1. A wrong hardware answer is a bug in the model. Fix the model.
2. A missing model is a hole. Add it to `09-device-map.md` §14 and fail the run.
3. A guest defect that the model cannot honestly satisfy is a T2 candidate. It
   needs the build key, the all-or-nothing rule and the reference-boot proof.
4. A firmware that needs a name check to work is a contract violation. Find the
   state that actually differs.
5. If a feature cannot pass the reference boot, it is not a HAL feature yet.

## 10. Definition of done for the HAL

- Four firmware families boot unpatched and reach their own UI: retail 2.0.5,
  RepriseOS, Rockbox `ipod6g`, Rockbox `ipodvideo`.
- A firmware that has never been tested boots to its UI, because no model asks
  its name.
- Every ledger in `12-coverage.md` is complete for the reference runs.
- The wheel, time, power, USB toggle and display contracts each hold on two
  firmwares with the same code path.
- `tools/hwmap check` passes; the hole table has no unowned row.
