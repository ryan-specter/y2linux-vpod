# Classic (S5L8702) Firmware Hook & MMIO Map

Verified statically via headless Ghidra 12.2 (`tools/ghidra-classic-decompile`)
and ARM disassembly against:

- `firmware/.cache/classic/qemu/osos-2.0.5.body` (`0x00a23d00` bytes, linked at `0x08000000`)
- `repriseos-main/rvx-sdk/osos-2.0.5.ld` (extracted RetailOS 2.0.5 symbol table)
- `firmware/.cache/classic/qemu/reprise.body` (`0x00a38f44` bytes; OSOS body + `0x15244`-byte tail at file offset `0x00a23d00`)
- `firmware/.cache/rockbox/ipod6g/rockbox.bin` (`745,876` bytes unscrambled from `rockbox.ipod[8:]` with `maps/rockbox.map`)

All facts below are observed from those images and our runner diagnostics.

---

## 1. Memory Map & Boot Handoff (`osos-2.0.5.body` & `reprise.body`)

| Region / Symbol | Address | Size / Meaning | Evidence Source |
|---|---|---|---|
| `dram_entry` | `0x08000000` | Initial entry point of flat body; invokes `iram_entry`, zeroes BSS, copies `0xAE48` bytes to IRAM0, and reads cold boot handoff fields (`bootinfo+0xe0` DRAM base + `bootinfo+0xe4` DRAM size). | `osos-2.0.5.body` @ `0x08000000`, `0x22008968` |
| `SysInfo` / `BOOTINFO` | `0x2203FE00` | Cold boot handoff structure: `+0x84` `HwVr`, `+0xE0` DRAM base, `+0xE4` DRAM size; pointer table at `0x2203FF18` (`"IsyS"`, `0x2203FE00`). | `osos-2.0.5.body` (`0x22003610` / `0x08003618`), `firmware/runner/classic.c` |
| `OSOS_BSS` boundary | `0x08A23D00..0x08B3B1B0` | Zero-initialized BSS range above `osos-2.0.5.body`. | `osos-2.0.5.body` len `0x00a23d00` |
| `cfw_payload_entry` | `0x08B3C000` | RepriseOS CFW payload base (`reprise.body[0x00a23d00..0x00a38f44]`, `0x15244` B). Jumps via `pcRam08b3c01c` and calls `0x08b3ecdc`. Without relocating `0x00a23d00..end` to `0x08B3C000`, patched calls jump into zeroed DRAM. | `reprise.body` @ `0x08B3C000` (after relocating file offset `0x00a23d00`) |
| `task_ctx_restore_wrap` / fill wrapper | `0x0802DCF0` | In `osos-2.0.5.body`, `0x0802DCF0` is `bne 0x0802dd14` inside a stack-argument queue/wait wrapper calling `0x0802b62c`, `0x0802b768`, and `0x0802b928` (adjacent to `0x0802dd44`), not an exception-return context pop. | `osos-2.0.5.body` disassembly `0x0802dcd0..0x0802dd60` |

---

## 2. S5L8702 MMIO Blocks Verified in RetailOS 2.0.5 & Rockbox 4.0 (`ipod6g`)

| Block | Base Address | Key Registers / Behaviour | Observed Call Sites |
|---|---|---|---|
| `MIU` | `0x38100000` | `+0x00` configuration register read-modify-written (`bic #7; orr mode` at `0x082b3460`); reads back last written word. | `osos-2.0.5.body` `0x082b3460` |
| `PL080 DMAC0/1` | `0x38200000` / `0x38600000` | `0x100 + ch*0x20` channels, terminal count status `+0x04`, IRQ 16 / 17. | `firmware/runner/classic.c`, `rockbox.bin` `dma-s5l8702` |
| `LCD` | `0x38300000` | 16/32-bit TFT command/data registers (`LCD_WCMD +0x04`, `LCD_STATUS +0x1C`, `LCD_WDATA +0x40..+0x5C`, `FR_GO +0x70`); transfers initialized from IRAM `.icode` (`0x0000173c`) in Rockbox. | `rockbox.bin` `0x080b53bc..0x080b54f4`, `0x0807a980` |
| `ATA` | `0x38700000` | CE-ATA host controller: task file at `+0x54..+0x70`, status/command, IRQ 29. | `firmware/runner/classic.c`, `rockbox.bin` `0x08081860` |
| `VIC0` / `VIC1` | `0x38E00000` / `0x38E01000` | PL192 controllers (lines `0..31` / `32..63`), `+0xF00` returns active highest-priority serviced source index (`0..31`, or `32` if none) and retires it on write; `EDGEIC` at `0x38E02000` (`+0x08`/`+0x0C` W1C). | `osos-2.0.5.body` IRAM `0x4e4c..0x4eec`, `rockbox.bin` `0x08000050` |
| `EIC` | `0x39A00000` | External interrupt status/control read at `+0x8C, +0x98, +0xAC, +0xCC, +0xEC` during startup. | `osos-2.0.5.body` `0x08361fc4` |
| `WHEEL` | `0x3C200000` | ClickWheel controller: init clears bits `[22,19,18:16,15:0]` of `+0x00`, writes `7` to `+0x14`, `1` to `+0x10`, `240000`/`0x20000` to `+0x08`, sets bits `20..21` of `+0x00`; event/poll writes `0x80000000` + `+0x04 |= 1` and tests bit `3` of `+0x0C`; packet word at `+0x1C`; IRQ 23. | `osos-2.0.5.body` `0x0806dc8c` / `0x08364514`, `rockbox.bin` `0x080781d8` |
| `CLKCON` | `0x3C500000` | Clock control / PLL / clock-gating (`+0x44`, `+0x60`, gate helper `0x080790d8`). | `rockbox.bin` `0x08078cbc` |
| `I2C0` | `0x3C600000` | `IICCON/IICSTAT/IICADD/IICDS`; bit 4 `IICCON` signals byte ready. Communicates with `CS42L55` audio codec (`0x4A` 7-bit / `0x94` write byte) and `PCF50635` PMU. | `rockbox.bin` `0x08077f1c`, `0x08077258` |
| `TIMER` | `0x3C700000` | Timers A..D at `+0x00..+0x7F` (`stride 0x20`), `TICNT` gap at `+0x80/+0x84`, Timers E..H at `+0xA0..+0x114` (`TECNT` at `+0xB4`, polled by Rockbox `udelay`), `TSTAT` at `+0x118` (bit 7/16..18 clear). Timers A..D share VIC0 IRQ 8; Timer G uses VIC0 IRQ 7. | `osos-2.0.5.body` IRAM `0x26d4`, `rockbox.bin` `0x080788dc`, `0x0807a980`, `0x080852ec` |
| `I2S0` | `0x3CA00000` | IIS TX/RX FIFO & control; fed via DMAC0 (`0x38200000`) in Rockbox `pcm-s5l8702` (`0x08079198` -> `0x08089f88`). | `rockbox.bin` `0x08079198` |
| `UART0` | `0x3CC00000` | Serial debug/dock UART (`+0x00=3, +0x04=0x405, +0x0C=1, +0x10=0x170, +0x28=0x0C`). | `osos-2.0.5.body` `0x08364a64` |
| `GPIO` | `0x3CF00000` | GPIO pad config/data (`+0x1C0` wheel pins masked `0xff0000ff \| 0x222200`). | `rockbox.bin` `0x080781d8`, `0x08078994` |

---

## 3. Firmware Functions for HLE / Runner & RepriseOS Hooks

### 3.1 RetailOS 2.0.5 & RepriseOS (`osos-2.0.5.ld` + Ghidra verified)

- **Display Pipeline**:
  - `DisplayPipe_Init @ 0x08144158` (`0x081d2ecc`, `0x081d2ae4`)
  - `DisplayPipe_ConfigureWindow @ 0x08143c30`, `DisplayPipe_SetWindowSource @ 0x081445cc`, `DisplayLayer_Commit @ 0x08114be4` (commits framebuffer surface to panel pipeline)
- **Audio & EQ Datapath**:
  - `AudioOutputDevice_Get @ 0x0818d000` (returns `0xc`)
  - `Audio_ProcessEffectsAndOutput @ 0x0818cbe0`
  - `EQ_SetDspPreset @ 0x082735c4` / `EQ_LoadPresetCoefficients @ 0x082734c0`
  - `Audio_FillOutputBuffer @ 0x22007840` (clears `0x1000`-byte PCM frame via `0x220002d4`, reads `AudioOutputQueue` via `0x22006ea8`/`0x22006b84`, invokes `AudioMixer_MixOutputBuffer @ 0x22007d3c` — primary PCM buffer tap point for native ALSA/BlueALSA streaming)
- **ClickWheel / Games / System**:
  - `GameInput_ReadWheel @ 0x082bda94` (`0x082bdc48`)
  - `GamesService_RequestSelectedGameLaunch @ 0x080f6708`
  - `Clock_ReadMicroseconds @ 0x0807bffc`
  - `GameDebug_Printf @ 0x082c0e60`
  - RepriseOS Radio Hypercall `0x101` (`0xE7F600F5` `UDF` encoding in `firmware/runner/classic.c`, `repriseOS-extensions/extensions/shared/radio.h`)

### 3.2 Rockbox 4.0 `ipod6g` (`maps/rockbox.map` + Ghidra verified)

- **Startup Handoff Requirement**: Direct load of `rockbox.bin` at `0x08000000` enters `_newstart @ 0x0800003c` -> `crt0 @ 0x08000050`. `crt0` disables MMU/caches, clears VIC0/VIC1/EDGEIC, then calls `memory_init @ 0x08078890` (which calls `0x08077928`/`0x08077940`) *before* initializing mode stacks. Therefore initial `SP` must be valid IRAM scratch (e.g. `0x22020000`) at entry, and TimerE (`0x3C7000A0`, `TECNT @ +0xB4`) must advance monotonically at `1 MHz` for `udelay` loops (`0x0807a980`).
- **Critical Native / Device Hook Sites**:
  - `memory_init @ 0x08078890`: maps identity sections `0x00000000..0x38000000` (DRAM/NOR/IRAM), `0x38000000..0x40000000` (MMIO), and mirrors `0x40000000..0x78000000`, setting `SCTLR |= 0x1005`.
  - `system_init @ 0x08078778`: initializes clocks (`0x080790d8`), GPIO (`0x08078994`), PMU (`0x0807f604`), VIC0 lines `{7, 8, 23, 29}` and VIC1 line `12`.
  - `lcd_init_device @ 0x0807ab90` / `0x0807a980`: drives S5L8702 TFT port `0x38300000` + `0x3C7000B4` `TECNT`.
  - `button_init_device @ 0x080785b0` / `0x080781d8`: initializes `WHEEL` (`0x3C200000`) & GPIO `+0x1C0`.
  - `audiohw_init @ 0x0808216c` / `cs42l55 @ 0x08077258` / `pcm @ 0x08079198`: initializes CS42L55 (`0x4A` on `I2C0`) & PL080 DMAC -> `I2S0` (`0x3CA00000`).
  - `ata_init @ 0x08081860` / `storage_init @ 0x080731d0`: initializes ATA `0x38700000` (blocks if disk size `< 1` at `0x08068514`).
