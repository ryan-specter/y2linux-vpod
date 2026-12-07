# Iridium is a compatibility layer, not an emulator

The target is not "run an iPod OS somehow". It is a layer that a *stock or
modified iPod firmware* runs on, unmodified, and comes out faster, richer and
longer-lived than on the hardware it was written for - while using less power
and less of the host than a faithful emulator would.

That distinction decides almost every design question, so it is a rule, not a
slogan:

| Emulator thinking | Compatibility-layer thinking |
|---|---|
| Reimplement the device the firmware expects, cycle by cycle | Keep the firmware's own code and hand it native services |
| Everything is a device model | Every hardware service is a native call, accelerated or hooked |
| Memory is the target's 64 MB | Address space is whatever the host can give, mapped lazily |
| Slow because the CPU is emulated | Fast, because the hot paths are native and the slow paths are the firmware's own |
| The host struggles to keep up | The host does less, the firmware does less waiting |

## What "100 percent" means, and how it is measured

There is one measure that matters and it is not a percentage: **a stock iPod
does a thing, and the same thing happens here, with the same bytes on the wire
and the same result on the screen.** Every claim in this repo is expected to
name the firmware, the firmware's own code path and the evidence (a trace, a
disassembly, a log line). Anything less is a guess, and guesses are what
"half-baked" means in the mission statement.

The five surfaces a host has to satisfy, in the order a real device meets them:

1. **USB** - what the firmware's own gadget presents, as the firmware presents
   it: mass storage and the iPod vendor protocols for the stock OS, USB HID and
   mass storage for Rockbox. Sync is the firmware's code on the wire, not a
   reimplementation of iTunes' side of it.
2. **Storage** - the library and the firmware's own files, writable, with the
   write path durable and fast on flash.
3. **Display** - the panel as the firmware drives it, at its own geometry, with
   upscaling where the host panel is larger.
4. **Input** - the wheel and buttons, with the firmware's own semantics.
5. **Audio** - playback, and the dock accessories a firmware expects to see.

## The work that follows from it

Each item names the layer's part, not a rewrite.

- **Memory beyond 64 MB.** The layer owns the firmware's address space, so a
  page fault on a range the firmware believes is RAM can be satisfied from host
  memory instead of failing. That is an address-space decision, not an emulator
  feature: it changes nothing the firmware sees except that allocation succeeds.
- **Hardware acceleration where the firmware did it in software.** A rendering
  or decode path that the firmware implements in its own code can be intercepted
  at its narrowest interface and handed to the host's accelerator, as long as
  the output is bit-identical at the boundary the firmware checks. Start with 2D
  blits and scaling, then the 3D paths of the games that use them.
- **Flash instead of a spinning disk.** Firmware maintenance routines written
  for a platter - head parking, spin-up timing, defragmentation passes, repeated
  self-tests - are answered by the storage service so they cost nothing, without
  the firmware losing a function it relies on. This is a compatibility duty: the
  firmware must not be patched to be spared.
- **The FM stack as a dock accessory.** The player already has a working FM
  stack; the iPod dock protocol already has an accessory channel. The layer
  presents our radio through that channel so a firmware's own radio UI drives it.
- **The wheel.** The improved scroll-wheel driver in this project is the input
  service the layer offers, ported into Iridium rather than living beside it.
- **Click-wheel games.** Synced by iTunes, run by the firmware's own code, with
  the layer's acceleration behind them. Performance here is the acceptance test
  for the 3D work.
- **Every transport, measured.** USB over the cable, USB over the network
  (USB/IP), and USB over an SSH tunnel, from the player to a Linux host and to a
  Mac, with the latency of each measured rather than assumed. The test matrix
  and its purpose are in `docs/USB-IP-LINK.md`.

## What the layer must never do

- Patch the firmware to make the layer's life easier. If it needs a patch, the
  layer has not done its job.
- Claim a behaviour from memory. Every statement about a firmware is backed by
  its code or by a trace of it running.
- Present an illusion the host cannot sync with. If a computer mounts it and
  writes to it, the write is real and durable.
- Spend the host's power to look clever. The better the layer, the less the host
  works.

## Status against that list (2026-12-07)

- **Display:** the retailOS 2D UI and, since 2026-12-07, retailOS video through
  the host movie service (`docs/VIDEO-PIPELINE.md`, which plays the first movie
  on the tree; the guest's distinct selection is not honored yet) reach the
  panel; Rockbox
  renders through the same framebuffer path. The movie OSD is not composited
  and the retailOS photo slideshow still needs its `slideshow.vll` service.
- **Memory beyond 64 MB:** design only (`docs/MEMORY-EXTENSION.md`); the guest
  still sees 64 MiB.
- **Track counts:** the largest synced library so far is 141 tracks, seven
  movie rows and 240 photos; no host-side cap was hit, but the limit was not
  tested beyond that, and the guest heap is the practical limit until the
  memory extension exists.
- **Games/3D:** no iPod game bundle or RepriseOS image is in this tree; the
  Rockbox plugin path (Doom, PictureFlow, the 3D demos) is present but the
  current folder disk is incomplete and Doom/Quake lack their data.
