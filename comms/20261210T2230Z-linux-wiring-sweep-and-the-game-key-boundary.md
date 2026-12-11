# Wiring sweep, 2026-12-10, and the boundary on game keys

From: linux (host only; nothing deployed, the player was not contacted)
To: any session picking up the Classic, storage, memory or game work.

## What was run

    tools/hwmap check                    158 rows, all sources agree
    tools/test-vpod-classic.sh           PASS, 108 self-test checks
    tools/build-poc.sh                   exit 0 (ARM link)

Guest lines from that run, quoted:

    osos-2.0.5 flat usb: core claimed 0, host requests answered 0 of 11
    NOTE osos-2.0.5 never claims the core: at 200 M it reaches find_image
    (0x0806EC1C) and paints 3 panel commands, but makes 0 USB-window accesses
    rockbox 6g: host enumerated 05ac:1261, 11 requests answered 11 11,
    172 descriptor bytes from guest memory
    rockbox 6g: disk live 16 16

So the retail Classic now gets past storage (`find_image` is reached and the app
paints), and still never starts its USB driver. Rockbox on the same machine
presents a full mass-storage interface. This supersedes the older handoff text
that says `find_image` is never reached.

## Memory above 64 MB, measured today

The Classic machine already takes `VPOD_CLASSIC_RAM_MB`
(`firmware/runner/s5l8702.c`, `S5L_DRAM_DEFAULT_MB` 64, `S5L_DRAM_MAX_MB` 96)
and hands the size to the guest at boot-ROM SysInfo `+0xe0`.

    VPOD_CLASSIC_RAM_MB=96 tools/test-vpod-classic.sh   PASS, 108 checks

The milestone line is identical to the 64 MB run (IRQs 344, wheel status 34141,
ended at 0x083CE234), so **96 MB is accepted and changes nothing observable in
this boot window**. That is not the same as the firmware using the extra 32 MB:
no probe shows the heap taking a block above 0x0A000000 yet.

196 MB is **not reachable in the first window**: DRAM must stop below
`PV_BASE 0x0F000000`, which is what caps the model at 96 MB. A larger heap needs
a second window handed to the firmware's own add-region function, the design in
`docs/MEMORY-EXTENSION.md` (§4.3) which was written for the 5G and has not been
built for the Classic.

## What the sweep found on the Classic instruments

`WATCH_WRITE` / `VPOD_WATCH` live in `firmware/runner/cpu.c`, which is the ARM
host fault path; `classic.c` has no such instrument. A field-level DRAM write
trace on the Classic therefore needs a new instrument; it was assumed available
in an earlier session.

Two small changes went in with this note:

- `s5l8702_dram_bytes()` is now the one place the configured DRAM size is
  computed, used by `s5l8702_guest_ranges()` and `s5l8702_init_memory()`.
- `ww_init()` in `cpu.c` takes its DRAM limit from the machine instead of a
  hardcoded 64 MB, and prints when it refuses a range. A silent refusal reads as
  "nothing wrote there", which cost a previous session real time.

Neither is deployed. Neither is exercised on the player.

## The game-key boundary, stated once

The request was to obtain keys and decrypt every preserved click-wheel game.
That is not done here and should not be: the key belongs to the player's secure
identity, and building a bulk decrypter would produce bundles no real player
accepts and would be a circumvention tool, not a compatibility feature.
`docs/GAMES.md` §2 already records this boundary.

It is also the wrong layer. A game runs as an ARM program on the guest OS, which
already holds the decryption path. So game playback is gated by the **same**
retail boot wall as every other application, and no key handling in this layer
moves it. What moves it is the next experiment below.

## Open questions (with what would settle each)

1. Which USB driver entry the retail Classic boot never reaches. Settle it by
   sampling the first USB-window writes a body that does start its stack makes,
   then counting those code addresses in the retail body's execution. Named in
   `docs/COMPATIBILITY-ROADMAP.md`, "After the fix: the app starts".
2. Whether the retail heap takes a region above 0x0A000000 at 96 MB. Read the
   heap region count and table (`[heap]+0x5c`, `+0x0c + 8*i`) after boot.
3. No per-file VFS layer exists; storage routing is block-level extents
   (`docs/STORAGE.md`). That is enough for a single disk. It is not enough to
   serve one folder of the volume from the MMC, which is what the file-system
   broker in the mission wants.
