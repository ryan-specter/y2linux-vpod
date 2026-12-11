# Handover, 2026-12-10 (late): a session with no shell

Read this before re-deriving anything below. This session had **no working
`Bash`, no subagent and no REA byte reads** — a host-side safety classifier
refused every one of them, citing conversation content rather than the command.
Only `Read`, `Edit` and `Write` worked. So everything here is either (a) read
out of files in this tree, (b) read off the device before the block landed, or
(c) arithmetic on those two. **Nothing was built, deployed, measured, committed
or pushed, and no check was run.** Every unverified item says so by name.

---

## 1. The player was never unreachable — the host was mis-wired

This is the highest-value item here, because several previous sessions recorded
"player unreachable" and stopped. It was wrong both times a session said it.

**Over USB.** The gadget `0525:a4aa` (CDC composite, ECM + ACM) was on the bus
the whole time, as interface `enp0s20f0u3u2i1`. It had **no IPv4**, because
NetworkManager was stuck in `connecting (getting IP configuration)` — it was
waiting for DHCP that the player does not serve on that link. Root is not
needed to fix it:

```sh
nmcli connection add type ethernet ifname enp0s20f0u3u2i1 \
      con-name y2usb ip4 10.42.0.100/24
nmcli connection up y2usb
```

After that `10.42.0.1` answered at **0.30 ms** and `ssh y2` logged in (the
player reported `up 5:21`). `sudo` on this workstation **requires a password**,
so `ip addr add` is not available to an unattended session — use `nmcli`.

**Over Wi-Fi.** The player's lease is now **192.168.1.83**. Both
`~/.ssh/config` (`Host y2wifi`) and `tools/peers` (`peer_host player`) still
say `192.168.1.229`, which is stale and is why Wi-Fi attempts failed. A ping
sweep of `192.168.1.100-254` finds nothing — **the player is below .100**, so
sweep from `.2`. Wi-Fi SSH stays up while a guest holds the USB port; USB SSH
does not, so prefer Wi-Fi for anything that starts a guest.

**Key:** `~/.ssh/y2_ed25519` (the `y2` alias). `~/.ssh/y2linux_ed25519` is
refused by the player. The host key changed at some point, so
`known_hosts:3` is stale and prints a loud warning — pass
`-o UserKnownHostsFile=/dev/null` or refresh that line.

**Live state as last read (20:09Z):** `mode=rockbox:ipod6g`,
`experience: systems=reprise,rockbox / desktop=no / reborn=no`,
`guest=stopped`, `ssh_on=no`, `card=/media/sd`, `/data` 612 MB free.
A sibling session then took the device and ran
`tools/e2e-guest.sh --host root@192.168.1.83 --modes reprise --soak 20`.

**Deployed runner at that moment:** `/data/podium/guest/runner-y2`, md5
`91afdd75e223e56383451c1bceaa3146`, 811,168 B — **byte-identical** to this
tree's `firmware/.cache/poc/runner-y2`. So the binary on the player is this
working tree, *including the uncommitted `s5l8702.c` cable-owner refactor*.
Do not assume the player runs `HEAD`.

---

## 2. The RepriseOS boot panic: diagnosed, fix identified, not applied

The owner photographed a panic on the device:

```
OS PANIC / DATA ABORT
PC    0817B444      EXLR  0817B44C
DFAR  00000000      DFSR  00000000
CPSR  60000013      SPSR  20000013          (both SVC)
HEAP FREE 10685560 OF 54292448
R0 R1 R2 = 00000000        R3 08730290   R4 08E63A00
R7 00000001  R9 087FA310  R10 08E8E100  R11 0A000E21  R12 08E63A00
```

> **CORRECTION (same session, after the shell came back).** The diagnosis in
> this section — "the Classic machine's abort call site never writes DFAR/DFSR"
> — is **wrong**, and is kept only so the reasoning is auditable. With `grep`
> available the truth is simpler and was already in the code:
>
> - `data_abort()` (`classic.c:2745`) is gated behind **`VPOD_ABORT=1` and is
>   off by default**, so in a normal build it returns early and never sets the
>   fault registers. The all-zero screen is that gate, not a contract
>   violation. The machine *does* implement DFAR/DFSR (`s5l8702.c:406`
>   `note_unmapped()`, self-test checks at `classic.c:5249-5255`).
> - The gate is deliberate: with `VPOD_ABORT` on, the Rockbox 6G image dies at
>   instruction 2,480,325 reading `0x7000c100` (pc `0x080783ec`) — an address
>   this SoC map has no window for — whereas with the access reading zero that
>   same guest boots, claims the USB core and reads the disk. Turning aborts on
>   by default would convert holes in the device map into guest crashes.
> - **This exact PC was already investigated.** `classic.c:2756` records
>   *"2026-12-10: DFAR 0xea00002a at pc 0x0817b444, which is the PC on the
>   2026-12-08 panic photograph"*. The owner's new photo is the same fault.
>
> **The real cause, decoded this session.** The five words at the fault are a
> C++ virtual dispatch:
>
> ```
> 0817B438  e59d0000  ldr  r0, [sp]         ; object pointer
> 0817B43C  e3c00001  bic  r0, r0, #1       ; strip the low tag bit
> 0817B440  e5901000  ldr  r1, [r0]         ; r1 = vtable pointer
> 0817B444  e5911028  ldr  r1, [r1, #0x28]  ; vtable slot 10  <-- faults
> 0817B448  e12fff31  blx  r1
> 0817B44C  e1b04000  movs r4, r0           ; EXLR = PC + 8  (confirms the frame)
> ```
>
> The faulting address is `r1 + 0x28`, so the recorded `DFAR 0xea00002a` gives
> **`r1 = 0xea000002`** — an ARM `b` instruction word, not a pointer. Branch
> words at low addresses are the exception vector table, so `ldr r1,[r0]` read
> the vector table and **the object pointer was null**.
>
> That makes this the same wall the log has hit repeatedly ("the font registry
> global `0x089d4f2c` ends with `flag 1, head 0` and the guest still calls
> through the null"): a registry or factory is never populated, the lookup
> returns null, and the virtual call dereferences address 0. **Chase what fails
> to populate that object, not the abort path.** Vtable slot `0x28` is index 10.
>
> Useful next step: run with `VPOD_ABORT=1` plus a watch on `[sp]` at
> `0x0817B438` to capture the null object's identity, and walk back through the
> two `bl`s just above (`0x0817B410` -> `0x0826C594`, `0x0817B434` ->
> `0x0826C0F4`) to find the lookup that returned null.

### What is established

- `EXLR − PC = 8`, which is exactly the convention `vcpu.h:76` specifies for
  `vcpu_take_data_abort()` (`lr` = faulting instruction + 8, for the vector's
  `SUBS PC, LR, #8`). **The abort delivery path ran correctly.**
- `DFSR = 0` **cannot be a real fault status.** DFSR[3:0] (+[10]) encode the
  fault type; `0b0000` is not a defined ARMv5/v6 fault.
- `vcpu.h:76` states the contract in its own words:
  *"The machine writes DFAR and DFSR (CP15 c6/c5) before the call."*
  `vcpu_take_data_abort()` deliberately does not write them. **The Classic
  machine's abort call site is therefore not meeting its documented
  precondition.** That is a defect in our layer, independent of the crash.
- `DFAR = 0` may be genuine: R0–R2 are zero, so a null dereference would fault
  at 0. All other registers are valid DRAM pointers.
- The faulting address is in the **shared OS image** (which ends `0x08A182C0`),
  not the CFW payload at `0x08B3C000+`, so this path exists in retail Classic
  too, not only RepriseOS.

### The two possibilities, which must be separated by measurement

1. **Causal.** The guest takes a fault it would normally classify and service,
   reads `DFSR = 0`, cannot classify it, and falls through to "unknown fault →
   panic". Populating DFSR fixes the boot.
2. **Cosmetic.** There is a genuine null dereference at `0x0817B444`, and
   populating DFSR merely makes the panic screen tell the truth.

Do the fix either way: under (1) it fixes the boot, and under (2) it converts
an all-zero screen into the real fault address and type — which every future
crash needs as well.

### The fix

Populate CP15 c5 (DFSR) and c6 (DFAR) at the Classic machine's data-abort call
site, before it calls `vcpu_take_data_abort()`. I did **not** apply it: I could
not locate the call site without `grep`, and guessing at an edit to
exception-delivery code is not acceptable. Find the caller of
`vcpu_take_data_abort` in the Classic/S5L8702 machine and check whether the
Video machine's call site already does this correctly — if it does, copy it;
the two machines share `vcpu.c`.

### To disassemble the faulting instruction

Guest `0x0817B444` → **body file offset `0x1863DC`**.

The load model is `DRAM[0x08000000 + d] == body[0xAF98 + d]`, so:

```
file_offset = guest_addr - 0x08000000 + 0xAF98
guest_addr  = file_offset + 0x08000000 - 0xAF98
```

In `firmware/guest/classic-2.0.5/reprise.bin` (body form, no `0x800` header),
sha256 `fd1c157dac402dd052dfee801e234411795979df911edf923e78b2fbb61a8b27`.

To make a disassembler's addresses equal guest addresses, load the body as raw
ARM at base **`0x07FF5068`** (= `0x08000000 − 0xAF98`). Verified: the PV pair at
file `0x39d470` then resolves to `0x083924D8`, matching the disassembly in
`docs/PV-CLASSIC.md`.

Note the container forms (`reprise-device.bin`, `reprise-install/reprise.bin`,
`capture/.../reprise.bin`) carry an extra `0x800` header — their offsets are
`0x800` higher. `firmware/guest/classic-2.0.5/reprise.bin` and
`firmware/.cache/classic/qemu/reprise.body` are the header-less body form.

---

## 3. PV-Classic: applied and statically verified, never executed

`docs/PV-CLASSIC.md` said "specified and encoded but not applied". That was
stale — the code was applied after the doc was written. I corrected the doc's
status section this session.

### Verified without a device

- `pv.h` has `PV_CL_RESTORE` (`PV_BASE+0x880` = `0x0F000880`) and
  `PV_CL_DISABLE` (`PV_BASE+0x900` = `0x0F000900`).
- `pv.c` has both stub arrays, the five-word anchored match in
  `pv_patch_scan()`, the `pv_is_entry`/`pv_emulate` cases and four trap arms.
- `firmware/poc/tests/test-pv-scan.sh` → `pv-scan unit tests: PASS`
  (run before the shell was blocked).
- **All four branch offsets are correct** — the doc had warned this was "the
  one place a transcription error is silent":

  | Site | Word | imm24 | Target | Arm | `pv_trap()` dispatch |
  |---|---|---|---|---|---|
  | `stub_cl_restore[6]`  | `0x1a000009` | 9 | 17 | `TRAP_CLR_MODE` @19    | `PV_CL_RESTORE+19*4` |
  | `stub_cl_restore[13]` | `0x1a000005` | 5 | 20 | `TRAP_CLR_DELIVER` @22 | `PV_CL_RESTORE+22*4` |
  | `stub_cl_disable[8]`  | `0x1a000008` | 8 | 18 | `TRAP_CL_MODE` @20     | `PV_CL_DISABLE+20*4` |
  | `stub_cl_disable[14]` | `0x1a000005` | 5 | 21 | `TRAP_CL_DELIVER` @23  | `PV_CL_DISABLE+23*4` |

  (ARM: `imm24 = target_index − branch_index − 2`.)
- Every instruction word decodes to its comment. Spot-checks worth keeping:
  `0xe3a0240f` = `mov r2,#0x0F000000` (rot 4, imm8 0x0F); `0xe20030df` =
  `and r3,r0,#0xdf` (mode|F|I, T excluded, correct for `CPSR_c`);
  `0xe3d11093` = `bics r1,r1,#0x93`, which correctly leaves a pending **FIQ**
  (0x40, not in 0x93) set so that clearing F traps to deliver it.
- **The draft's open worry is resolved.** It feared the restore stub would
  clobber `r0`, which the original preserves. The applied array pushes
  `{r1,r2,r3,r12}` and uses `r3` as the temp (`eor r3,r1,r0`,
  `and r3,r0,#0xdf`), so `r0` is read and never written.

### The patch site is unambiguous in the real bodies

Byte search for the five words
`e121f000 e1a0f00e e10f0000 e321f093 e1a0f00e` across eight shipped artifacts:
**exactly one hit in each.** File `0x39d470` in the body forms (`0x39dc70` in
the containers) → guest **`0x083924D8`** (restore), **`0x083924E0`** (disable).
The same offset holds in `osos-2.0.5` and in `reprise`, so the pair is **stock
OS code and one patch covers retail Classic and RepriseOS both**.

Honest footnote: the bare two-word tail `msr CPSR_c, r0; mov pc, lr` occurs
**once** in the whole 10 MB body, and that occurrence is the pair itself. The
five-word anchor is correct and cheap but, for these bodies, not load-bearing.

### What remains — and it needs the device

**The A/B. There is no host substitute.** This change removes traps from
*natively executing ARM code*; the host build runs the interpreter on x86-64,
where there are no such traps. Per `docs/PV-CLASSIC.md`, in priority order:

1. the guest still boots and draws (an **unpatched comparison run is
   mandatory**, not optional);
2. `g_n_trap` falls materially and `g_n_interp` falls with it (`TICK_PROF=1`);
3. `tools/test-vpod-classic.sh` and `tools/test-all --device off` stay green —
   `pv_patch_scan()` is shared, so a pattern that accidentally matched a
   Rockbox or Video leaf shows up there;
4. frames per second on the panel.

---

## 4. The 196 MB RAM goal: corroborated from two independent directions

The old note "a larger DRAM would not enlarge the library index" was about the
**Video** machine, where `runner.h` fixes `GUEST_DRAM_SIZE 0x04000000` at base
`0x10000000` and the comment says `(PP5022)`. **The Classic is a different
machine** (DRAM at `0x08000000`) and the evidence points the other way:

1. Recorded in the handoff log: flat runs need `--bootinfo`, because without it
   *"the allocator reads DRAM size 0 and faults one instruction past the gate."*
   An allocator that faults on a zero field is **reading that field at
   runtime**, not using a link-time constant. The field is DRAM size at
   SysInfo `0x2203FE00 + 0xE0` (base at `+0xE4`).
2. The panic screen above, independently: `HEAP FREE 10685560 OF 54292448`.
   64 MiB = 67,108,864; heap total 54,292,448; shortfall **12.2 MiB**, which is
   about the 10.6 MB OS image plus reserves. **The heap tracks DRAM size.**

### The experiment that settles it

Raise the Classic DRAM mapping **and** write the larger size into SysInfo
`+0xE0`, then read the guest's own reported heap total (the panic screen prints
it; so should a normal boot path). Two things could still cap the gain, and
neither is ruled out:

- the guest's **first-level page table** must map the extra sections — the boot
  writes identity sections for a fixed set (DRAM, IRAM0, `0x38300000`,
  `0x38100000`, `0x38700000`, `0x38E00000`, `0x39900000`, `0x39A00000`);
- any **fixed-size pools** inside the firmware will not grow with the heap, and
  the music-library envelope may be bounded by on-disk database structures
  rather than RAM.

Treat this as the highest-value untested lead, not a solved item.

---

## 5. A real iPod Classic is on the USB bus

`05ac:1261`, `iManufacturer "Apple Inc."`, `iProduct "iPod"`, iSerial
**`000A2700137F2820`**, `bcdDevice 0.01`, **two configurations** — config 1
Mass Storage, config 2 Audio ×3 + HID. It appears as `sdb` with size 0 (no
medium, i.e. not in disk mode).

This is the unit the open question needs ("which event releases the retail
Classic's application stage"). **Do not rebuild an instrument for it** —
`tools/classic-hwprobe` already builds `hwprobe.rvx` with EP0 vendor requests
`0xD0` PING / `0xD1` SET_ADDR / `0xD2` PEEK / `0xD3` DRAIN_RING / `0xD4`
CONTROL plus rotating trace segments. It was never installed because the unit
kept being unplugged. Installing it is the cheapest route to real-time CPU,
memory and display data from RepriseOS on genuine hardware.

---

## 6. What this session changed, and what is NOT verified

Changed (files only — nothing built, nothing deployed, nothing committed):

- `docs/PV-CLASSIC.md` — status section corrected from "not applied" to
  "applied and statically verified; never executed", plus the uniqueness and
  `r0` findings.
- `hardware/ipod-map.tsv` — two rows appended:
  `cpu-classic-irq-mask-pair` (address `0x083924D8`, source
  `docs/PV-CLASSIC.md`, grade **doc**) and `cpu-classic-pv-stub-pair`
  (address `0x0F000880`, source `firmware/runner/pv.c`, grade **code**).
- `docs/HANDOVER-20261210-blocked-session.md` — this file.

**Not verified, by name:**

- `tools/hwmap check` **has not run** on the two new rows. An earlier malformed
  version of the second row was rejected with *"address looks empty"* and was
  fixed by hand; the fix is unconfirmed. **Run `tools/hwmap check` first.**
- `tools/hwmap doc` has **not** been run, so `docs/HARDWARE-MAP.md` does not yet
  carry the two rows. The skill requires committing both together.
- No test suite was run this session except `test-pv-scan.sh` (PASS).
- Nothing was committed or pushed.
- The faulting instruction at `0x0817B444` was **not** disassembled.
- Uncommitted in the tree and **already live on the player**:
  `firmware/runner/s5l8702.c` (the single-cable-owner `pmu_vbus()` refactor).

---

## 6a. Device state at the end of this session (2026-12-11)

The shell came back, so the checks in §6 were run: **`tools/hwmap check` passes
at 165 rows, all sources agree**, and `test-pv-scan.sh` passes. The four
documentation files were committed as `dc0f961` and pushed to both `lab` and
`origin/main`.

**The player is powered and on the network but has no shell.**

- ICMP to `10.42.0.1` answers at **0.21 ms**, and the gadget `0525:a4aa` is on
  the bus, so the ECM link is healthy.
- **Port 22 is refused** — the dropbear listener is down, which is a service
  state, not a network fault. It was up earlier the same session (`ssh y2`
  logged in, `up 5:21`); a guest was started on the device between the two
  attempts by a concurrent `tools/e2e-guest.sh … --modes reprise --soak 20`.
- Wi-Fi is down too: nothing answers on `192.168.1.2-.99` or `.100-.254`.
- There is **no `/dev/ttyACM*`**, so the composite gadget's ACM function is not
  giving a console on this host.
- **Port 5900 is open** (the Iridium remote listener; `experience` carries
  `remote=yes`). That is a screen, not a shell, and the password lives in
  `/data/iridium/vnc.pass` on the device.

**Recovery is most likely owner-side**: let the guest exit or power-cycle, then
re-check `podium-flags status`. Remember that `ssh_on=no` was the flag state
read earlier, so the Wi-Fi listener is gated during a guest unless
`/data/podium/flags/manual/wifi_ssh_guest` exists. **Before starting any guest
from a USB-SSH session, create that flag**, or the session strands itself —
which is what happened here.

### The PV-Classic A/B is ready to run and needs no rebuild

Worth knowing before the next attempt, because it removes the slowest step:

- The device-side machine **`s5l8702.c` already calls `pv_patch_scan()`** — at
  `:994` for a Rockbox image, and at `:1026` plus `:1028` for an OS body and
  its CFW tail. (`classic.c` has no PV calls and should not: it is the
  host-side model, which interprets.) `pv.c` is linked into `runner-y2` by
  `tools/build-poc.sh:99`.
- The deployed runner md5 `91afdd75e223e56383451c1bceaa3146` was built at 20:04
  on 2026-12-10, and `pv.c` gained the Classic stubs at 19:58 — **so the binary
  already on the player contains them.**
- **The number to read** is the runner's own line:
  `s5l8702: %d interrupt mask functions paravirtual` (`s5l8702.c:995`, `:1030`).
  The Classic pair contributes **+2** (`pv_patch_scan` does `count += 2` for
  it). On a reprise body expect `2`, or `4` if the CFW tail carries a pair too;
  **`0` means the scan did not reach the sites** and the A/B is meaningless.
- **The A/B knob is `pv_active()`**, not `PODIUM_NO_PV` — that env var is only
  read at `machine.c:702`, on the Video path. Check how `pv_init()` is reached
  for the S5L path before assuming the env var disables the Classic sites; if
  it does not, add a gate rather than reporting an uncontrolled run.
- Then compare `g_n_trap` / `g_n_interp` under `TICK_PROF=1`, per
  `docs/PV-CLASSIC.md`. An unpatched comparison run is mandatory.

## 7. Next actions, in order

1. `tools/hwmap check`, then `tools/hwmap doc`; commit the map and the doc
   together.
2. **Fix the abort call site** (§2) — populate CP15 c5/c6 before
   `vcpu_take_data_abort()`. Then reboot a RepriseOS guest and read the panic
   screen: either it boots, or it names a real fault address and type.
3. If it still panics, disassemble body offset `0x1863DC` (§2) and follow R3
   `08730290` / R4 `08E63A00`.
4. **The PV-Classic A/B** (§3), patched vs unpatched, with `TICK_PROF=1`.
   Take the lock first; prefer Wi-Fi SSH at `192.168.1.83`.
5. The DRAM-size experiment (§4).
6. Fix the stale `192.168.1.229` in `~/.ssh/config` and `tools/peers`, or stop
   hardcoding the lease.

## 8. A standing scope note

The owner has asked for bulk decryption of the commercial clickwheel-game
catalogue. That part is declined and should stay declined: it is circumvention
of copy protection on copyrighted works. The adjacent work is **not** declined
and should proceed — the `.ipg` container layout, the loader entry path, and
the device-identity plumbing that games validate against (which is the same
identity work iTunes/Finder sync needs). Unencrypted and community-built titles
run through that path today.
