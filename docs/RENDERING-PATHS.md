# Rendering paths of the guest firmware

Which code in the retailOS image draws the screen, and where a host
accelerator can take over without changing what the firmware produces.

- **Guest:** `osos.bin`, retailOS for the iPod 5.5G (PP5022 + BCM2722),
  md5 `5d4117fbd3d43c74ed960fa62e7115d1`, 7,561,216 bytes.
- **Addresses:** offsets in that file. The image runs from its 0 alias, so a
  file offset is also the guest address of the code. Addresses in
  `0x10xxxxxx` are DRAM variables.
- **Evidence grade:** static only. Everything here comes from disassembly
  (2026-12-05, Linux workstation). No path has been traced on the player for
  this document; the player was off the network that morning.

## Summary

| Path | Runs on | Leaves the ARM through | Status in Iridium |
|---|---|---|---|
| 2D UI (fills, images, glyphs, outlines) | ARM, software, RGB565 in a DRAM back buffer | frame flush: surface write + *present* | works: `dev_bcm.c` models create and present |
| Artwork scaling | ARM, software (`0x186420`) | same frame flush | works (part of the 2D frame) |
| 3D (OpenGL ES 2.0 front end) | ARM records commands; the VideoCore executes them | command FIFO in chip memory + doorbell `0xA5A50002` | **does not work**: nothing executes the FIFO, and the doorbell resets the model's interface |
| Video playback | VideoCore programs (`h264dec.vll`, …) | text commands + overlay region | does not work: the model runs no VideoCore program; see `VIDEO-PIPELINE.md` |

**Narrowest interface for 2D:** the VideoCore display channel: *create surface*
(opcode 8), the bulk write of the changed rows, and *present* (opcode 3).
Every 2D path ends there as finished RGB565 rows, and the firmware never reads a
surface back. The runner already answers at this boundary, so a host
accelerator takes over after it (copy, 3:2 upscale, scan-out) with nothing in
the guest changed.

**Narrowest interface for 3D:** the GL command FIFO that the firmware writes
into chip memory, closed by doorbell `0xA5A50002` at chip `0x10000400`. A host
decoder of that stream, running on the Y2's GPU, stands where the VideoCore
stood. The stream's encoding is not decoded yet.

## 1. The display transport (shared by every path)

The BCM2722 is reached only through its data ports at `0x30000000` (see
`firmware/runner/dev_bcm.c`). The firmware's driver for it lives at
`0x286a00`–`0x289700`.

| Function | What it does | Evidence |
|---|---|---|
| `0x287be8` | bulk write: guest buffer → chip address (27 call sites) | called by the frame flush `0x165024` and the GL FIFO `0x27ef94` |
| `0x287a6c` | bulk read: chip address → guest buffer | called by the GL FIFO `0x27ef20`; **not** called by any 2D function |
| `0x2886a4` | append bytes to a channel's host→VideoCore ring | callers: `0x28861c`, `0x288b60`, `0x288c14`, `0xf9ca0`, … |
| `0x288800` | ring doorbell for a channel | called after each message |
| `0x2883d4` / `0x28850c` | read a reply from the VideoCore→host ring / release it | |
| `0x28861c` | **send one message**: `(channel, opcode, length, payload)`; writes the 16-byte header (magic `0xF1A55A1F` from literal `0x2886a0`, sequence, opcode, length, flags) then the payload rounded to 16 | `0x28864c` loads the magic |

### The display calls (one channel, all sent through `0x28861c`)

| Stub | Opcode | Request bytes | Reply used | Runner model |
|---|---|---|---|---|
| `0x286ca8` | 8 | 32 | handle, chip address | **create surface** (`VC_GFX_CREATE`) |
| `0x286b6c` | 3 | 32 (handle at +12) | word at reply+16 | **present** (`VC_GFX_PRESENT`) |
| `0x286c24` | 4 | 16 | | answered with zeros |
| `0x286d74` | 9 | 16 | | answered with zeros |
| `0x286df8` | 16 | 16 | | answered with zeros |
| `0x286eb4` | 2 | 0 | word at reply+16 | answered with zeros |
| `0x286f34` | 1 | 0 | word at reply+16 | answered with zeros |

Opcode and length are the `mov r1, #op` / `mov r2, #len` before each
`bl 0x28861c` (for example `0x286be0: mov r1, #3`, `0x286bd0: mov r2, #32`).
The meanings of opcodes 1, 2, 4, 9 and 16 are not established; they are named
here only by their request shape.

The other senders on this transport are not display: `0xf9ca0` handles messages
from the VideoCore to the host (opcodes `0x40`–`0x5d`, `0x61`, jump table at
`0xf9e24`). `0x288c14`, `0x288b60` and `0x288f40` form a buffer-exchange
stream service (opcodes `0x61`, `0x62`), called from `0x20af74`–`0x20b688`.

## 2. The 2D path

### Frame flush, the boundary

`0x1650f8` takes the screen lock (`0xc9a84`), asks `0x164cb8` whether anything
changed, and calls **`0x164f44`**, which:

1. merges the pending dirty rectangles (`0x164e30`, `0x164d68`, `0x164e50`);
2. sends opcodes 1, 4 and 16 to set up the frame (`0x164f98`, `0x164fb4`,
   `0x164fdc`);
3. copies **only the changed row band** of the DRAM back buffer into the back
   chip surface: `0x165000`–`0x165024`, which computes
   `dst = surface + stride·y0`, `src = backbuffer + stride·y0` and
   `len = stride·(y1 − y0)`, then calls `bl 0x287be8`;
4. presents that surface (`0x165090: bl 0x286b6c`, handle from the surface
   object at `+28`);
5. swaps front and back surface objects (`0x16509c`–`0x1650a8`).

`0x164450` creates the surfaces (`0x1644f4: bl 0x286ca8`), then fills them
(`0x164524: bl 0x287be8`).

### Raster primitives (all in ARM software)

Every primitive builds a raster-op record on the stack (destination surface:
pixels at `+28`, stride at `+36`, clip at `+12`…`+24`; colour; mode). It runs
inside the bracket **`0xe442c` (begin) / `0xe944c` (end)**. Those two walk a
list of observers hung off the port object (`[port+36]`), calling node `+0`
before and node `+4` after with the rectangle. The end also passes the rectangle
to `0x19ba1c`. The functions that call that bracket are the 2D entry points:

| Entry | What it draws (inferred from code shape) | Kernels |
|---|---|---|
| `0xc01a4` | filled rectangle | opaque `0x1210a0`; blended `0x10b704` when mode is `0x22` and alpha ≠ 255 (`0xc020c`–`0xc0234`) |
| `0x121ec4` | image / bitmap, indexed 1-, 2-, 4- or 8-bit sources | colour lookup `0x11dfa8` (depth switch at `0x11dfac`–`0x11dfe8`) |
| `0x1216a0` | text glyphs | `0xe9730` builds its 64×64 tables; `0x121628` byte order |
| `0x11a2dc` | outlines built from fills | calls `0xc01a4` |
| `0x1053e4` | drains a queue of pending regions through the bracket | `0x253914` |

`0x10b704`, the blended fill, is the clearest 565 kernel. It converts the colour
with `0x21f16c` and reduces alpha to 32 levels (`31 − a>>3`, plus 1 below 128,
`0x10b714`–`0x10b72c`). It blends with the split-channel mask `0xF81F07E0`
(literal `0x10b88c`, the only use of that constant in the image). Any
replacement of this kernel would have to reproduce that rounding exactly.

`0x186420` is a two-axis RGB565 scaler (divides through `0x7d024`; called via
`0x185de4` ← `0x1996a4` and `0x18618c` ← `0x13ffb4`, `0x1b9f08`). Its call
sites suggest artwork, which is unverified.

### Why the frame boundary, not the primitives

- **No patching.** The primitives are internal functions. Taking them over means
  hooking guest code, which `docs/COMPATIBILITY-LAYER.md` rules out. The display
  channel is a device interface the layer already owns (`dev_bcm.c`).
- **Identical output by construction.** At the boundary the pixels are final:
  the host copies and scales what the firmware drew. A host primitive would have
  to match `0x10b704`'s 32-level alpha and the glyph tables bit for bit.
- **One-way.** No 2D function calls the bulk read `0x287a6c`, so the firmware
  never checks what the host did with a surface after present.
- **Already narrow.** The flush sends only the dirty row band, so a host upload
  can be a partial texture update of rows `y0..y1`, not the whole frame.

What is left to accelerate on the host side is the present: `bcm_scanout()` →
`frameout_send()` → the front end's CPU bilinear 3:2 scaler. That work moves to
the Y2's GPU or a display-plane scaler without touching the guest.

## 3. The 3D path: OpenGL ES 2.0

The image contains an OpenGL ES 2.0 front end:

- strings "OpenGL ES 2.0" `0x26ef28`, "Apple VCO2 OpenGL Engine" `0x26ef50`,
  "OpenGL ES GLSL 1.10" `0x26ef70`, the extension list `0x2a9958`;
- `glGetString` at `0x26eeb0`. It switches on `0x1F00`–`0x1F03` and `0x8B8C`
  (`0x26eeb8`–`0x26ef00`), and an unknown name sets `GL_INVALID_ENUM` (`0x500`)
  at context `+0x88` (`0x26ef0c`);
- an export table of 179 function pointers at `0x794a8`–`0x79770` (it contains
  `0x26eeb0`), owned by the record named "OpenGLES" at `0x7947c`. A record is
  the 32-byte name, version 1, count N, a pointer to the *next* record's name,
  N function pointers, a 16-byte hash, N again and the magic `0x13061973`. The
  repeated count settles the binding: `0xb3` (179) after this table, `0xf` after
  the 15-entry table at `0x79428`, whose name is "miscTBD" (`0x793fc`). The
  chain continues "Filesytem" (sic, 4), "Audio" (61), "Metadata" (152),
  "AsyncFileIO" (17), "InputEvents" (2) and "Settings" (3): an API exported
  to loaded applications. Within six direct calls, only the OpenGLES functions
  reach a draw boundary (82 reach the GL FIFO flush); no table reaches the 2D
  flush or the present (`tools/api-tables.py`, `docs/GAMES.md` "Baseline").

**No direct call from the stock UI into the GL functions was found.** The
functions in this table are reached by pointer, so a loaded application (a
click-wheel game) is the expected user. That expectation is unverified.

### Where GL leaves the ARM

Every GL function that reaches the chip does so through one chain:

```
GL entry (e.g. 0x26b674, 0x26d954, 0x26e4b0, 0x270240)
  → 0x27f180  append to the 8 KB command buffer (bound 0x2000 at 0x27f1d0)
  → 0x27f128  flush
  → 0x27eefc  copy into the chip-side ring
  → 0x287be8  bulk write
```

`0x27eefc`:

1. reads 8 bytes of ring pointers from the chip (`0x27ef20: bl 0x287a6c`);
2. waits until at least half the buffer fits in a **24 KB ring** (`0x6000`,
   `0x27ef34`, `0x27efa4`);
3. writes the commands in pieces (`0x27ef94`), then 8 bytes of updated pointers
   (`0x27efe0`);
4. writes **`0xA5A50002`** (literal `0x27f00c`) to chip address
   **`0x10000400`** (literal `0x27f010`): the VideoCore doorbell
   (`0x27effc`).

So the rasterising was the VideoCore firmware's job. On the ARM the GL front end
only records commands.

### Consequences for Iridium

- **Nothing executes this stream.** `dev_bcm.c` does not run the VideoCore
  firmware.
- **The doorbell breaks the model today.** `bcm_wrote()` treats any
  `0xA5A5xxxx` written to `0x10000400` as the boot handshake. It calls
  `vc_publish()`, which clears every channel, the display channel included. A GL
  flush would therefore tear down the 2D path as well. The boot path writes the
  same address (`0x2878ac`) with a value from DRAM (`0x10823588`), so the two
  can only be told apart by a trace.
- **The narrowest 3D interface is this FIFO.** It has a ring of known size,
  pointers the firmware reads back, and one doorbell value. A host service that
  consumes it and issues GL ES calls on the Y2's GPU replaces the VideoCore
  without changing the firmware. The output can only be compared once the
  command encoding is decoded (from `0x27f180` / `0x27f3b8`, or from a captured
  ring) and a GL-using application runs on the player.

## 4. Not covered

- The video path (`h264dec.vll` and the other VideoCore programs, the
  `mp_region display=%d dest=…` string at `0x1f93d4`) was not traced. No code
  reference to that string was found through literal pools.
- Opcode meanings 1, 2, 4, 9 and 16 of the display channel.
- The pixel format the 2D primitives write, as observed. Static code shows RGB565
  arithmetic; the runner's surfaces report it, but this document did not read a
  log for it.
- Whether the observers walked by `0xe442c` / `0xe944c` include the flush's
  dirty-rectangle accumulator (likely, unproven).

## Reproducing

```sh
TC=firmware/.cache/tools/arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-linux-gnueabihf/bin
head -c $((0x300000)) firmware/.cache/ipod/osos.bin > /tmp/text.bin
$TC/arm-none-linux-gnueabihf-objdump -b binary -m arm -D /tmp/text.bin > /tmp/text.S
grep -E '^ +16(4f|50)[0-9a-f]{2}:' /tmp/text.S     # the frame flush
grep -E '^ +27e(e|f)[0-9a-f]{2}:' /tmp/text.S      # the GL FIFO flush
```

The code is ARM (not Thumb) throughout these ranges. A function starts at its
`push {…, lr}`, and callers are the `bl` instructions that target it.
