# iPod Classic 6G / 7G (S5L8702) Hardware Contract

Target specification for bringing up Classic 6G / 7G firmware (`0x05ac:0x1261`)
in the vPod runtime alongside the existing PP5022 (`5G`/`5.5G`) machine model.

> [!NOTE]
> The register base addresses, IRQ assignments, and codec part numbers below
> are expected S5L8702 hardware values to be confirmed directly against physical
> hardware dumps and enumeration traces when the Classic 6G unit arrives.

## 1. CPU & Memory Map

| Region | Address Range | Notes |
|---|---|---|
| BootROM | `0x00000000`–`0x0000FFFF` | 64 KiB mirrored ROM; enters USB DFU (`0x05ac:0x1223`/`0x1224`/`0x1225`) when Menu+Select is held ~12–15 s |
| Mobile DDR SDRAM | `0x08000000`–`0x0BFFFFFF` | 64 MiB DRAM (32 MiB on Nano 3G) |
| SPI NOR Flash | `0x20000000`–`0x200FFFFF` | 1 MiB NOR holding `SysCfg` (`'SCfg'`, `HwId`, `Regn`, `Codc`), `IMG1`/`IMG2`, and Disk Mode |
| Internal SRAM | `0x22000000`–`0x2203FFFF` | 256 KiB SRAM holding RTXC kernel state, thunks, and audio mailboxes |
| Peripheral MMIO | `0x38000000`–`0x3FFFFFFF` | 128 MiB SoC peripheral register window |

- **CPU**: Single ARM926EJ-S (ARMv5TEJ) with MMU disabled in retail software (CP15 cache/TCM/ID operations only). Unlike PP5022, there is no secondary COP core or inter-core mailbox.
- **Firmware Container & Encryption**: `osos` images use `IMG1` (`0x8702`) wrappers encrypted with AES-128-CBC under the chip family GID key in the hardware AES engine (`0x38C00000`). The companion `rsrc` (`crsr`) resource FAT filesystem is unencrypted. Plaintext decryption runs on physical S5L8702 silicon during owner bring-up.

## 2. SoC Peripherals vs. PP5022

| Block | PP5022 (`firmware/runner/`) | S5L8702 Hardware Target |
|---|---|---|
| **Interrupt Controller** | PP502x 2-bank INTC (`0x60004000`) | Dual ARM PrimeCell PL192 VIC (`VIC0` `0x38E00000` IRQs 0–31, `VIC1` `0x38E01000` IRQs 32–63); known VIC0 lines: EXT0–3 (0–3), TIMER32 (7), TIMER (8), SPI0–2 (9–11), LCD (14), DMAC0 (16), DMAC1 (17), USB_FUNC (19), NAND (20) |
| **DMA** | Custom dual 8-ch (`0x60008000`/`0x6000a000`) | Dual ARM PrimeCell PL080 (`DMAC0` `0x38200000`, `DMAC1` `0x39900000`), LLI linked-list DMA |
| **Timers & Clocks** | `0x60005000` / `0x60006000` | Timers at `0x3C700000` + `CLKCON` clock/power gating |
| **GPIO & I2C & SPI** | Ports A–L (`0x6000d000`), I2C (`0x7000c000`) | GPIO around `0x3CF00000`; I2C at `0x3C600000` (`IICCON[13:8]` IRQ enable, `IICSTA2[13:8]` W1C); SPI0–2 (IRQs 9–11) |
| **Display Pipeline** | Broadcom BCM2722 (`0x30000000`) | Integrated 2D Layer Compositor (`0x38900000`, reading DRAM layer descriptors + alpha) + LCD controller (`0x39200000`, IRQ 14), 320x240 native panel scaled 1.5x to Y2 480x360 |
| **Audio Codec & DSP** | WM8758 (`0x1A`), CPU software decode | Cirrus Logic CS42L55 (`338S0394`) at 7-bit I2C `0x4A` (vs. WM1870 at `0x1A` on Nano 3G), fed by I2S (`0x3CA00000`) + PL080 DMA; MeCCA/SM1 DSP (`0x38500000`/`0x39000000` + SRAM mailboxes) handles hardware decode on device and maps to host PCM decoding in vPod |
| **PMU & Clickwheel** | PCF50605 (`0x08`), clickwheel on I2C page | NXP PCF50635 at I2C `0x73` (power rails, charging, RTC, battery ADC, hold switch, WLED backlight); dedicated clickwheel controller at `0x3C200000` |
| **Storage** | PP502x IDE (`0xC3000000`) | ATA / CE-ATA host controller (`0x38700000`, LBA48) on Classic 6G/7G (Nano 3G uses raw MLC NAND + encrypted FTL/VFL instead) |
| **USB OTG** | ARC/ChipIdea (`0xC5000000`) | Synopsys DesignWare DWC2 OTG (`0x38400000` / `0x38600000`–`0x38800000`, VIC0 IRQ 19) bridged to `/dev/raw-gadget` |
| **Crypto / RNG** | None | SHA-1 (`0x38000000`), AES (`0x38C00000`), RNG (`0x3C100000`) |

## 3. Headset Remote / Accessory Chip (I2C `0x72`)

- **Bus & Role**: 8-register interface IC on I2C bus 0 at 7-bit address `0x72` managing 4-pole TRRS headset mic bias, jack detection, and inline remote buttons.
- **Registers**:
  - `0x00`: Mode control (`0x07` enables mic bias only; `0x2F` enables remote button reporting).
  - `0x04`: Center (Play/Pause) button state.
  - `0x05`: Volume+/Volume- and accessory identification (`0x30` emitted on entering `0x2F`; `0x04`/`0x08` Volume Up press/release; `0x01`/`0x02` Volume Down press/release).
  - `0x06`: Button-release edge transition register paired with `0x05`.
- **Host Mapping**: Y2 headset jack events, physical Volume+/- buttons, and Bluetooth AVRCP media keys map directly into registers `0x04`–`0x06` + external GPIO IRQ without emulating the physical IC's ~5 s idle-sleep release delay.
