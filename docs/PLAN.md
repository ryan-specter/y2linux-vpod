# Plan (historical)

> **Superseded.** This is the first phase plan, kept for history. The plan of
> record is [`docs/plan/`](plan/README.md): the mental model, the gated
> implementation plan, the firmware and sync surveys, the validation lab and the
> agent protocol. Read that before this page; where they disagree, `docs/plan/`
> wins.

Sequenced work from "a Linux player with SSH" to "a Y2 that is an iPod Classic
that can do more than an iPod Classic".

Each phase has a **gate**: a measured result that must be true before the next
phase is worth starting.

---

## Phase 0 — Platform and test channel *(this deliverable)*

**Goal:** a flashable Linux system on the Y2 with key-only SSH over USB, and host
tooling that makes the device testable without a monitor, keyboard or serial
adapter.

Deliverables:

- `firmware/build-package.py` — builds an owner-personalised first-install
  package from released images: SP Flash Tool folder and MTKClient script.
- `tools/y2` — bring up the USB network, wait, SSH, push/pull, install the radio
  firmware, collect logs, run diagnostics.
- A package whose data image carries this computer's public key, and a verified
  scatter that writes only BOOTIMG, RECOVERY, ANDROID and USRDATA.

**Gate:** the player boots, `ssh root@10.42.0.1` works, `y2-platform status` and
`y2-platform firmware status` answer, and the helper survives a reboot and a
suspend/resume cycle.

---

## Phase 1 — Guest bring-up on the workstation

**Goal:** the retail iPod Classic OS 2.0.5 boots to its main menu and plays a
track inside a full-system model on the workstation, with the device models we
intend to ship. This is where correctness is cheap to establish: every register access can
be traced, and a crash is a log line, not a brick.

Work:

1. Obtain a decrypted 2.0.5 image (see "Inputs needed").
2. Present the guest as a 7G Rev C device (identity, NOR SysCfg, disk geometry) so
   it selects the 2.0.5 resource set.
3. Fix the boot path: vectors, stacks, timer seeding, SDRAM aliasing, IRQ
   delivery, and the boot-time state the bootloader normally leaves behind.
4. Model the compositor honestly (layer descriptors in DRAM, control bits,
   source-over alpha) and verify the menu, Cover Flow and Now Playing draw.
5. Route audio as designed: decode on the host, feed the guest's own I2S DMA
   model. Confirm the guest's render pump is the only path to sound.
6. Record: time to first frame, frames per second in a list and in Cover Flow,
   audio underruns per minute, CPU cost.

**Gate:** menu navigation and gapless playback for ten minutes in the model, with
the numbers above written down. No host-side shortcuts left in the audio path.

---

## Phase 2 — Native runtime (`podium`) on real hardware

**Goal:** the same guest, same behaviour, running natively on the Y2 — no
instruction-by-instruction interpretation.

Work:

1. Loader: place guest segments at their physical addresses in a reserved
   mapping; rewrite privileged instructions at load; seed boot state; redirect
   the build-time hooks listed in the system model.
2. Virtual CPU: ARMv5 modes, banked registers, exception entry/return, CPSR,
   IRQ/FIQ injection. This is small and fully testable against recorded
   traces.
3. Trap layer: device pages `PROT_NONE`, signal decoder that identifies the
   faulting instruction, applies the access to a device model, resumes. Run-ahead
   after a fault to amortise signal cost.
4. Paravirtual stubs for interrupt masking (the hottest pair of privileged
   accesses).
5. Device models: wheel, compositor/LCD, PMU,
   codec, ATA, DMA, I2S, timer, IRQ.
6. Present path: guest frame → GPU 1.5× upscale → DRM. Double-buffered, vsynced.
7. First performance measurement on the player, with the same metrics as Phase 1.

**Gate:** ≥30 fps in lists and Cover Flow, no audio underrun over ten minutes,
sleep/resume works, battery drain in sleep within 20% of the current Linux
firmware. If the gate fails, the fallback is a hybrid: run the guest's UI code
natively and take over the compositor entirely (drop the guest's display path),
which trades authenticity for frame rate on the heaviest screens only.

---

## Phase 3 — Make it a usable player

**Goal:** the things a person notices in the first hour.

- Media indexer: SQLite `iTunesDB`, artwork at panel resolution, play counts and
  ratings written back; SD card support.
- Formats: everything the guest supports, plus additional containers/codecs
  through the decode hook.
- USB: MTP with the internal volume and SD card; disk mode where practical.
- Cover Flow with real covers, at 480×360.
- Sleep, charging screens, battery icon, clock and time zone.
- Recovery: signed update packages, rollback, "restore previous system" — reuse
  the platform machinery.

**Gate:** a week of daily listening with no crash, no lost play count, no
corrupted database.

---

## Phase 4 — Hardware bridges (what the iPod never had)

Order matters: each bridge reuses the same mailbox ABI.

1. **FM**: guest tuner model → connectivity block FM receiver; RDS and seek work.
2. **Bluetooth**: injected menu (scan/pair/connect/forget) → BlueZ; audio tees to
   the headset; reconnect after sleep.
3. **Wi-Fi**: injected menu (scan/join/forget/status) → platform Wi-Fi service.
4. **Settings extensions**: clock/time zone sync, software update inside the
   guest's Settings menu.
5. **Full-screen apps**: cooperative display handover for video/YouTube, with
   wheel and buttons forwarded.

**Gate:** each feature is usable entirely from the guest's UI, survives sleep, and
leaves the stock iPod experience intact when unused.

---

## Phase 5 — Extensions

- Package format and signature (section 9 of the system model).
- Load-time overlay application; no in-place image rewriting.
- Hook ABI v1: `menu.register`, `nowplaying.overlay`, `audio.post`,
  `format.decode`, `service.call`.
- A "Tweaks" screen in Settings: installed packages, toggles, install from file.
- Two example packages to prove the ABI: a scrobbling plugin and an audio
  crossfeed plugin.

**Gate:** a third party can write a package against the documented ABI without
touching our source.

---

## Phase 6 — Distribution

- One-command package build for both SP Flash Tool and MTKClient.
- Reproducible inputs, signed manifests, SHA-256 inventory.
- Installer that keeps the owner's data, and a documented path back to stock.
- Recovery image that can reinstall or roll back without a computer.
- Release notes and a support bundle (logs with personal data removed).

---

## Inputs needed from the owner

| Input | Why | When |
| --- | --- | --- |
| Physical Y2 (board `eastaeon82_wet_kk`, 7.8 GB) | Flashing and every hardware measurement | Phase 0 gate |
| A Classic 6G or 7G (any revision) for one decryption session | The 2.0.5 image is AES-encrypted with a per-silicon key; only the device itself can decrypt it | Phase 1 |
| Owner's stock Y2 `system.img` | Radio firmware (Wi-Fi/Bluetooth/FM/modem), installed on-device | Phase 0, optional until Wi-Fi is needed |
| Decision on distribution | Whether packages are ever published, and under what licence | Phase 6 |

Nothing in Phase 0 depends on the Classic. That is deliberate: the platform, the
test channel and the packaging are useful on their own, and every later phase
is measured on them.

---

## Standing risks

| Risk | Mitigation |
| --- | --- |
| Firmware cannot be decrypted without hardware | Keep Phase 0–2 independent; the runtime is developed against an open firmware first, then swapped |
| Native execution too slow on this SoC | Measure in Phase 1, decide in Phase 2; fallback is UI-native/compositor-own |
| Guest UI internals resist menu injection | Bridge panel first (small, native), native controllers later |
| Radio firmware versions differ per device | Verify file by file, fail closed, keep the stock image |
| Panel variant mismatch | Test both panel controllers before release |
| Legal exposure from Apple code | Never distribute firmware; user supplies it locally; no decrypted image in any artifact |
