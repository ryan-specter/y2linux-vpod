# Memory beyond 64 MB: design

Status: **design, not implemented.** Every firmware fact here comes from static
disassembly of the retail 5.5G image `osos.bin` (SHA-256
`784ae3d5540fd2f89e8c947b93629e97f62a06dc311d9745aab143e4db6bb251`, ARM code,
offsets are image offsets, which equal guest addresses after the boot remap).
None of it has been watched executing yet; section 7 lists what has to be
checked on the player.

## 1. The question

The retail firmware sees 64 MiB of DRAM at `0x10000000`
(`GUEST_DRAM_SIZE`, `firmware/runner/runner.h`). The layer owns the guest's
address space, so it can put more host memory behind addresses the firmware
does not use. Three things have to be settled:

1. how the firmware's own allocator comes to hand out memory above 64 MiB, and
   how a first touch of that memory is satisfied;
2. which structures must stay inside the first 64 MiB;
3. what breaks first if we get it wrong.

The short answer: **do not tell the firmware it has more DRAM.** Its sizing
code cannot encode more than 64 MiB and masks sizes to 26 bits. Instead, give
the firmware's heap a second region, through the heap's own add-region
function, in a window above the DRAM aliases; the host kernel's demand paging
satisfies the first touch of each page.

## 2. How the firmware sizes its memory

The call path at cold boot, from the reset code:

| Step | Offset | What it does |
|---|---|---|
| reset | `0x278` | `mov r0, fp; bl 0x13bc` — passes the boot ROM's memory-controller word |
| locate handoff | `0x13c8` → `0x1084` | `0x1084(24)` returns `0x40020000 - 0x100 + 24` = `0x4001ff18` on this SoC (processor id `0x36`/`0x32` at `0x70000000`, `0x5b8`/`0x598`) |
| read size | `0x13e0`–`0x13e8` | `r0 = [0x4001ff1c]` (block pointer), `r3 = [block + 0xe0]` — the SDRAM size the runner writes at `firmware/runner/machine.c` (`SDRAM size`) |
| encode | `0xe6c` | finds the first entry of the size table at `0x16d8` that is **greater** than the size; stores its index − 1 in nibble 2 of the controller word |
| decode | `0xdf8` | turns the four nibbles back into bank sizes from the same table and sums them into the layout descriptor's `+0x20` |
| lay out | `0xc90` | static data ends at `0x10a0e294` (literal at `0xdf4`, start `0x10800000` at `0xdf0`); heap floor = `0x00a0e294`, panics (`0x144cc8`, code `0xe7`) if that is above the total; cursor kept in bit-26-alias form (`orr #0x14000000` at `0xdbc`) |
| stacks | `0xb80` → `0xc3c` | carves 12 exception-mode stacks (sizes at `0x16a8`, 0x1d00 bytes in all) just above the floor; `0x1670` returns slot *n*, used by `0x846a0` to set each mode's `sp` |
| save | `0x1658` | copies the 0x90-byte descriptor from IRAM `0x40006000` to the DRAM global `0x14983060` |

The size table at `0x16d8` is `0, 512K, 1M, 2M, 4M, 8M, 16M, 32M, 64M, 128M`.
Because `0xe6c` looks for an entry *greater than* the size and compares only
the first ten entries:

- any size from 64 MiB up to 128 MiB − 1 encodes as 64 MiB;
- a size of 128 MiB or more matches nothing, the raw size is shifted into the
  nibble and falls off the top of the word, bank 2 decodes as **0 bytes**, the
  heap floor is above the total, and `0xd98` takes the `0xe7` panic.

So raising the handoff value cannot give the firmware more memory: it is
either ignored or fatal. Separately, five sites mask sizes and addresses to
26 bits (`bic #0xfc000000` at `0xbbc`, `0xcac`, `0xcd8`, `0xdb8`, `0xa07cc`),
which would wrap any span of 64 MiB or more.

## 3. How the heap gets its memory

| Step | Offset | What it does |
|---|---|---|
| free span | `0xa07b4` | from the saved descriptor: base = `[+0x28] & ~0x04000000`, size = `([+0x20] − [+0x24]) & 0x03ffffff` |
| store | `0xc2bbc` | writes base/size to `0x10883614 + 0x1b4 / + 0x1b8`, then calls `0x10b190` |
| top MiB | `0xdf0c0` | rounds `base + size − 1 MiB` down to a MiB, shortens the heap to end there, and records a 1 MiB window: logical `0x18000000` onto that physical MiB, programmed by `0xdaab8` into remap-unit slot 3 (`0xf000f018` / `0xf000f01c`) |
| create | `0xd2e2c` | `0x1ac448([0x1081da00], base, size)` — add the span as a region of the heap object whose pointer is at `0x1081da00` |
| ready | `0x10b1c8` | sets the once-only flag byte at `0x1081da04` |

For the 64 MiB handoff value the arithmetic gives a heap from about
`0x10a0ffa0` to `0x13f00000` (≈ 52.9 MiB), with the last MiB behind the
`0x18000000` window. That figure is computed from the code, not measured.

**The allocator.** `0x1ac448` adds a region to a heap object: it refuses a
tenth region (`cmp r0, #10` on the count at `+0x5c`, `0x1ac47c`), aligns the
start to 4, writes boundary tags (size word, zero link) at both ends, and stores
`{start, size}` in the object's region table at `+0x0c + 8·i`. Allocation is
`0x1ac4ec`, reached through `0x1ac324` (from `0xc7518`) and `0x1ac748` (from
`0xd3144`, which passes flag 1). Block headers keep flags in the top two bits
(`bic #0xc0000003` at `0x1ac770`), so a block can be up to 1 GiB; nothing in the
allocator masks addresses to 26 bits.

**The precedent.** The firmware itself adds regions after boot: `0x1c2f10`
tries `0x1ac748`, and when it fails (`0x1c2fd8`) adds one of its spare chunks
with `0x1ac448` (`0x1c3010`) and retries (`0x1c3020`). Adding a region to a
live heap is therefore an operation the allocator was built for, not a patch to
its data.

## 4. The design

### 4.1 Address window

The extension lives at guest **`0x18100000`–`0x1bffffff`** (63 MiB), backed by
its own memfd, and is mapped four times, exactly as the runner already maps
DRAM's aliases (`firmware/runner/machine.c`, `ALIAS_BIT26`, `ALIAS_UNCACHED`):

| Range | Why |
|---|---|
| `0x18100000`–`0x1bffffff` | the region the heap receives |
| `0x1c100000`–`0x1fffffff` | bit-26 alias: 15 firmware sites set bit 26 on a pointer (`orr #0x4000000`, e.g. `0x3fbf4`, `0x92dcc`, `0x27ea5c`) and 5 clear it (`0xbcc`, `0xdc4`, `0x1da154`, …) |
| `0x98100000`–`0x9bffffff`, `0x9c100000`–`0x9fffffff` | uncached aliases: 44 sites form one with `orr #0x80000000` (e.g. `0x3f224`, `0x93274`, `0xc7208`); 8 strip the top bits with `bic #0xc0000000` |

It starts at `0x18100000`, not `0x18000000`, because the firmware's own
top-MiB window occupies `0x18000000`–`0x180fffff` (section 3), and its bit-26
alias would occupy `0x1c000000`. It ends below `0x20000000`, the NOR mirror the
runner serves (`NOR_MIRROR`, `machine.c`).

### 4.2 Satisfying the first touch

The window is mapped `MAP_SHARED` from a memfd of the window's size at start.
A memfd allocates no host page until it is touched, so the **host kernel's page
fault** supplies a zero page on first access, at native speed, with no runner
code on the path. The runner's own `SIGSEGV` handler is the device-register
path (`cpu.c`) and must never see these addresses: an access it handled would
cost a trap per word and, today, ends in `unmapped guest read/write`
(`machine.c`, `unmapped_access`).

### 4.3 Handing the window to the heap

At load time the image patcher (`firmware/runner/image_patch.c`) replaces the
`mov r0, #1` at `0x10b1c4` (just before the heap-ready flag is set) with a `bl`
to a short thunk. Where it lives is open: IRAM free space has not been mapped,
so the first implementation may place it at the start of the extension window
itself, which the layer owns before the firmware runs.

```
push {r0-r3, lr}
ldr  r0, =0x1081da00 ; ldr r0, [r0]     @ the heap object, as 0xd2e2c loads it
ldr  r1, =0x18100000                    @ extension base
ldr  r2, =EXT_SIZE
bl   0x1ac448                           @ the firmware's own add-region
pop  {r0-r3, lr}
mov  r0, #1 ; bx lr                     @ the replaced instruction
```

The firmware's allocator then owns the window like any other region: no layer
code decides which block goes where, and nothing the firmware reads about its
DRAM changes. With `EXT=0` (the default until section 7 passes) no patch is
applied and no window is mapped.

## 5. What must stay below 64 MiB

These have fixed addresses or are formed with 26-bit arithmetic, so they stay
in DRAM proper. The design does not move any of them; this is the list a later
change must not break.

| Structure | Where | Why it is pinned |
|---|---|---|
| firmware image and static data | `0x10000000`–`0x10a0e294` | linked at fixed addresses (`0xdf0`, `0xdf4`) |
| exception-mode stacks | 12 slots above the floor | addressed through the descriptor (`0x1670`), set once at `0x846a0` |
| layout descriptor | IRAM `0x40006000`, copy at `0x14983060` | read later by `0xa07b4` (with 26-bit masks) and `0x281224` |
| top-MiB window | physical last MiB, logical `0x18000000` | programmed into remap slot 3 by `0xdaab8`; its placement is computed from the span |
| anything sized by the boot code | `0xbbc`, `0xcac`, `0xcd8`, `0xdb8`, `0xa07cc` | `& 0x03ffffff` |

**Device buffers do not have to stay below.** On real hardware a DMA engine
needs physical DRAM; in this layer every DMA is software in a device model,
which finds guest memory through `mach_ram_ptr()` / `dram_ptr()`
(`machine.c`). Teaching that one lookup the extension window is the whole cost.
The BCM2722 display path copies pixels through its host ports (`dev_bcm.c`),
not by address, so it is unaffected.

## 6. What breaks first

Ranked by how soon a running guest would hit it once the heap has handed out
an extension block:

1. **Device models refuse the buffer.** `dram_ptr()` returns `NULL` for any
   address outside DRAM and its aliases, so the first I2S, IDE or USB transfer
   whose buffer the heap placed in the window fails. This is first because the
   heap does not know which blocks will be used for DMA. Fix: one range test in
   `dram_ptr()` covering the four window mappings.
2. **Snapshots lose the window.** `snap_rw()` saves `GUEST_DRAM_SIZE` bytes
   (`machine.c`). A resume after extension use restores a heap whose region
   table points at zero pages: silent heap corruption. Fix: save the window
   with the snapshot (or refuse to save while it has been touched) and bump
   `SNAP_MAGIC` so an old snapshot cold-boots.
3. **A missing alias.** Without the bit-26 and uncached mappings in 4.1, the
   59 pointer-alias sites turn a valid extension pointer into an unmapped
   address: reads return 0, writes are dropped, and only the runner log says
   so.
4. **Host address reservation.** `guest_ranges[]` in `firmware/runner/main.c`
   checks that no host mapping sits in a guest range before start; it must list
   the window and its aliases or a host library could be placed there.
5. **The benefit ceiling.** A larger heap helps only callers that allocate
   on demand. Subsystems sized at boot from constants (for example the library
   database's own tables) do not grow because the heap did. Which consumers
   actually scale is the open measurement in section 7.

Not a risk: host memory. The Y2 has ~992 MiB visible to Linux
(`docs/SYSTEM-MODEL.md`); the window costs only the pages the guest touches.

Not applicable: Rockbox builds bring their own allocator and memory map; this
design is for the retail firmware.

## 7. What has to be checked on the player

None of these has run; each is the check for one claim above.

- The heap's region count after boot (`[[0x1081da00] + 0x5c]`), to confirm one
  more region fits under the limit of 10.
- Which region `0x1ac4ec` searches first, to know whether extension blocks are
  handed out before or after DRAM fills.
- That the top-MiB window at `0x18000000` is ever accessed (the runner does not
  map it today; an access would log `unmapped guest read at 18…`).
- A long library browse and playback with the window enabled, counting
  first-touched window pages (`/proc/<runner>/smaps` for the memfd) and any
  `unmapped guest` line.
- A snapshot save/resume cycle with the window in use.

## Reproducing the static evidence

```sh
TC=firmware/.cache/tools/arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-linux-gnueabihf/bin
$TC/arm-none-linux-gnueabihf-objdump -b binary -m arm -D firmware/.cache/ipod/osos.bin > /tmp/osos.S
grep -E '^ +(13bc|13e8|e6c|df8|c90|dbc|b80):' /tmp/osos.S      # sizing
grep -E '^ +(a07b4|c2bbc|10b190|df0c0|d2e2c|daab8):' /tmp/osos.S  # heap creation
grep -E '^ +(1ac448|1ac47c|1c2fd4|1c3010):' /tmp/osos.S          # allocator
```
