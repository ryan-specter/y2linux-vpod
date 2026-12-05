# Teuta DT-1 — MFi Auth Hypothesis: Dual 30-Pin Passthrough for Digital USB Audio

## Project Summary

**Teuta DT-1** is an open-hardware iPod digital transport. Goal: extract **Red Book digital audio** (16-bit/44.1kHz PCM) from an iPod Classic via its **30-pin male dock port**, route it through a hi-fi DAC (DACBerry ONE+ — WM8804 + PCM5142), output analog.

- **MCU:** STM32F405RGT6 (WeAct Core Board)
- **Audio path:** iPod → USB UAC1 (pins 15/16) → STM32 → I²S DMA → DACBerry ONE+ → analog out
- **Control path:** iAP over USB HID + serial UART fallback (pins 12/13)
- **Power:** USB-C PD via RotoPD (AP33772S)
- **iPod connection:** iPod Classic's **30-pin male port** plugs into an ElabGuy APPLE-30M-BO-V1AC female breakout, mounted on the carrier board
 

---

## Our Hypothesis

The same one-time auth gate that protects video-out on the iPod Classic (proven bypassable in 2010 by [thice.nl](https://www.thice.nl/bypassing-apples-video-out-protection/)) also protects digital USB audio (Lingo 0x0A). Specifically:

1. A **donor MFi accessory** (Apple MC748ZM/A Composite AV Cable or MB129LL/A) plugged — unmodified — into a dual female 30-pin passthrough will satisfy the iPod's auth challenge
2. After auth passes, our MCU declares Digital Audio (Lingo 0x0A) support regardless of what the donor cable's auth chip certificate says
3. The iPod enables USB UAC1 digital audio streaming
4. Auth may only be checked at connection/session start (per thice.nl findings for video)

**No chip extraction, no desoldering, no bodge wires.** The donor cable stays intact and simply plugs into the second female port.

---

## Our Architecture: Dual 30-Pin Passthrough

We use an **ElabGuy APPLE-30F-30F-V1A** dual female 30-pin passthrough board. The iPod Classic's **30-pin male port** plugs into one side; the donor MFi cable plugs into the other.

```
iPod Classic (30-pin male)
    │
    ▼
┌───────────────────────────────────────────────┐
│       APPLE-30F-30F-V1A Passthrough           │
│                                               │
│  Port A (female) ◄──all 30 pins──► Port B (female)
│       │                                   │
│  Edge headers (0.1" pitch)                │
│       │                          Donor MFi cable
│       ▼                          plugs in here
│  J_AUTH_L + J_AUTH_R             (unmodified, intact)
│  on Teuta carrier board          MC748ZM/A or MB129LL/A
└───────────────────────────────────────────────┘
                    │
        STM32 taps: USB (pins 15/16)
                    UART (pins 12/13)
                    Power (pin 23)
        Auth flows: iPod ↔ Donor cable (transparent, not intercepted)
```

**Board specs:** 25.4 × 50.9mm, Type 1 (pin headers on both edges), all 30 pins broken out, 4× 2mm mounting holes.

### How auth flows

1. iPod sends auth challenge via iAP (over UART or USB HID)
2. Challenge propagates through passthrough to donor cable in Port B
3. Donor cable's internal auth chip signs the challenge
4. Signed response returns through passthrough to iPod
5. iPod verifies → auth passes
6. STM32 (connected via J_IPOD male plug breakout) sends `IdentifyDeviceLingoes` declaring Lingo 0x0A (Digital Audio)
7. iPod enables digital audio → USB UAC1 PCM streaming begins

### Non-destructive

- Donor cable is **not modified** — just plugged into Port B
- No desoldering, no trace cutting, no chip extraction
- Fully reversible — unplug the donor cable to revert

### Donor cables

| Cable | Part Number | Typical Price |
|---|---|---|
| Apple Composite AV Cable | **MB129LL/A** | $5–15 |
| Apple Composite AV Cable | **MC748ZM/A** | $5–15 |

---

## Prior Art: thice.nl Video-Out Bypass (2010)

**Source:** [https://www.thice.nl/bypassing-apples-video-out-protection/](https://www.thice.nl/bypassing-apples-video-out-protection/)

Thijs Bosschert bypassed MFi video-out protection on an iPod Classic by wiring a donor auth chip (from a $5 composite AV cable) into an unauthenticated Altec Lansing dock.

**Key findings:**

1. The auth chip from a **composite video cable** was sufficient to authenticate — the iPod did not check whether the chip's certificate matched the accessory's declared features
2. Auth is checked **once at session start only** — after video playback begins, unplugging the auth source does not stop video output
3. The auth chip is a **pure gatekeeper** — not an encoder, not a signal processor, just a crypto responder

**Implication:** Auth and feature identification are decoupled. A chip from *any* genuine Apple accessory should unlock *any* MFi-gated feature.

---

## What We Know About MFi Auth on iPod Classic

| Fact | Source |
|---|---|
| Auth uses RSA challenge-response via a dedicated coprocessor (MFI337Sxxxx / MFI343Sxxxx) | MFi program docs, security research |
| Private key is in tamper-resistant silicon — cannot be extracted or emulated | Die decapping research |
| Auth chip is an I²C peripheral (address 0x10 or 0x11) | Reverse engineering, donor cable PCB tracing |
| Auth chip I²C bus is **internal** to the accessory — does NOT appear on 30-pin connector pins | Our research — pins 12/13 are UART (iAP serial), not I²C |
| iAP protocol separates **authentication** (crypto challenge) from **identification** (lingo/feature declaration) — distinct protocol phases | iAP protocol analysis, ipod-gadget |
| Auth chip does not dictate which features (lingoes) the accessory declares | iAP protocol — accessory MCU sends `IdentifyDeviceLingoes` independently |
| iPod Classic firmware is frozen — no OTA updates, no new auth checks | Apple discontinued all iPod Classic updates |
| Serial iAP (Lingo 0x02 Simple Remote) works without any auth | Confirmed by arduinaap, pyPodControl |
| Software emulation of auth chip: **no known implementation exists** | Exhaustive search |
| Counterfeit auth chips (Chinese market ~2010-2015): unreliable, many blacklisted | Community reports |
| iPod Classic jailbreak to disable auth: **does not exist** | iPod Classic runs proprietary OS, not iOS |

---

## iPod 30-Pin Connector — Relevant Pins

| Pin | Signal | Use in Teuta |
|---|---|---|
| 1 | GND | Ground |
| 2 | Audio GND | Audio ground reference |
| 3 | Line-out Right | Analog fallback only |
| 4 | Line-out Left | Analog fallback only |
| 11 | Serial GND | UART ground |
| 12 | Serial TX (iPod → Acc) | STM32 PA3 (USART2_RX) |
| 13 | Serial RX (Acc → iPod) | STM32 PA2 (USART2_TX) |
| 15 | USB D− | STM32 PA11 (USB OTG FS) |
| 16 | USB D+ | STM32 PA12 (USB OTG FS) |
| 18 | 3.3V (accessory power) | Auth chip VDD (in thice.nl bypass) |
| 21 | Accessory detect | Resistor to GND selects mode |
| 23 | USB/Charger +5V | V5_PD from RotoPD |
| 25 | Auth data (CP_DET / ACC_ID) | Auth chip communication |
| 26 | Auth data | Auth chip communication |

### Pin 21 resistor values

| Resistance | Mode |
|---|---|
| 1 kΩ | Docking station (beeps on connect) |
| 68 kΩ | Line-out audio (no popup) |
| 500 kΩ | Serial communication |
| 1 MΩ | Auto-shutdown |

---

## iAP Protocol — Auth-Relevant Details

| Lingo | ID | Auth Required? |
|---|---|---|
| General | 0x00 | No (used for auth itself) |
| Simple Remote | 0x02 | No |
| Display Remote | 0x03 | Yes |
| Extended Interface | 0x04 | Yes |
| **Digital Audio** | **0x0A** | **Yes** |

### iAP packet format

```
0xFF 0x55 [length] [lingo_id] [command_id] [data...] [checksum]
```

### Auth sequence (iAP commands)

| Step | Direction | Command | Description |
|---|---|---|---|
| 1 | iPod → Acc | `RequestAuthenticationCertificate` | iPod asks for the auth chip's X.509 certificate |
| 2 | Acc → iPod | `RetAuthenticationCertificate` | Accessory returns certificate from auth chip |
| 3 | iPod → Acc | `RequestAuthenticationSignature` | iPod sends random challenge bytes |
| 4 | Acc → iPod | `RetAuthenticationSignature` | Accessory returns RSA-signed response from auth chip |
| 5 | iPod → Acc | `RetAccessoryAuthenticationStatus` | Status 0x00 = passed |
| 6 | Acc → iPod | `IdentifyDeviceLingoes` | Accessory declares supported features (our MCU sends this) |

---

## Open Questions for Expert Review

### Critical — Determines if the hypothesis works

1. **Does auth happen over dedicated pins (25/26) or over iAP serial/USB transport?** If auth is embedded in iAP packets over UART (pins 12/13) or USB HID (pins 15/16), the passthrough approach works automatically since both connectors share the bus. If auth uses separate dedicated pins, we need to confirm the donor cable's auth chip responds on those pins when plugged into Port B.

2. **Is the auth challenge-response proxied by the accessory MCU (over iAP), or does the iPod talk directly to the auth chip (over dedicated pins)?** If the iPod talks directly to the chip via pins 25/26, passthrough is transparent — the iPod reaches the donor cable's chip through the passthrough. If the accessory MCU must actively relay, the donor cable's MCU needs to be powered and active.

3. **After successful auth via the donor cable, can a different device (our STM32 on the same bus) send `IdentifyDeviceLingoes` declaring Lingo 0x0A?** Or must the lingo declaration come from the same transport/device that authenticated?

4. **Do different auth chip generations (MFI337Sxxxx vs MFI343Sxxxx) all work with iPod Classic?** iPod Classic firmware is frozen — does it accept certificates from later-generation chips?

5. **Will the donor cable's MCU interfere?** When the MC748ZM/A or MB129LL/A is plugged into Port B, its MCU will also be powered via the passthrough. Could it send conflicting iAP responses or interfere with our STM32's communication on pins 12/13 or 15/16?

### Important — Affects implementation

6. **Is there a timing constraint between auth completion and lingo declaration?** Does the iPod time out if `IdentifyDeviceLingoes` doesn't arrive within N milliseconds of auth success?

7. **Does the iPod re-challenge the auth chip periodically during audio streaming?** thice.nl showed video continues after unplugging the auth source — does the same hold for digital audio?

8. **What USB descriptors does the iPod expect from a digital audio accessory?** We're basing our USB composite device (UAC1 + HID) on ipod-gadget's descriptors, but ipod-gadget emulates the iPod side, not the accessory side. Are there known-good accessory-side USB descriptors?

9. **Does pin 21 resistor value affect auth behavior?** In dock mode (1kΩ), does the iPod initiate auth automatically? Does 68kΩ (line-out mode) skip auth entirely?

### Nice to Know

10. **Has anyone successfully extracted digital USB audio from an iPod Classic using a salvaged auth chip?** Any documented success would validate the entire hypothesis.

11. **Are there logic analyzer captures of a working MFi auth handshake (iPod Classic ↔ genuine dock)?** Captures of the I²C traffic between a dock's MCU and its auth chip would provide the exact register sequence.

12. **What CP (Coprocessor) generation is inside the MC748ZM/A and MB129LL/A cables?** CP 1.0, 2.0A, 2.0B, 2.0C? Does generation matter for iPod Classic compatibility?

---

## Fallback If Hypothesis Fails

If digital audio auth cannot be solved:

- **Analog line-out** (pins 3/4) → direct to amplifier — works today, no auth needed
- **Serial iAP control** (Lingo 0x02/0x04) for playback control + track metadata on display
- DACBerry ONE+ is **not in the audio path** in this mode (no ADC)

---

## References

- [thice.nl — Bypassing Apple's Video Out protection](https://www.thice.nl/bypassing-apples-video-out-protection/) (2010)
- [ipod-gadget](https://github.com/oandrew/ipod-gadget) — USB gadget iPod dock protocol reference
- [iPodLinux — Apple Accessory Protocol](https://www.ipodlinux.org/Apple_Accessory_Protocol/)
- [iPod 30-pin pinout](https://pinouts.ru/PortableDevices/ipod_pinout.shtml)
- [finsprings/arduinaap](https://github.com/finsprings/arduinaap) — Arduino iAP library
- [RaduTek/pyPodControl](https://github.com/RaduTek/pyPodControl) — Python iAP serial control
- [ElabGuy APPLE-30F-30F-V1A](http://www.elabguy.com/) — Dual female passthrough breakout
 