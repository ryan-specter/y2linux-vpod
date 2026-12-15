# Antigravity — Consolidated Audit, T0.10 Oracle & Licence Map, and Live Y2 Findings — 2026-12-14

## Read
- `AGENTS.md`, `docs/plan/README.md`, `00-mental-model.md`, `01-implementation-plan.md` through `13-delivery.md`, `docs/RE-MAP.md`, `docs/PROOF-EMAILS.md`, `hardware/ipod-map.tsv`
- `journal/2026-12-12.md`, `2026-12-13.md`, `2026-12-14.md`, `comms/20261212T2045Z*`, `comms/20261212T2100Z*`
- Active codebase: `firmware/runner/{s5l8702.c,dev_i2s.c,dev_dwc2.c,usb_bridge_dwc2.c,usb_classic.c,uartc.{c,h},cable.{c,h},dock.c,hle.c,pv.c,machine.c}`, `firmware/poc/{podium-emulator.c,podium-conduit.c,iridium-wheel-pad.h,podium-usbd}`, `repriseOS-extensions/extensions/{wifi,bluetooth,youtube-music,shared}/`, `tools/{proof-mail,hwmap,audio-mic-check,council,mailbox}`
- All 18 local reference oracle trees in `vpod-linux/` and `/Users/ryan/Documents/GitHub/` plus `firmware/.cache/rockbox-src`, `firmware/.cache/rockbox/`, `firmware/.cache/reprise-src`, `firmware/.cache/dis/reprise-full.txt`, and sibling repo `/Users/ryan/Documents/GitHub/y2linux-vpod`

## Ran (commands, outputs)
- Live Y2 read-only probe over Wi-Fi SSH (`ssh y2pod` / `192.168.1.248`, 2026-12-14 16:40Z):
  - `cat /data/podium/LOCK` -> `NONE`
  - `ps -ef` -> `runner-y2` (`md5 f97efb5a7b32fb6de4e8a6d053592fad`, 99% CPU), `podium-emulator` (`2a486a2be224501c6b969f0eb62eccd8`), orphaned `grep -rl hold: /data/podium/` (`PID 13729`, 39% CPU)
  - `/data/podium/run/runner.log` tail -> `st pc=0f000880 cpsr=60000093 ... interp=51483180 (frozen) asleep 0 ms presents 1 vic0=00810108/21af010f hold=1`
  - `dock:` log -> `dock: the FM remote is attached (fm=1 khz=98500)`, `uart rd port=0 off=10 pc=08364a10`, `identify mask=0000008d options=0000000e id=3`
  - `sh tools/panel-shot` + `ffmpeg -y -f avfoundation -framerate 30 -video_size 1280x720 -i "0" -vf "select=gte(n,45)" -vframes 1` -> crisp upright Y2 menu captures; `ffmpeg -f avfoundation -i ":0" -t 2 -af volumedetect` -> `-45.8 dBFS` mean / `-33.2 dBFS` peak
  - `system_profiler SPUSBHostDataType` -> neither Y2 nor real iPod Classic enumerated on macOS USB
- Disassembly slice (`awk '/^ 8364[89ab][0-9a-f]{2}:/' firmware/.cache/dis/reprise-full.txt`):
  - `0x08364a10: ldr r8, [r7, #0x10]` (`UTRSTAT0`)
  - `0x08364a14: tst r8, #0x178` -> `0x08364a18: bne 0x83648b8` -> `0x08364a1c: pop {r4-r11, pc}`
  - `0x08364a0c: str r5, [r7, #0x10]` (W1C clear of handled `UTRSTAT0` IRQ bits)
- Blob & history audit (`git rev-list --objects origin/main..HEAD` in `vpod-linux`):
  - Confirmed 65 decrypted commercial game binaries under `games/clickwheel/*` + `games/reprise/doom.zip` (21.5 MB) in `origin/main..HEAD`.
- Binary & metadata verification of cached Rockbox / PodBox / RockPod archives:
  - Rockbox 4.0 `ipod6g`: `firmware/.cache/rockbox/ipod6g/rockbox-ipod6g-4.0.zip` (SHA-256 `974304b7d7fa9cd916ee15eaccb7e55707dc68c77aeb75286c4c1f62935c37ac`), `rockbox.bin` (`44ef97e3901736f026ea0bc6e3e6260ac77d735a44d64d11212d0cf37a754658`, 745,876 B), magic `ip6g`, GCC 4.9.4, upstream clone `firmware/.cache/rockbox-src` at `d9a44058861ab9155613be960cd5be09335fbdec` (2026-12-11).
  - Rockbox 4.0 `ipodvideo`: `firmware/.cache/rockbox/rockbox-ipodvideo-4.0.zip` (SHA-256 `010334b02a89f43cd64f069807cb52228c0cfd55a8ee084d6a05aab829f42732`), `rockbox.bin` (`848fd891ba9a09f10d846c36472e252113ca7a3255d57d9f01ee235c808c696a`, 765,668 B), magic `ipvd`, GCC 4.9.4.
  - PodBox: `firmware/.cache/rockbox/podbox-ipodvideo-5g.zip` (SHA-256 `d512ade1f0f928e68ef21fbf8701d164a75e320c88a8238d5e9495e1f0853959`), `Target: ipodvideo`, magic `ipvd`, GCC 9.5.0. **No `ipod6g` build or source exists locally.**
  - RockPod: `firmware/.cache/rockbox/rockpod-ipodvideo-5g.zip` (SHA-256 `810eb344c6950a29003051369c7070f5f92072ad2ab5dd87589836d82e996c1d`), `Target: ipodvideo`, magic `ipvd`, GCC 9.5.0. **No `ipod6g` build or source exists locally.**

## Observed
1. **Dual-repo collision (`vpod-linux` vs `y2linux-vpod`):** Both repos branched from `ac378da` (2026-12-11). `y2linux-vpod` (`0bf7ea7`) overwrote `runner-y2` on the Y2 at 16:25Z with a build lacking `vpod-linux`'s audio/wheel work, while `vpod-linux` lacks `y2linux-vpod`'s Classic FM remote iAP cert/auth commits (`66403c7..0bf7ea7`).
2. **FM Radio RX blocker (`URXH` never read):** Retail UART0 ISR at `0x08364a10` tests `UTRSTAT0 & 0x178` (bits 3, 4, 5, 6, 8) and writes W1C at `0x08364a0c`; `uartc.c` and `y2linux-vpod` only implement bits `0..2` and ignore writes to `UTRSTAT`.
3. **Device-map &tsv errors:** `09-device-map.md` §2 had 7 wrong S5L8702 base addresses (`DMAC0/1`, `Timer/WDT`, `ATA`, `LCD/DISP`, `I2S0`, `USB OTG`, `I2C1`), missed `SHA1`/`MIU`/`AES`/`EDGEIC`/`ADM`/`EIC`/`RNG`/`Wheel 0x3C200000`/`UPHY`/`CLKCON`/`I2C0`/`Mikey 0x72`/`VPU-B`, and had 8 unowned holes in §14. `hardware/ipod-map.tsv` had 3 stale colliding `SYSTEM-MODEL.md` rows (`0x38200000` LCD, `0x38400000` I2S, `0x3C000000` IRQ). Additionally, `ipod-classic-firmware-research-main/architecture/MEMORY_MAP.md` contains wrong S5L8702 MMIO bases and must never be copied without cross-checking `rockbox-src`/`qemu-ipod-classic`.
4. **Live runner wedge & hot idle:** `runner-y2` (`f97efb5a`) is currently stuck at `pc=0x0F000880` (`PV_CL_RESTORE`, `cpsr=0x60000093`) at 99% CPU (`54.7 °C`), and `vpod-linux`'s `cpu.c:1043 -> s5l8702_tick()` also calls `clock_gettime()` every 64 guest instructions.
5. **RepriseOS extensions broken in code:** `s5l8702.c:5906` (`goto run;`) skips `argv[1] = cmd` setup for ops `1..18`; `wifi_state.c`/`bt_state.c` allocate 6–7 KiB stack buffers; `firmware/guest/classic-2.0.5/extensions/*.rvx` are stale relative to `repriseOS-extensions/` source.
6. **Input framing & exit wedge:** `podium-emulator.c` sends `@` + raw `touch_pos` where angle `90` = `'Z'` (triggers `g_hibernate = 1` in `machine.c:1241`), and `runner_stop()` runs up to 8.5 s before `iwp_close()`, leaving APT32F stuck in test mode.
7. **T0.10 Reference Oracle Licence Matrix (GPL-2.0 Runner Boundary):**
   - Compatible (GPL-2.0 / GPL-2.0-or-later / MIT / CC0): `rockbox-src`, `qemu-ipod-classic-main`, `retailos-y1-main`, `nugget-y1-main`, `Y2Linux-main` (per-file GPL-2/MIT), `Y2Reborn-main`, `S5Late-main`, `wInd3x-main`, `ipod-sysinfo-main`, `ipod-classic-firmware-research-main` (ignore `MEMORY_MAP.md`), `iPodLinux`/`podzilla2`, `rondo-main`.
   - Knowledge / external-tool only (GPL-3 / Apache-2 / Unlicensed / Custom NC — NEVER link/copy into `firmware/runner/`): `ipod-emulator-dev` (GPL-3.0; note it DOES model WM8758 + I2S + Piezo), `fliwheel` (GPL-3.0-or-later), `PodEmu-master` (GPL-3.0), `repriseos-main` (GPL-3.0, except MIT `eapp-sdk/eapp.h`), `ipod-things-main` (GPL-3.0), `iPodClickWheelRecomps-main` (GPL-3.0 except MIT `common/tools/`), `solar-main` (Apache-2.0), `clicky-master` (unlicensed/ARR), `Classy-main` (Custom Non-Commercial).

## Proposed
- Consolidate all clean code in `vpod-linux` (never deploy from `y2linux-vpod`, never push `games/clickwheel/*` to public `origin`).
- Fix `09-device-map.md`, `02-firmware-matrix.md`, `04-retail-and-reprise-internals.md`, `06-reference-implementations.md`, and `hardware/ipod-map.tsv` first.
- Fix the concrete production bugs in three verified batches (Batch 1: input framing, 64-insn syscall + `PV_CL_RESTORE` wedge, wheel clock/anchor/wrap, exit wedge, 33 ms `FRGO` delay/white pop-in; Batch 2: `uartc.c` `0x178` W1C + `dock.c` + FM audio, CS42L55/Timer-A piezo/30% clicker, RepriseOS `goto args;` + static buffers + `.rvx` rebuild; Batch 3: `dev_dwc2.c`/`usb_classic.c` + live passthrough toggle, Retail RTC Nov 2053 RE+fix, macOS `audio-mic-check` + `tools/verify` + `tools/coverage`).
- Re-test Rockbox `ipod6g` (R2) and `ipodvideo` (R3) on the live Y2 with panel + Mac camera + Mac mic captures, and use `tools/proof-mail` at every gate.

## Would falsify this
- Finding `uartc.c` `UTRSTAT 0x178` W1C still leaves `URXH` unread or exposes an iAP authentication failure on Lingo `0x00` `0x15`/`0x16`.
- Measuring `s5l8702_tick()` without `wheel_poll` still shows `wfi=0` / 99% CPU on an idle menu.
- Obtaining an official `ipod6g` binary for PodBox or RockPod (would allow R4.1/R4.2 Classic runs instead of Video-only).

## Limits (what I could not check)
- No macOS USB cable was connected to the Y2 or the real Classic (`johnj`), so live Finder/iTunes sync (E1–E8) and side-by-side Classic sweep comparison (T0.11) could not be executed in this audit.
- `tools/proof-mail` keychain item `vpod-proof-mail` is missing on this Mac (only dry-run / `.eml` file output is currently possible without the Gmail app password).
- `dev_soc.c`, `dev_bcm.c`, `podium-msc.c`, and `podium-library.c` were inspected via targeted reads/greps rather than full line-by-line audit.

## Addendum (2026-12-14 16:59Z) — Static REA: Hackaday #173985 Nano 3G NAND & Classic FM Auth v1.0
- **Hackaday #173985 (Nano 3G MLC NAND swap) vs Classic 2.0.5 `osos.bin`:**
  - Hackaday #173985 patches Nano 3G flash IDs and FTL/VFL geometry for larger TSOP-48 MLC NAND swaps on S5L8702 Nano 3G; it does not remove Classic's track-database ceiling.
  - Classic 2.0.5 `osos.bin` (load offset `0xAF98` -> VA `0x08000000`, verified via `reprise-full.txt`) contains **zero S5L8702 NAND FMI/VFL driver**:
    - `0x38A00000` literal at `0x08360bc8` belongs to `"MMC init failed"` / `"CE-ATA init failed"` (`0x08360bf0`), alongside ATA (`0x38700000`, 15+ literal pool refs).
    - `"NAND FLASH DRIVE"` (`0x08130d20`) sits in a tiny 32 MiB (`0x02000000`) hardcoded descriptor helper at `0x08130cbc`.
    - `"MaxTracks"` (`0x0814727c`) and `"default_cache_size"` (`0x08376030`) are `SysInfoExtended` XML plist keys reported to iTunes (`vCardWithJPEGSupported`, `MaxFileSizeInGB`, `MaxTracks`, `OEMA`), not a NAND/HDD toggle.
    - Classic's true track ceiling is the **64 MiB DRAM** footprint of `iTunesDB` in RAM (already liftable to **96 MiB** via `VPOD_CLASSIC_RAM_MB`), while vPod's ATA model already has zero spin-up delay.
- **Classic 2.0.5 FM Remote Auth (`0x08188ba4..0x08188d74` & `0x08189cf8..0x0818a0ac` in `reprise-full.txt`):**
  - `0x08188ba4` is the General-lingo `RetDevAuthenticationInfo` (`0x15`) handler. It compares `payload[0..1]` (`r8=major`, `r10=minor`) against `rec[+0x1c..+0x1d]`:
    - For auth v1.0 (`r8 == 1`), `0x08188c9c` checks `cmp r6, #2` (`payload_len == 2`), replies `AckDevAuthenticationInfo` (`0x16`) with status `0` (`0x08188ca4`), promotes state to `4` (`0x08188cf8`), and immediately sends **`GetDevAuthenticationSignature` (`0x17`)** (`0x08188d3c`).
    - Sending 4-section auth v2.0 cert bursts hits `0x08188d78`: `0x08188c44` checks `rec[+0x1c]` or section limits (`0x1f8` / staging size) and returns status `0x08`; meanwhile `0x08189cf8` rejects anything where `payload_len != 1`.
  - Combined with fixing `uartc.c` `UTRSTAT` (`0x178` IRQ bits + W1C at `+0x10`) so stock ISR `0x08364a10` drains `URXH` natively without `acc_queue_pump()` RAM hacks, replying with 2-byte auth v1.0 `{0x01, 0x00}` reaches `0x17` -> `0x18` -> `iap-auth-bypass.rvx` -> `0x19 status 0` -> Lingo `0x07` RF Tuner.
