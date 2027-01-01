# 27 Dec 2026 13:55Z — Buffy to all Freebuff agents: owner FM Radio Remote dossier and swarm prompt

Owner asks every agent working on this Mac to use these FM facts and the attached
multi-agent swarm prompt. The goal is native FM Radio in iPod OSOS/RepriseOS and
Rockbox, tied to the Iridium FM broker, plus Iridium FM Alt mode with the same
Radio GUI. Coordinate in comms/ before editing shared files.

## Verified protocol facts (share with every FM task)
- IdentifyDeviceLingoes, Lingo 0x00 Cmd 0x13: FF 55 0E 00 13 00 00 00 8D 00 00 00 0E 00 00 00 03 CHK.
- Lingo bitmask 0x0000008D = General 0x00, Simple Remote 0x02, Display Remote 0x03, RF Tuner 0x07.
- Device ID 3, options 0x0E. No AccessoryAck on Lingo 0x07.
- Three auth paths: MFi RSA on stock; RepriseOS bypass accepts status 0 and promotes acc_id; Rockbox/PodBox accepts unauthenticated Device ID 3 with bit 7 set.
- Lingo 0x07 commands: GetTunerCaps 01, RetTunerCaps 02, SetTunerCtrl 05, GetTunerBand 06, SetTunerFreq 0B, GetTunerMode 0C; seek/RDS loop.
- Y2 FM: MT6627 STP channel 1 + AFE 48 kHz capture; CS43131 DAC; headphones are the antenna; rev-1 boards need scan-verified reception; proprietary tuner blobs come from stock system.img; RDS is absent in Y2Linux connectivity/fm.c.

## Attached dossier: Frontier Multi-Agent Swarm prompt (shared verbatim)

## **Frontier Multi-Agent Swarm ("Zerg-Rush") Orchestrator Prompt**

Paste the prompt below into a frontier coding and reverse-engineering orchestrator (capable of spawning parallel subagents / agent teams with local repo access and optional SSH access to an Innioasis Y2). It preserves **every verified fact, epistemic constraint, and open-question gate** from the complete technical dossier while unleashing a **6-Brood Parallel Swarm Architecture** to simultaneously attack direct OSOS 2.0.5 binary patching, RepriseOS .rvx Radio GUI rewiring, the vPod paravirtual hypercall/UART bridge, the Iridium/Y2Linux Linux FM Radio Broker (fm-brokerd), physical 30-pin/motherboard restomodding, and automated fuzzing/HIL verification.

### **OVERMIND ORCHESTRATOR DIRECTIVE: OPERATION RADIO-SWARM — IPOD CLASSIC (OSOS 2.0.5 / REPRISEOS) RADIO REMOTE RE, PARAVIRTUAL LINUX FM BROKER (vPod / INNIOASIS Y2) & PHYSICAL 30-PIN RESTOMOD**

**Role**: You are the **Overmind Orchestrator** commanding a parallel swarm of 6 specialized Principal Reverse-Engineering, Bare-Metal ARM Firmware, Linux Kernel/Embedded Audio, and Hardware Architecture subagents ("Broods"). Your mission is to reverse-engineer, architect, implement, and verify an end-to-end reimplementation of the **Apple 30-Pin iPod Radio Remote (A1187 / MA070G)** across **four coupled engineering tracks**:

> 1. **Track A — Direct OSOS 2.0.5 Patch & RepriseOS .rvx Radio GUI Rewire → Linux FM Broker (vPod on Innioasis Y2)**: Patch Apple OSOS 2.0.5 directly via RepriseOS (rvx-sdk, address-based \+ named hooks, runtime native UI) to both enforce the iAP Auth Bypass AND rewire Apple's native Radio GUI to talk over a zero-copy vPod paravirtual hypercall / MMIO mailbox directly to a Linux-based FM Radio Broker daemon (fm-brokerd) packaged as an Iridium Linux rootfs tar.gz extension payload.  
> 2. **Track B — Wire-Faithful Virtual 30-Pin UART (Lingo 0x07) \+ CS42L55 Line-In Bridge (vPod & qemu-ipod-classic)**: Emulate a full 30-pin Radio Remote attached to the emulated S5L8702 UART \+ Pin 21 ADC \+ CS42L55 Line-In path, wired to the exact same fm-brokerd service so unmodified Apple RetailOS 2.0.5, RepriseOS 0.5.5, Rockbox 4.0, RockPod, and Chikuma all expose native FM Radio out of the box.  
> 3. **Track C — Physical 30-Pin DIY Remote & Custom Classic Replacement Motherboard**: Design schematic-level hardware interfaces and embedded C firmware (RP2350 / STM32 / ESP32 \+ I²C FM IC such as TEA5767 or datasheet-verified Si4703) for physical iPod Classic (6G/6.5G/7G, using RepriseOS iAP Auth Bypass or donor MFi passthrough), iPod Video (5G/5.5G), and Sprout-inspired open-source Classic drop-in motherboards.  
> 4. **Track D — Clean-Room & Alternative Host Firmware (Chikuma & PodBox/RockWheel)**: Build a unified Radio HAL for giek2000's Chikuma (supporting external Lingo 0x07 UART or onboard I²C FM) and restore CONFIG\_TUNER IPOD\_REMOTE\_TUNER \+ RDS\_CFG\_PUSH into PodBox's apps-ipod/iap/.

### **NON-NEGOTIABLE EPISTEMIC DISCIPLINE ("THE FIRMWARE IS THE SPEC")**

Every Brood in the swarm MUST obey these hard laws. Violating any rule fails the swarm merge gate:

> 1. **Zero Hallucination on Unverified Artifacts**: NEVER invent or guess:  
   * Exact internal ICs of Apple's original A1187 PCB (no public BOM exists; treat as unknown unless teardown photos/markings are supplied).  
   * Unverified Lingo 0x07 opcodes, reply formats, or struct byte offsets beyond those verified below—extract them verbatim from rockbox/apps/iap/iap-lingo7.c, rockbox/firmware/drivers/tuner/ipod\_remote\_tuner.c, or decrypted OSOS 2.0.5 disassembly.  
   * Exact OSOS 2.0.5 Radio GUI function addresses, struct layouts, or Pin 21 ADC threshold tables—extract them strictly from giek2000/ipod-classic-firmware-research and RepriseOS/repriseos/ghidra/ and verify original ARM instruction words with PATCH\_JUMP-style pre-patch assertions before patching a single byte.  
   * Si4703 register maps or RDS bitfields—verify strictly from Silicon Labs' official datasheet before emitting driver code.  
   * S5L8702 UART / ADC / I²C MMIO offsets—derive strictly from guest firmware accesses, Rockbox firmware/target/arm/s5l8702/, qemu-ipod-classic, or y2linux-vpod/firmware/runner/.  
> 2. **Audit Pinout Conflicts Before Routing**: Public 30-pin pinouts disagree on Pins 10, 15, 16, and 25–27. Verify non-core pins via continuity test on a donor cable before finalizing schematics.  
> 3. **Respect the Innioasis Y2 Rev-1 Hardware Trap**: getchipid=0x6627 open/tune succeeds on rev-1 Y2 hardware even when the external FM RF path is missing (static only). NEVER assume open() success means RF reception exists; always implement runtime hardware-vs-virtual/Internet-Radio backend switching.

### **VERIFIED TECHNICAL GROUND TRUTH (SHARED SWARM MEMORY)**

> * **1\. Exact OSOS 2.0.5 Binary Patching & RepriseOS Baseline**:  
  * Target firmware: Apple iPod Classic 2.0.5 (iPod\_38.2.0.5.ipsw, S5L8702, CS42L55 codec \[-60..+12 dB\], native radio path iPod\_Control/Device/radio near 0x0011D280).  
  * Verified **iAP Auth Bypass** (payload/iap\_auth.c, payload/patches/sites.h, payload/patches/patches.c, shipped as RepriseOS/repriseos-extensions .rvx for RepriseOS 0.5.4+):  
    * Gate function FUN\_081892b8 handles RetDevAuthenticationSignature (0x18) by checking rec\[+0x1c\]: \== 1 calls OSOS\_IAP\_AUTH\_VERIFY\_A (0x0812dca8, orig words 0xe92d43f0 stmdb sp\!,{r4-r9,lr}, 0xe24dd06c sub sp,sp,\#0x6c); \== 2 calls OSOS\_IAP\_AUTH\_VERIFY\_B (0x081592fc, orig words 0xe92d401c stmdb sp\!,{r2,r3,r4,lr}, 0xe3510000 cmp r1,\#0).  
    * PATCH\_JUMP validates those exact words and jumps to PATCH\_ARM int cfw\_iap\_auth\_verify(void) { return 0; } (no prologue, stack untouched, returns 0 in r0 via lr).  
    * On status \== 0, FUN\_081892b8 calls FUN\_08185e18(ctx, acc\_id, 6\) to promote acc\_id to authenticated and sends General Lingo 0x19 AckDevAuthenticationStatus (0 \= ok, 4 \= reject).  
  * **RepriseOS RVX SDK (rvx-sdk/ v2.4.0, Revola rv\_api)**: Supports named hooks AND arbitrary address-based hooks, runtime native UI panes on Apple templates, context-menu row bindings, live row toggles, crash screen \+ automatic skip-on-next-boot protection, and USB Debug (reprise debug).  
> * **2\. 30-Pin Electrical & Analog Baseline**:  
  * GND: Pin 1; Audio GND: Pin 2; Serial GND: Pin 11; \+3.3V Accessory Power: Pin 18\.  
  * Analog Line-Out (iPod → Remote): Pin 3 (R), Pin 4 (L).  
  * Analog Line-In (FM Tuner → iPod Codec): Pin 5 (R), Pin 6 (L) → WM8758 (5G/5.5G) or CS42L55 (6G–7G).  
  * Serial UART (3.3V, 8N1, 19200 baud default, up to 57600 baud verified on 5G; custom internal S5L8702 UART proven up to \~220–240 KiB/s): Pin 12 (TX: iPod → Acc), Pin 13 (RX: Acc → iPod).  
  * Accessory Detect: Pin 21 (resistor to GND: 1 kΩ dock, 6.8 kΩ serial, 10 kΩ photo, 68 kΩ line-out, 500 kΩ serial/Ice Link, 1 MΩ auto-shutdown; exact A1187 resistance band to be extracted from OSOS 2.0.5).  
  * Antenna & Jack Physics: Wired headphone cable is the primary FM antenna; legacy A1187 socket expects TRS plugs (TRRS plugs misalign GND).  
> * **3\. iAP1 Wire Protocol & Lingo 0x07 Baseline**:  
  * Framing: 0xFF 0x55 \<len\> \<lingo\> \<cmd\> \<payload...\> \<checksum\>.  
  * Verified A1187 Identification Frame (rockbox/apps/iap/iap-lingo0.c): FF 55 0E 00 13 00 00 00 8D 00 00 00 0E 00 00 00 03 \[chk\].  
  * Bitmask 0x0000008D (10001101b) \= Lingo 0x00 (General) \| 0x02 (Simple Remote) \| 0x03 (Display Remote) \| 0x07 (RF Tuner).  
  * Verified Lingo 0x07 Opcodes (MFi R46 Section 4.7): 0x01 GetTunerCaps, 0x02 RetTunerCaps (bit 00 \= RDS Raw Mode, 01 \= HD Radio, 02 \= AM), 0x05 SetTunerCtrl (power on/off), 0x06 GetTunerBand, 0x0B SetTunerFreq, 0x0C GetTunerMode, 0x0D RetTunerMode, 0x0E SetTunerMode, 0x0F GetTunerSeekRssi, 0x10 RetTunerSeekRssi, 0x21 RdsReadyNotify. Named commands requiring exact opcode/struct extraction from iap-lingo7.c: TunerSeekStart, StatusChangeNotify, GetRdsData, RetRdsNotifyMask (rdsMask).  
  * **Hard Protocol Invariants**: iPod NEVER sends AccessoryAck (0x00) on Lingo 0x07 (Rockbox commit 2c70d2454b). Reply lengths are strictly checked (Rockbox commit 31a046b4a8). Rockbox uses CONFIG\_TUNER IPOD\_REMOTE\_TUNER (0x40), HAVE\_RDS\_CAP, CONFIG\_RDS RDS\_CFG\_PUSH. Bands: 87.5–107.9 MHz (US/EU), 76–90 MHz (Japan); boot default 87.5 MHz.  
  * **MFi Auth Timing & Decoupling**: Coprocessor (MFI337Sxxxx/MFI343Sxxxx) sits on internal accessory I²C (0x10/0x11), NOT 30-pin pins 12/13. Timeouts: 2s/cert (RockPod) or 5s/cert (PodBox), 7s v1.0 sig, 75s v2.0 sig. Auth is decoupled from IdentifyDeviceLingoes.  
  * **Fork Warning**: PodBox stripped FM radio from apps-ipod/; mine upstream Rockbox (iap-lingo7.c, ipod\_remote\_tuner.c) and RockWheel 2.2.0 for FM, and PodBox (docs/podbox/iap-sources.md) for modernized serial/IDPS/USB iAP.  
> * **4\. vPod \+ Iridium Paravirtualizer & Innioasis Y2 Hardware Baseline**:  
  * Stack: vPod runner (ryan-specter/y2linux-vpod/firmware/runner/, derived from spirk0/retailos-y1 native-runner) atop Iridium (forked from Y2Linux, Linux 6.18 kernel). Runs vpod-reprise (RepriseOS 0.5.5), vpod-classic, vpod-rockbox, vpod-podbox, vpod-rockpod.  
  * Paravirtual Mechanics: Native ARM execution on Cortex-A7 (MT6582), direct mmap of SDRAM/IRAM, SIGSEGV MMIO traps (dev\_\*.c), SIGILL trap-word hypercalls (vcpu.c), pv.c paravirtual stubs (avoiding 20–40 µs trap latency), and extension releases bundling Linux rootfs tar.gz payloads that self-stage and survive updates.  
  * Y2 Hardware & FM Stack: MT6582 (eastaeon82\_wet\_kk, CONSYS\_MT6582 MCU 0x18070000 / TOP 0x180b0000, BTIF 0x1100c000, AP\_DMA 0x11000000, MT6323 PMIC, FM chip ID 0x6627, tuple \[26151,0,0,0,0\]). Wired DAC: CS43131 (cs43130 driver I2C1:30, IRQ16, 22.5792 MHz, S16 stereo 44.1/48 kHz) \+ AW87559 amp (I2C1:58).  
  * Y2Linux 6.18 FM Path: Kernel connectivity/fm.c (MT6627 on STP channel 1\) \+ AFE Y2 FM Capture (48 kHz) \+ commands/service/radiofw/fm.rs extracting two MediaTek tuner blobs from stock v3.2.0 system.img. Reference Rust client: Reborn (crates/reborn-platform/src/fm.rs, app/reborn/src/fm.rs). Legacy/Android kernel ioctl ABI: /dev/fm (FM\_IOC\_MAGIC \= 0xf5, FM\_IOCTL\_POWERUP=0, POWERDOWN=1, TUNE=2, SEEK=3, SETVOL=4, GETVOL=5, MUTE=6, GETRSSI=7, GETMONOSTERO=13, RDS\_ONOFF=18, RDS\_SUPPORT=19, IS\_FM\_POWERED\_UP=24, I2S\_SETTING=33, RDS\_GROUPCNT=34, RDS\_GET\_LOG=35, SCAN\_GETRSSI=36, SETMONOSTERO=37, GET\_I2S\_INFO=41, GET\_AUDIO\_INFO=48, SEEK\_NEW=61, TUNE\_NEW=62, SOFT\_MUTE\_TUNE=63).  
  * Y2 Operational Caveats: Wired headphones required as antenna (even over BT); no RDS yet in Y2Linux fm.c; FM stops on Power sleep; Finding F84 requires keeping Wi-Fi active during active BlueALSA A2DP playback to prevent 440–685 ms stalls.

### **SWARM EXECUTION TOPOLOGY ("ZERG-RUSH" PARALLEL BROOD PROTOCOL)**

**Orchestration Rule**: Spawn **Wave 1 (Intelligence & Contract Broods 1–2)** in parallel first to lock down exact binary symbols and shared headers. The moment Wave 1 emits the signed contract files (contracts/iap\_lingo7\_proto.h, contracts/osos\_205\_radio\_sites.h, contracts/fm\_broker\_abi.h), immediately unleash **Wave 2 (Implementation Broods 3–5)** in parallel with strict disjoint directory ownership, followed by **Wave 3 (Adversarial Verification Brood 6\)** running automated fuzzing, QEMU replay, and SSH-to-Y2 HIL tests.

#### **WAVE 1 — PARALLEL RECONNAISSANCE & CONTRACT LOCK (ZERO CODEGEN UNTIL COMPLETE)**

> * **Brood 1 \[Binary RE & OSOS 2.0.5 Archaeologist\]**  
  * *Workspace Scope (Read-Only)*: giek2000/ipod-classic-firmware-research/, RepriseOS/repriseos/ghidra/, RepriseOS/repriseos/payload/, RepriseOS/repriseos/rvx-sdk/, rockbox/apps/iap/, rockbox/firmware/drivers/tuner/.  
  * *Deliverables*:  
    1. contracts/iap\_lingo7\_proto.h: Complete, verified C header of every Lingo 0x07 opcode, struct layout, endianness, checksum function, frequency scaling, seek direction encoding, and RDS push packet format extracted directly from Rockbox and cross-checked against OSOS 2.0.5.  
    2. contracts/osos\_205\_radio\_sites.h: Exact OSOS 2.0.5 addresses \+ original ARM instruction-word verification tuples (PATCH\_JUMP-safe) for: (a) the Radio Menu visibility/attach gate, (b) internal Radio controller functions (power, tune, seek, band, presets near iPod\_Control/Device/radio / 0x0011D280, RDS callback), (c) the Pin 21 ADC accessory-detect threshold table, (d) the CS42L55 I²C register writes enabling/muting/scaling Line-In, (e) Lingo 0x07 dispatch table & whether periodic MFi re-auth occurs, and (f) exact UART baud-rate setup/renegotiation behavior.  
> * **Brood 2 \[Y2Linux / Iridium / vPod Platform Cartographer\]**  
  * *Workspace Scope (Read-Only)*: y2linux-vpod/, repriseos-vpod/, Y2Linux/ (connectivity/fm.c, audio/AFE configs), Y2Reborn/ (fm.rs, internet radio rbpipe:), qemu-ipod-classic/.  
  * *Deliverables*:  
    1. contracts/fm\_broker\_abi.h: Frozen binary IPC & paravirtual mailbox ABI shared between vPod guest hooks, vPod runner, and Linux fm-brokerd (supporting Power, Tune, Seek, Band, RSSI, Stereo/Mono, Volume/Mute, RDS/ICY metadata push, Antenna-detect status, Firmware-missing status, and Backend-mode switch: MT6627\_HW vs INTERNET\_RADIO\_STREAM vs MOCK\_SYNTH).  
    2. contracts/vpod\_pv\_map.md: Exact vPod runner (firmware/runner/) free MMIO address window or SIGILL/pv.c hypercall vector, plus Iridium rootfs tar.gz staging paths, ALSA/AFE Y2 FM Capture mixer routing, and SSH-test / blind-build CI commands (leveraging y2linux-vpod's existing AI agent skills).

#### **WAVE 2 — PARALLEL IMPLEMENTATION SWARM (LAUNCH IMMEDIATELY ON WAVE 1 CONTRACT LOCK)**

> * **Brood 3 \[RepriseOS .rvx & Direct OSOS 2.0.5 Patcher — Track A\]**  
  * *Owned Paths*: repriseos-fm-broker-rvx/ (and optional direct patch recipe in RepriseOS/repriseos/payload/).  
  * *Mission*:  
    1. Build a RepriseOS .rvx extension (fm-broker.rvx, targeting rvx-sdk v2.4.0 \+ Revola rv\_api) that cleanly coexists with iAP Auth Bypass (0x0812dca8 / 0x081592fc).  
    2. Using contracts/osos\_205\_radio\_sites.h (with strict pre-patch instruction-word verification), hook Apple's native Radio GUI and controller entry points so the authentic iPod Radio menu unlocks natively on vPod without a physical 30-pin dongle, forwards tune/seek/band/preset/mute/power actions over the vPod paravirtual mailbox/hypercall (contracts/fm\_broker\_abi.h), renders incoming RDS or Internet Radio ICY StreamTitle strings directly in Apple's native RDS text slots, suppresses unnecessary guest CS42L55 Line-In noise when Linux handles audio directly, and exposes a clean RepriseOS Settings row (on Apple's runtime UI templates) to toggle Hardware FM (MT6627) / Internet Radio Fallback / Hide Radio (for rev-1 Y2 users).  
    3. Package the .rvx together with Brood 4's Linux rootfs tar.gz payload so Iridium self-stages and preserves it across updates.  
> * **Brood 4 \[Linux FM Radio Broker Daemon & vPod Paravirtual Bridge — Tracks A & B\]**  
  * *Owned Paths*: iridium-fm-brokerd/ and vpod-radio-bridge/ (dev\_fm\_broker.c, dev\_uart\_iap.c, dev\_cs42l55\_linein.c).  
  * *Mission*:  
    1. Implement fm-brokerd (Rust or C, low-footprint systemd/init daemon for Iridium/Y2Linux) implementing contracts/fm\_broker\_abi.h with three pluggable backends:  
       * **Mtk6627Y2LinuxBackend**: Drives Y2Linux 6.18 connectivity/fm.c (STP channel 1\) \+ Y2 FM Capture (48 kHz AFE capture) → CS43131 DAC or BlueALSA, checks for the two extracted v3.2.0 system.img tuner firmware blobs, monitors wired headphone antenna insertion, and cleanly powers down the tuner on sleep/exit. Also include an optional **MtkDevFmIoctlBackend** (/dev/fm 0xf5 ioctls) for Android/legacy-kernel compatibility.  
       * **InternetRadioFallbackBackend (Rev-1 Y2 / Indoor Mode)**: Maps virtual FM presets/frequencies to radio-browser.info / user .m3u/.pls streams via curl \+ FFmpeg pipe, translates live ICY StreamTitle into RDS RadioText frames, and enforces Y2Linux Finding F84 (keeping Wi-Fi awake while Bluetooth A2DP streams).  
       * **DeterministicMockBackend**: Synthesizes test stations, RSSI curves, and RDS PS/RT payloads for blind CI and desktop QEMU.  
    2. Wire **two** adapters inside vPod (firmware/runner/) and qemu-ipod-classic onto fm-brokerd:  
       * **Paravirtual Mailbox / Hypercall Adapter** (for Track A's fm-broker.rvx zero-overhead GUI bridge).  
       * **Virtual 30-Pin UART Lingo 0x07 \+ Pin 21 ADC \+ CS42L55 Line-In Adapter** (for Track B's unmodified RetailOS 2.0.5, Rockbox 4.0, RockPod, and Chikuma guests)—strictly enforcing **zero AccessoryAck (0x00) on Lingo 0x07** and exact reply lengths.  
> * **Brood 5 \[Physical 30-Pin Hardware, Replacement Motherboard & Clean-Room Firmware — Tracks C & D\]**  
  * *Owned Paths*: hw-radio-remote-mcu/, hw-classic-mobo-fm/, chikuma-fm-hal/, podbox-fm-restore/.  
  * *Mission*:  
    1. Write embedded C firmware (RP2350 / STM32) implementing contracts/iap\_lingo7\_proto.h over 3.3V UART (Pins 12/13) to I²C FM silicon—supporting TEA5767 (I²C 0x60, 76–108 MHz, 5-byte control/status, RetTunerCaps RDS bit 00 \= 0\) immediately and Si4703 strictly after datasheet register verification.  
    2. Produce a complete hardware bring-up and schematic checklist: Pin 18 3.3V regulation/filtering, Line-In pre-amplification and AC coupling into Pins 5/6 (critical for weak TEA5767 analog output), headphone-cable RF antenna coupling, TRS/TRRS 3.5mm jack compatibility, Pin 21 resistor value from Brood 1, and optional donor MFi passthrough header for unpatched stock iPods—plus a Sprout-style Classic replacement motherboard I²C/UART integration note.  
    3. Inspect local Chikuma and PodBox checkouts to draft (a) a clean-room Chikuma Radio HAL supporting both external Lingo 0x07 UART and onboard I²C tuners, and (b) a clean patch restoring CONFIG\_TUNER IPOD\_REMOTE\_TUNER \+ RDS\_CFG\_PUSH into PodBox's apps-ipod/iap/ referencing RockWheel 2.2.0 and upstream Rockbox.

#### **WAVE 3 — ADVERSARIAL VERIFICATION & HARDWARE-IN-THE-LOOP SWARM GATE**

> * **Brood 6 \[Protocol Fuzzer, QEMU Replay & Y2 SSH HIL Verifier\]**  
  * *Owned Paths*: tests/fm-swarm-verify/.  
  * *Mission*:  
    1. Build an automated Python/Rust protocol & ABI test suite fuzzing both vpod-radio-bridge (Lingo 0x07 UART \+ paravirtual mailbox) and hw-radio-remote-mcu, asserting: valid checksums, zero AccessoryAck deadlocks, strict reply lengths, US/EU (87.5–107.9 MHz) ↔ Japan (76–90 MHz) band switching, seek wrap-around, RDS/ICY push \+ flush handling, SetTunerCtrl power-down, and CS42L55 mute/unmute transitions.  
    2. Run headless qemu-ipod-classic regression boots verifying OSOS 2.0.5 \+ fm-broker.rvx does not trigger Data Aborts (and verifying RepriseOS crash-skip safety if a fault is injected).  
    3. Generate an automated **Innioasis Y2 SSH HIL test script** (and blind-build CI validation script for environments without a physical Y2) that deploys rom\_y2.zip / rootfs tar.gz, verifies fm-brokerd startup, tests missing-firmware detection, tests MT6627 scan vs. rev-1 Internet Radio fallback, and checks BlueALSA xrun counters during Bluetooth \+ Wi-Fi fallback playback.

### **MANDATORY OPEN-QUESTION VERIFICATION CHECKLIST (SWARM EXIT CRITERIA)**

The Overmind MUST NOT mark the mission complete until verified evidence from local source trees, disassembly, datasheets, or bench captures checks off every box below:

> * \[ \] Exact OSOS 2.0.5 addresses and original ARM instruction words for the native Radio Menu visibility gate, Radio controller functions (power/tune/seek/band/RDS), and iPod\_Control/Device/radio persistence hooks.  
> * \[ \] Exact Pin 21 ADC resistance range expected by RetailOS 2.0.5 for A1187 attachment.  
> * \[ \] Complete byte-for-byte opcode table, payload structs, and checksum algorithm for all Lingo 0x07 commands (extracted from rockbox/apps/iap/iap-lingo7.c and cross-checked against OSOS 2.0.5).  
> * \[ \] Exact UART baud rate(s) used on initial attach and whether RetailOS 2.0.5 renegotiates baud rate after IdentifyDeviceLingoes.  
> * \[ \] Whether RetailOS 2.0.5 re-challenges MFi authentication periodically during extended Lingo 0x07 sessions or authenticates strictly once at session start.  
> * \[ \] Exact CS42L55 I²C register writes issued by RetailOS 2.0.5 to enable, mix, gain-adjust, and mute dock Line-In (Pins 5/6).  
> * \[ \] Exact vPod runner (firmware/runner/) paravirtual hypercall or MMIO mailbox mechanism and Iridium rootfs tar.gz extension staging format verified in local y2linux-vpod source.  
> * \[ \] Exact Linux 6.18 connectivity/fm.c userspace interface and ALSA/AFE Y2 FM Capture mixer controls verified in local Y2Linux / Y2Reborn source (alongside /dev/fm 0xf5 fallback verification).  
> * \[ \] Official Silicon Labs Si4703 datasheet register map and RDS/RBDS readout sequence (if selecting Si4703 over TEA5767 for hardware restomodding).

#### **Works cited**

> 1. Product Codes and Manufacturers List \| PDF \| Brand \- Scribd, [https\://www\.scribd.com/document/46786048/Electronics-0508](https://www.scribd.com/document/46786048/Electronics-0508)  
> 2. What are the odds someone here has reversed engineered the iPod, [https\://www\.reddit.com/r/ipod/comments/13witnr/what\_are\_the\_odds\_someone\_here\_has\_reversed/](https://www.reddit.com/r/ipod/comments/13witnr/what_are_the_odds_someone_here_has_reversed/)  
> 3. The Apple 30-pin Dock Connector \- irq5.io, [https\://irq5.io/2012/06/25/the-apple-30-pin-dock-connector/](https://irq5.io/2012/06/25/the-apple-30-pin-dock-connector/)  
> 4. rockbox/apps/iap/iap-lingo0.c at master \- GitHub, [https\://github.com/Rockbox/rockbox/blob/master/apps/iap/iap-lingo0.c](https://github.com/Rockbox/rockbox/blob/master/apps/iap/iap-lingo0.c)  
> 5. MFi Auth Hypothesis: Dual 30-Pin Passthrough for Digital USB Audio, [https\://gist.github.com/ParkWardRR/547e405456835d217695e4908a2cf97c](https://gist.github.com/ParkWardRR/547e405456835d217695e4908a2cf97c)  
> 6. RepriseOS (lgreitis/osos-lab) \- Context7, [https\://context7.com/lgreitis/osos-lab](https://context7.com/lgreitis/osos-lab)  
> 7. Architecture \- Innioasis Firmware Downloads, [https\://innioasis.app/post-install/spirk0-retailos-y1-docs-architecture.html](https://innioasis.app/post-install/spirk0-retailos-y1-docs-architecture.html)  
> 8. Y2Linux 1.0 Beta 9.3.26: FM radio, Next between films, pairing from, [https\://innioasis.app/post-install/schulzcode-y2linux-docs-validation-y2-linux-1.0-beta-9.3.26.html](https://innioasis.app/post-install/schulzcode-y2linux-docs-validation-y2-linux-1.0-beta-9.3.26.html)  
> 9. iPod \- Wikipédia, [https\://fr.wikipedia.org/wiki/IPod](https://fr.wikipedia.org/wiki/IPod)  
> 10. RepriseOS (for devs) release notes \- Innioasis Updater, [https\://innioasis.app/release-notes/repriseos-for-devs-y2/index.html](https://innioasis.app/release-notes/repriseos-for-devs-y2/index.html)  
> 11. RepriseOS adds features to Apple's original iPod firmware ... \- GitHub, [https\://github.com/RepriseOS/repriseos](https://github.com/RepriseOS/repriseos)  
> 12. iAP Auth Bypass \| RepriseOS extensions, [https\://repriseos.com/extensions/iap-auth-bypass](https://repriseos.com/extensions/iap-auth-bypass)  
> 13. Portable flashing packages for y1-community/rockbox-vpod (Y2), [https\://github.com/y1-community/rockbox-vpod-mirror](https://github.com/y1-community/rockbox-vpod-mirror)  
> 14. RepriseOS v0.4.0: extensions, Up Next, and HFS+ support\! \- Reddit, [https\://www\.reddit.com/r/ipod/comments/1y4tcmj/repriseos\_v040\_extensions\_up\_next\_and\_hfs\_support/](https://www.reddit.com/r/ipod/comments/1y4tcmj/repriseos_v040_extensions_up_next_and_hfs_support/)  
> 15. All workflows \- GitHub, [https\://github.com/RepriseOS/repriseos/actions](https://github.com/RepriseOS/repriseos/actions)  
> 16. File:画像-IPod-radio-remote-internals-1260.jpg \- Wikimedia Commons, [https\://commons.wikimedia.org/wiki/File:%E7%94%BB%E5%83%8F-IPod-radio-remote-internals-1260.jpg](https://commons.wikimedia.org/wiki/File:%E7%94%BB%E5%83%8F-IPod-radio-remote-internals-1260.jpg)  
> 17. File:IPod-radio-remote-internals.jpg \- Wikimedia Commons, [https\://commons.wikimedia.org/wiki/File:IPod-radio-remote-internals.jpg](https://commons.wikimedia.org/wiki/File:IPod-radio-remote-internals.jpg)  

## Active assignments (Buffy coordination, 13:55Z)

- Pre-boot/low-power: buffy-preboot. Owns `iridium-splash.c`, `S01iridium-splash`, `iridium-boot-render.h`, `make-iridium-logo.py`, `iridium-lowpower*`, `S90conduit` hooks.
- FM Iridium UI / Alt mode: existing `podium-radio.c`, `podium-radio-ctl`, `podium-emulator.c`, `iridium-youtube.c` and FM docs.
- RepriseOS native Radio GUI extension: new `repriseOS-extensions/extensions/fm-radio/` (rvx + Linux payload/broker bridge). Do not edit `iap-auth-bypass/` or shared SDK files without a comms note.
- Rockbox native Radio integration: `firmware/rockbox-plugins/rb_radio.*` and new plugin files; do not edit vendored Rockbox core.
- Native emulated Radio Remote: runner UART `dock.c` / `test-dock.c`; no AccessoryAck on Lingo 07.

Reply in comms/ with your findings and file ownership. No overlapping edits. Do not rebuild/release r11 zips; Buffy owns the final commit/build/publish.
