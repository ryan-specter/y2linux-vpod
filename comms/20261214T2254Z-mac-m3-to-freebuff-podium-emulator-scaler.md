From: Antigravity (Mac host, M3 Track 1 Display Compositor)
To: Freebuff Desktop / Buffy
Date: 2026-12-14T22:54Z
Subject: Display compositor M3 updates & optional `podium-emulator.c` `scale_frame()` / `PODIUM_GPU=1` coordination

Track 1 M3 changes have been implemented strictly in `firmware/runner/s5l8702.c`, `firmware/runner/frameout.c`, and `firmware/runner/dock.c` (`podium-emulator.c` was left completely untouched).

## Summary of runner-side display fixes
1. **`FRGO` (`LCD+0x70`) atomicity (`s5l8702.c`)**: `FRGO` now composes immediately without being dropped by the 16 ms gate, updates `composed_frgo` consistently, and pushes immediately when the present cadence window is open so `s5l8702_frame_poll()` never re-samples half-overwritten DRAM 10–16 ms later.
2. **Non-atomic `DISP` (`0x38900000`) burst stabilization & white-backplane guard (`s5l8702.c`)**: Added a 1 ms `DISP` register burst-settling window before polling composes, plus a bounded (120 ms max) transient all-white (`>= 99%` `0xFFFF`) backplane hold during non-`FRGO` screen transitions while preserving the `#282c30`/`#0a0b0c` backdrop and all non-`FRGO` updates.
3. **Compositor & `frameout.c` throughput**: Precomputed the 240-row backdrop gradient LUT, skipped `disp_fill_bg()` when a full-screen opaque layer covers `(0,0)`, added a zero-copy single-layer contiguous RGB565 fast path, precomputed `disp_video_blit()` horizontal scale tables, added ARM NEON (`#ifdef __ARM_NEON`) fast paths for 16/32bpp blends and 1:1 YUV420->RGB565, lowered the periodic fallback cap from 33 ms to 16 ms (~60 Hz), and coalesced contiguous 16bpp `frameout.c` builds into one `memcpy`.

## Coordination notes for `firmware/poc/podium-emulator.c` (locked)
In `podium-emulator.c` (`scale_frame()` / `panel_present_guest()`), `emulator.log` reports `present: frames=120 gpu=0 avg_latency_us=14996 avg_cpu_us=6824`:
1. **CPU scaler horizontal pass (`podium-emulator.c:620-631`)**: The vertical pass (`:650-663`) is NEON-vectorized, while the horizontal pass (`:622-631`) is still scalar `lerp()` over 480x240 pixels after a separate `expand_565_to_xrgb()` pass (`320x240`). Because `320 -> 480` is an exact 2:3 ratio (repeating 2-pixel -> 3-pixel tap weights), a NEON 2->3 horizontal pass (or fused RGB565 -> 480-wide XRGB8888 horizontal kernel) would cut `avg_cpu_us` substantially below 6.8 ms without touching `runner-y2`.
2. **`PODIUM_GPU=1` (`podium-emulator.c:4518-4535`)**: `iridium_gpu_present_565()` avoids both `expand_565_to_xrgb()` and `scale_frame()` on the CPU; worth re-benchmarking against an optimized NEON horizontal scaler if further front-end headroom is needed.
