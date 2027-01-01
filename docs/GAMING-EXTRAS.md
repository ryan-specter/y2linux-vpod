# Gaming Extras: save states, pause and rewind

Status: 2027-01-01. One shared capability, switched on by a setting called
**Gaming Extras**: it is **ON by default in vPod Play** (the games variety) and
**OFF in regular vPod until the person enables it**. It adds three things to
any guest, host and machine:

- **Save states** — capture and restore the whole emulated machine at a named
  slot (`quick`, `slot1`…), per guest, kept on disk so a state survives an app
  restart and a guest switch.
- **Pause** — freeze guest execution, audio and the frame stream; resume
  cleanly with no guest-time jump.
- **Rewind** — a rolling in-memory ring of the last N seconds (default one
  snapshot a second, 48 MB cap), stepped backwards at a steady hold rate, with
  frame-step back and forward. Gated by the same setting.

The contract below is firmware-neutral: the runner knows only the Classic
machine (s5l8702) it restores, never a firmware or a host name.

## What is captured

A save state or rewind frame is the same machine state a hibernation snapshot
holds, tagged with a format version:

| part | bytes | source |
| --- | --- | --- |
| CPU registers and banked mode state | ~150 B | `cpu.c` (`gctx` + `struct vcpu`) |
| Machine registers: VIC, timers, I2C/PMU/codec, clickwheel, LCD/DISP, DMAC/I2S, ATA, SPI/AES/SHA, JPEG, CP15 | ~300 KB | `s5l8702_state_save()` |
| Guest decoder table (MP3/AAC decoder state, output rate) | ~45 KB | `s5l8702_state_save()` |
| IRAM | 256 KB | `s5l8702_iram_ptr()` |
| DRAM | 64–96 MB | `s5l8702_dram_ptr()` |

The host-side pointers and descriptors of the machine struct are never
saved; a restore keeps the live ones and invalidates translated code
(`jit_flush()` + `ram_gen++`). The restored picture is presented on the next
frame poll.

## Host → runner

The host sets, at runner launch:

| variable | meaning |
| --- | --- |
| `VPOD_GAMING_EXTRAS=1` | turn the capability on. Absent or `0`: every command is ignored and nothing is captured. |
| `VPOD_GAMING_DIR=<folder>` | persistent slot folder for the running guest. One folder per guest gives "a slot per game". |
| `VPOD_GAMING_GAME=<name>` | guest tag written into each slot and checked on load (another guest's state is refused). |
| `VPOD_REWIND_INTERVAL_MS` | capture interval, default `1000` (minimum 100). |
| `VPOD_REWIND_MB` | rewind ring memory cap, default `48`. |

Commands are one line per file: the host writes `$RUNNER_TMP/gx.cmd.tmp` and
renames it to `$RUNNER_TMP/gx.cmd`. Each line is `<seq> <verb> [arg]`; the
runner ignores a sequence number it has already run.

| verb | arg | effect |
| --- | --- | --- |
| `pause` / `resume` | — | freeze / continue the guest. Resume keeps guest time continuous across the pause. |
| `save` | slot | write the current state to `<VPOD_GAMING_DIR>/<slot>.vgs` (atomic rename, fsync). |
| `load` | slot | validate and restore that slot; clears the rewind ring (history is now discontinuous). |
| `delete` | slot | remove the slot file. |
| `rewind` | `on` / `off` | start / stop hold-to-rewind. `on` pauses, snapshots the live state, then steps back every 70 ms until `off`. |
| `rewind` | `back` / `fwd` | one frame back / forward through the ring. `fwd` at the newest frame runs one interval and pauses again. |

Slots are lowercase names of `[a-z0-9_-]`, at most 24 characters.

## Runner → host

`$RUNNER_TMP/gx.state` is rewritten atomically whenever something changed:

```
enabled=1
paused=0
seq=7
last=saved quick
game=reprise
interval_ms=1000
rewind_frames=24
rewind_bytes=24117248
rewind_span_ms=24000
capture_us=5200
guest_us=55723000000
pause_us=55722000000
slots=quick,slot1
```

`last` is the last action's result line (`saved quick`, `loaded slot1`,
`load failed: state version 999, this is 1`, `save failed: cannot write …`).
`slots` is the slot list found in `VPOD_GAMING_DIR`.

## Save state file format (`VGS1`)

Header (`struct gx_hdr`, little-endian fields of the host):

| field | value |
| --- | --- |
| `magic` | `0x31534756` ("VGS1") |
| `version` | `1` |
| `build[32]` | the runner's build stamp; another build's state fails cleanly |
| `guest_us` | guest clock at capture |
| `layout` | disk sector count of the guest's drive |
| `cpu_len`, `side_len`, `iram_len`, `dram_len` | section sizes, checked on load |
| `game[64]` | `VPOD_GAMING_GAME` |

Then CPU state, machine state, IRAM and DRAM in that order. A state whose
magic, version, build, drive size, game or section sizes differ is refused with
a one-line reason in `last`; the runner keeps running and the previous state is
untouched. A save checks free space first (state size + 8 MB) and writes to
`<slot>.vgs.tmp` before renaming, so a short write never replaces a good slot.

## Rewind ring

- Pages are 4 KB, shared by content across frames (a frame is a page-index
  array into a content-addressed pool, with all-zero pages shared as "none").
  Unchanged pages cost nothing per frame; changed pages cost one copy.
- A frame costs its index array (≈ 98 KB at 96 MB DRAM) plus its changed
  pages. The ring stays under `VPOD_REWIND_MB` by dropping the oldest frames.
- Capture compares every page against the previous frame (early-exit
  `memcmp`); only changed pages are hashed and copied.
- While paused, no capture runs. A frame-step forward at the newest frame
  runs one interval and pauses again.

## Measured cost (this Mac, Classic guest, 96 MB DRAM, 2026-01-01)

| item | measured |
| --- | --- |
| Rewind capture, steady state (page compare + hash + copy) | 30–55 ms per snapshot, once per interval |
| Rewind ring after 12 frames at 500 ms | 15.4 MB; ~1.2 MB changed per 500 ms on an animating menu |
| Save state file, quick slot | 101,244,812 bytes (96.5 MB), written paused |
| Slot save/load while paused | < 1 s; fsync on write |
| Pause | zero guest frames presented while paused (verified over 1.2 s) |
| Guest time continuity | preserved: resumed guest clock continues from the pause instant |
| Default 48 MB cap, 1 s interval | ≈ 20–24 s of rewind (the first frame of a fresh ring holds the non-zero DRAM pages, ≈ 17–19 MB) |

Idle cost: the rewind capture only runs while Gaming Extras is on; with the
setting off the runner does no extra work and never reads `gx.cmd`.

On the ARMv7 Y2 target the page compare is the dominant cost; a longer
interval (2 s) or a smaller cap is the knob if a game's frame pacing shows it.

## Per-host rollout

| host | runner core | UI | state |
| --- | --- | --- | --- |
| macOS (`platform/macos`) | in tree (`firmware/runner` at the platform branch) | Settings › Gaming Extras toggle; Device › Gaming Extras menu (pause ⌘P, rewind ⌘W, step ⌘[ ⌘], quick save ⌘S, quick load ⇧⌘S, slots 1–3); Settings has Pause / Quick Save / Quick Load | wired, host contract test `test-gaming-extras.sh`; default OFF, ON with `-DVPOD_PLAY` |
| Android | needs this runner change merged to `platform/android`'s `firmware/runner` | toggle + overlay controls to add | planned (contract + core ready) |
| iOS | needs the runner change merged to `platform/ios` | toggle + touch controls to add | planned |
| Linux desktop | needs the runner change merged to `platform/linux` | toggle + menu to add | planned |
| Windows | needs the runner change merged to `platform/windows` | toggle + menu to add | planned |
| Alpine / Y2 (Iridium) | needs the runner change merged to `platform/alpine-armv7` / `platform/iridium-y2` | on-device controls (Gaming Extras is the setting name on the player too) | planned |
| Y2 Reborn | needs the runner change merged to `platform/y2reborn-sdk` | on-device controls | planned |

`build.sh` on macOS already lists `Sources/VpodMac/GamingExtras.swift`.
