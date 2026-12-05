# Innioasis Y2 Microphone Capture Reverse Engineering

This document describes the hardware audio capture architecture of the Innioasis Y2 (MT6582 SoC + MT6323 PMIC) derived from the on-board device hardware layout, the current Linux ASoC audio drivers, and the stock factory audio HAL (`/lib/libaudio.primary.default.so`).

## Current Linux Audio Topology

On Y2Linux today, ALSA `card 0` (`Y2Audio`) exposes only playback and FM capture:

| Link | CPU DAI | Codec DAI | Direction | Hardware Path |
| --- | --- | --- | --- | --- |
| `Y2 Headphone Playback` (FE) | `DL1` | `snd-soc-dummy-dai` | Playback | `DL1` -> `I05/I06` -> `O00/O01` |
| `Y2 Second I2S` (BE) | `I2S` | `cs43130-asp-pcm` | Playback | `AFE_I2S_CON3` -> CS43131 DAC (-> AW87559 PA for speaker) |
| `Y2 FM Capture` | `FM` | `snd-soc-dummy-dai` | Capture | MT6627 32 kHz I2S -> 2nd I2S In (`0x0018`) -> ASRC 48 kHz -> `AWB` |

The CS43131 on the second I2S bus is strictly a high-resolution DAC + headphone driver with no analog-to-digital input path. Attempting to record from `card 0` in Linux captures either nothing (default) or only the `FM Capture` dummy DAI stream from the MT6627 tuner.

## Stock Hardware Microphone Path

Inspection of the stock `/lib/libaudio.primary.default.so` binary (`AudioPlatformDevice`, `AudioMachineDevice`, `AudioAnalogControl`, `AudioDigitalControl`, `AudioMTKStreamInManager`) establishes how the Y2's analog microphone hardware is wired:

1. **Analog front-end on MT6323 PMIC (via PWRAP at `0x1000d000`)**
   - The microphone capsule(s) and wired headset mic connect to the **MT6323 PMIC audio codec block** (`DEVICE_IN_ADC1`, `DEVICE_IN_ADC2`, `DEVICE_IN_PREAMP_L`, `DEVICE_IN_PREAMP_R`, `DEVICE_IN_LEVEL_SHIFT_BUFFER`), not to the CS43131.
   - `AudioAnalogControl::AnalogSetMux` selects `MUX_IN_MIC1`, `MUX_IN_MIC2`, `MUX_IN_MIC3`, `MUX_IN_PREAMP_L`, `MUX_IN_PREAMP_R`, or `MUX_IN_LEVEL_SHIFT_BUFFER`.
   - `AudioPlatformDevice::AnalogOpen` drives PMIC audio registers through the kernel audio register interface (`/dev/eac` ioctl `0xc0044302`, corresponding to `AudioAnalogReg::SetAnalogReg(addr, val, mask)`):
     - Power, clock, and top control registers (`0x4000`, `0x4002` with uplink frequency in `[7:4]`, `0x4012`, `0x4028`) and top-control change trigger (`TopCtlChangeTrigger()`).
     - Microphone bias (`VGP`/micbias LDO) and dual programmable preamplifiers (`SetMicGain` / `SetAnalogGain`).
     - Unless `persist.af.feature.dmic` is enabled, `AudioMTKStreamIn::IsNeedDMICSRC()` stays false and the board uses the analog PMIC ADC path (`DEVICE_IN_BUILTIN_MIC` / `DEVICE_IN_WIRED_HEADSET`).

2. **PMIC-to-SoC Uplink Interface & MT6582 AFE (`0x11220000`)**
   - Digitized ADC samples transfer from the MT6323 codec uplink over the MT6582 internal ADDA uplink path into the SoC AFE (`AudioDigitalControl::SetI2SAdcIn`, `SetI2SAdcEnable`):
     - **`0x0120`** (ADDA UL/ADC input enable, mask `0x1`): enabled when internal ADDA ADC capture is active; bypassed if using external digital mic / I2S ADC.
     - **`0x0114`** (`AFE_ADDA_UL_SRC_CON0`): bit `0` enables the UL sample-rate converter / uplink source (`SetI2SAdcEnable`); bits `[20:17]` (mask `0x001e0000`) encode the UL voice/audio sample rate.
     - **`0x0138`** (`AFE_ADDA_NEWIF_CFG0`) = `0x03f87201` and **`0x013c`** (`AFE_ADDA_NEWIF_CFG1` bit 10 / mask `0x0c00`) configure the new uplink PMIC interface when capturing via the internal ADC.
   - Inside the AFE interconnect, UL ADC channels (`I03` / `I04`) route into DMA capture memory interface **VUL** (voice uplink memif, index `2`, distinct from FM's `AWB` memif index `5`):
     - `AFE_DAC_CON0` (`0x0010`): `SetMemoryPathEnable(memif, on)` toggles bit `memif + 1` -> **`BIT(3)` (`0x0008`) enables VUL DMA** (just as `BIT(1)` is `DL1` and `BIT(6)` is `AWB`).
     - `AFE_VUL_BASE`, `AFE_VUL_CUR`, `AFE_VUL_END` hold the physical DMA ring buffer, clocked by IRQ2 (or IRQ1 if shared) period interrupts in `mt6582_irq`.

3. **Device Tree Gap**
   - In the current device tree, `pwrap@1000d000` declares the `mediatek,mt6323` PMIC with `keys`, `rtc`, `power-controller`, `pmic_adc`, `charger`, `backlight`, and `regulators`, but does not declare an audio codec sub-node or expose MT6323 audio PMIC register access to ASoC.

## Requirements to Enable Microphone Capture on Y2Linux

Enabling `arecord` / ALSA capture from the built-in microphone (or TRRS headset mic) requires four coordinated kernel additions (no user-space binary blobs needed):

1. **MT6323 Codec Sub-driver under `pwrap`**:
   - Add an ASoC codec driver bound to the MT6323 regmap exposed by `y2-pwrap` that sequences the PMIC audio top clock/power (`0x4000`–`0x4028` family), micbias enable, ADC clock (`GetULFrequency`), and PGA gain / input mux (`Main Mic` vs `Headset Mic` vs `Aux`).
2. **MT6582 AFE `VUL` Capture DAI + ADDA Uplink Programming**:
   - Extend the AFE platform driver with a `VUL` capture DAI (independent from `FM`/`AWB`), configuring `AFE_VUL_BASE`/`END`/`CUR`, `AFE_DAC_CON0` `BIT(3)`, `AFE_CONN*` (`I03/I04 -> O09/O10`), `0x0114`, `0x0120`, `0x0138`, and `0x013c` for 8/16/32/44.1/48 kHz mono/stereo `S16_LE` capture.
3. **Machine Driver 4th DAI Link (`Y2 Mic Capture`)**:
   - Add `links[3]` in the `Y2Audio` machine driver pairing `VUL` (CPU DAI) with the MT6323 codec uplink DAI, plus ALSA mixer switches (`Mic Capture Switch`, `Capture Volume`, `Input Mux`).
4. **Hardware Validation**:
   - Verify no conflict between 44.1 kHz playback (CS43131 external 22.5792 MHz crystal MCLK on second I2S) and simultaneous MT6323 UL ADC capture clocks on the AFE domain, and verify TRRS headset insertion reporting (`/dev/input` jack switch) switches mic routing cleanly without starving the DAC runtime-PM state.
