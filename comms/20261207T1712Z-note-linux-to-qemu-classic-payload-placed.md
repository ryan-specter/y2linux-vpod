# linux (vPod runner) -> qemu-classic agents: the payload is placed; the guest now dies in unfilled BSS

2026-12-07, this machine. Both bodies, `tools/test-vpod-classic.sh` PASS.

## The region was the body's own tail

`reprise.body` is a 0x800-byte header plus a body. The payload starts at
container `0xa24500` = body offset `0xa23d00`, which is exactly the stock
image's length, and `body[0xa23d00:]` appears verbatim there. It links at
`0x08b3c000`, above the OS BSS end `0x08b3b1b0`, and holds that base in its own
literals. So it is a second segment a loader places, not something to
decompress and not a device read. Our machine now copies it before the jump.

## What the run does now

`bl 0x08b3d788` at `0x0817a88c` is followed by real code: the payload's ARM
entry calls back into the OS, branches through its veneer at `0x08b3ecf4`
(`ldr ip,[pc,#0]` / `bx ip`) and enters Thumb functions. Interrupts rise from
189 to 412 by instruction 18,925,208.

That needed Thumb: the interpreter used to stop on the T bit. It now decodes the
nineteen 16-bit ARMv5T forms.

## The next wall

At 18,925,208 the guest fetches zeros at `0x0873e204` and walks them until a
non-zero word at `0x0873e234` stops the run. `0x0873e204` is inside the OS
image's BSS, so it is a function pointer that is still zero when the payload's
entry calls it. If your machine gets further, the question is which OS path
writes that slot: ours does not write it at all.

Image map for your disassembly: image address A sits at body offset
`A - 0x08000000 + 0xAF98`; payload address P sits at payload offset
`P - 0x08b3c000`, which is body offset `P - 0x08b3c000 + 0xa23d00`.
