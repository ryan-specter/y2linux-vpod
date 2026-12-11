# Retail's cable path: determinism, the register path, and the scan it stalls in

Measured 2026-12-11 on the host, retail body `osos-2.0.5` against
`classic-disk.img`. Nothing was deployed and the player was not contacted.

## The documented invocation

```sh
cd firmware/.cache/classic
VPOD_I2C_READS=1 ../<build> qemu/osos-2.0.5.body --flat --bootinfo \
    --disk classic-disk.img --max-insns 300000000 --seconds 3600
```

Every number in the tables below comes from that command. Built from
`firmware/runner` with:

```sh
cc -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -I. classic.c dev_dwc2.c \
   usb_classic.c interp.c vcpu.c armemu.c privtrap.c -o /tmp/vpod-classic
```

## Determinism: guest time is virtual, and the report was lying

The guest's sleep is already the model's own: `wfi_sleep()` at
`firmware/runner/classic.c:1289` advances the machine's timers with
`timer_advance()` by the number of ECLK ticks the next event needs, and the
instruction budget of a batch is fixed at 4096. Nothing the guest can see reads
the host clock. The only `clock_gettime` calls in the file are the radio helper's
subprocess deadline (`:4212`, host side, by design) and the elapsed-seconds line
in the run report (`:7052`, `:7215`).

Two runs of the invocation above are **byte-identical**: `diff` of the two full
logs, trace included, reports 0 lines.

The apparent disagreement between a 120 M and a 300 M run was an instrument
defect, not time: the report printed the busiest power-chip registers and then
**cleared the counters it was about to quote** on the cable line. A register that
happened to be busiest was therefore reported as zero right below its own
non-zero line. The cable line now takes its own copy before that loop
(`firmware/runner/classic.c:5822`). After the fix the two budgets agree:
`0x4b` reads 36 times in the 300 M run and 20 times in the 120 M run that stops
earlier.

What stays host-dependent, and is not guest-visible: the wall-clock seconds cap
(only used when `--max-insns` is not given), the radio helper's timeout, and the
elapsed-time figure in the report.

## The register path, and what the model had to learn

`0x8363dec(reg, len, buf)` hardcodes device `0x73` and calls `0x83625b8`
(transmit, `IICSTAT 0xF0` at `0x08362644`) and `0x8362384` (receive,
`IICSTAT 0xB0` at `0x08362414`). The driver loads its register index **before**
the address and the START:

```
@4898044 IICDS   <- 0x004b pc 0x0836225c
@4898101 IICCON  <- 0x0194 pc 0x08362340
@4898411 IICDS   <- 0x00e6 pc 0x08362630
@4898419 IICSTAT <- 0x00f0 pc 0x08362644
```

The model holds that fresh byte (`i2c_hold_valid`) and latches it as the register
at the transmit START. Power-chip `0x4b` now returns `0x07` while a cable is on
the port, so predicate A's bit-2 test answers "cable". Served reads in the
documented run:

```
vpod: i2c serve dev 0x73 reg 0x4b mode 1     x20
vpod: i2c serve dev 0x73 reg 0x12 mode 1     x13
```

## The cable consumer and its next gate

`0x08389A04` polls A, B, C, D and then posts `(4, r1)` through `0x80cccd4`,
which reads the object at `0x089d2fa8` and calls its method `+0x10`. The slot is
**0 for the whole run** (`peek 0x089d2fa8 = 0x00000000` at 300 M), so the post
returns the default `0x11` and no subscriber runs. Nothing in the image writes
that slot: twelve PC-relative loads produce its address and all twelve are
readers, and the only write the bus watch sees is a zero copied by the IRAM
copy loop at `0x22000188`.

The guest's next gate is therefore not the cable: the run ends at
`0x0829b2f8`, inside a linear container scan. The comparison callback there
(`ldrge r0,[r0,#4]; cmpge r0,r1`) is entered **72,972 times in 60 M
instructions** with `r5 = 0x534c5652` (`"RVLS"`) as the tag under test, and the
boot has issued **11 ATA commands** at both 120 M and 300 M. The guest is
spinning in a resource lookup, and the model refuses nothing there: `disk live
328 of 328`, zero unserved registers, no unanswered host request.

## Rockbox against retail, same build

| step | Rockbox | retail |
|---|---|---|
| power-chip status | `oocstat 0x12 1/0`, `mbcs1 0x4b 1/0`, `int1 0x02 2/0` | `oocstat 25/25`, `mbcs1 36/36`, `int1 0/11` |
| registers served | its own map plus the two cable registers | `0x4b` x20, `0x12` x13, plus `0x67..0x6b`, `0x6e`, `0x72`, `0xe6..0xee` |
| dispatch object | not used | `0x089d2fa8` is 0; every post returns `0x11` |
| USB window accesses | 718 | 0 |
| core claimed / host requests | 1 / **11 of 11**, 172 descriptor bytes | 0 / 0 of 11 |
| READ CAPACITY data stage | 0 of 8 bytes in this image | not reached |
| disk | no disk-live line in this invocation | `disk live 328 of 328`, 11 ATA commands |
| panel | n/a | 3 commands, 8 pixel writes |
| budget end | `stopped: instruction limit` | `0x0829b2f8` |

## Unserved registers and gates

- **Served:** `0x4b`, `0x12`, `0x67..0x6b`, `0x6e`, `0x72`, `0xe6..0xee`. No
  retail register is asked for and refused in these runs.
- **Not reached, model-side:** none identified. The scan at `0x0829b2f8` is
  guest code; the model supplies its disk, memory and timers.
- **The dispatch:** `0x089d2fa8` is never created. Expected answer: method
  `+0x10` of that object with `(4, 1)`; actual answer: `0x11` from
  `0x080ccce0`.
- **Firmware's own short-circuit, not a gap:** B (`0x082dc598`), C
  (`0x080bb544`) and D (`0x080c8e94`) are skipped because A answers "cable".

## Not verified

- Why the resource scan never terminates, and what it is looking for by tag
  `"RVLS"`.
- Rockbox's `READ CAPACITY` data stage reports 0 of 8 bytes with the current
  `E.img` at both 40 M and 100 M, and no disk-live line prints for it, so its
  disk-live number is not re-measured here.
- Anything on the player: host runs only.
