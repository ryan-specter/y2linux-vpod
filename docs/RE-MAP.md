# RE-MAP: the reverse-engineering index

Status: 2026-12-14. This page indexes what we know about the binaries we run, so a
fact is found once and re-derived the same way. It is a map, not an argument:
`09-device-map.md` says what the hardware owes, `04-retail-and-reprise-internals.md`
and `03-rockbox-internals.md` hold the per-firmware detail, and this page says how
to get back to the bytes.

Rules: no reference-project name, path or commit id outside `docs/plan/` and
`docs/RE-MAP.md` (`AGENTS.md` 1). An address here is a finding, not a branch
condition: firmware code addresses never enter the HAL (`11-hal-contract.md` §2).

## 1. The bodies

| Body | Kind | Why we read it |
|---|---|---|
| Retail iPod OS 2.0.5 | ARMv5TE, loaded from NOR/disk | the reference behaviour for every contract |
| RepriseOS | retail base + payload | the extension seam and its crashes |
| Rockbox `ipod6g` | open source, built for Classic | a second, independent driver for the same silicon |
| Rockbox `ipodvideo` | open source, PP5022 | the shared-contract check |
| Boot ROM | 64 KiB mirrored | boot state, DFU entry, the first reads |
| DSP firmware | IRAM image | the audio job contract |

## 2. The tooling

| Tool | Use |
|---|---|
| `tools/arm-disasm` | decode a word range with the guest's own instruction set |
| `tools/coverage` | turn a run into the six ledgers (`12-coverage.md`) |
| `hardware/ipod-map.tsv` | the checked fact list; `tools/hwmap check` guards drift |
| `tools/panel-shot` | the live framebuffer as a PNG |
| `git log --oneline -- docs/evidence` | what was measured, and when |

A new fact enters in this order: this page (or a firmware page), then the tsv row
with a source file and a literal, then the model, then the coverage run.

## 3. Entry points we rely on

| Address | Name | Meaning |
|---|---|---|
| `0x08093718` | wheel decode | raw positions -> angle and delta |
| `0x080a7bec` | `InputWheel_ConvertPosition` | ring position -> UI units |
| `0x080dae38` | UI fetch | list and scroll consumer |
| `0x081ED7A4` | volume step | doubles the count it receives |
| `0x0807C9F4` | touch wake | wakes the panel on touch, without a click |
| `0x0802EB20` | DSP IRQ handler | halts the DSP and posts the job semaphore |
| `0x080E91F8` | eApp header check | the `eapp` signature test |
| `0x0812705c`–`0x0812716c` | display descriptor write | where a format 8/9/10 plane is selected |
| `0x081276dc` | blit case 5 | the format argument for the video plane |
| `0x08127964` | rectangle setup | destination origin and size |
| `0x08127e20` | clip setup | the `+0x054` crop |
| `0x08156174` | command block parser | the mass-storage CBW parser |
| `0x0815615c` | parser wrapper | returns at once on a null object |
| `0x081565f4` | blocking MSC loop | caller of the parser |
| `0x08156358` | `USBC` signature | the only literal, used as the anchor |
| `0x0898f9d8` | wrapper slot | the table entry that names the wrapper |
| `0x081ED7A4` | volume | see above; the reason a coarse wheel jumps |

Each row above is decoded with `tools/arm-disasm` at the stated range and is
recorded in `hardware/ipod-map.tsv` with the literal that proves it.

## 4. The address clusters

| Cluster | What lives there |
|---|---|
| `0x08000000`–`0x08020000` | boot, vectors, early init, IRQ entry |
| `0x08020000`–`0x08040000` | DSP and audio |
| `0x08070000`–`0x080a0000` | input, wheel, buttons, power |
| `0x080a0000`–`0x08100000` | UI, list, scroll, menu |
| `0x08120000`–`0x08130000` | display and blit |
| `0x08150000`–`0x08160000` | USB and mass storage |
| `0x081e0000`–`0x08200000` | volume, playback state, settings |
| `0x08900000`–`0x08a00000` | tables and vtables |

The clusters are a search aid, not a contract. Verify before relying.

## 5. The game and eApp window

| Item | Value |
|---|---|
| Window | `0x18000000`, 1 MiB onto the top of DRAM |
| Header | `eapp` at `0x080E91F8` |
| Ring | 256 positions, bit 30 set on a change |
| Sectors | `0x21`, `0x61`, `0xa1`, `0xe1` |
| Taps | `0x30`, `0x70`, `0xb0`, `0xf0` |
| Titles | 55555, 1B200, 1D000, 66666 |
| Encryption | `.ipg` needs FairPlay; the OS checks the signature itself |

## 6. How to re-derive a fact

1. Name the behaviour you want to explain (a register value, a screen, a crash).
2. Find the access in a coverage report: pc page, offset, value
   (`12-coverage.md`).
3. Decode the surrounding function with `tools/arm-disasm`.
4. Write the finding in the firmware page with the range and the literal.
5. Add the tsv row; run `tools/hwmap check`.
6. Only then touch a model, and only at the hardware contract it implies.

## 7. What this page is not

- It is not a reversed listing of Apple code. It is an index of facts we verified.
- It does not authorise patching. The seam ladder decides that
  (`HAL-INTEGRATION.md` §2).
- It does not carry a decrypted image or a key. Those never enter the tree.
