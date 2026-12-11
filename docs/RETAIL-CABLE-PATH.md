# Retail's cable path: determinism, the register path, and the lookup it stalls in

Measured 2026-12-11 on the host, retail body `osos-2.0.5` against
`classic-disk.img`. Nothing was deployed and the player was not contacted.

## The documented invocation

```sh
cd firmware/.cache/classic
VPOD_I2C_READS=1 /tmp/vpod-classic qemu/osos-2.0.5.body --flat --bootinfo \
    --disk classic-disk.img --max-insns 300000000 --seconds 3600
```

Built from `firmware/runner` with:

```sh
cc -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -I. classic.c dev_dwc2.c \
   usb_classic.c interp.c vcpu.c armemu.c privtrap.c -o /tmp/vpod-classic
```

**Two runs of that command diff to zero lines over the full log, trace
included.**

## Which runner is the machine

`firmware/runner/classic.c` is the runner for this body on this host: it boots
`osos-2.0.5`, paints the panel and passes `tools/test-vpod-classic.sh`. The
production runner `firmware/runner/s5l8702.c` is a second, in-progress machine;
it is **not** the documented path for these numbers and nothing in this
document comes from it. The duplicate is retired here by naming one runner, not
by deleting another session's work in progress.

## Determinism

Guest time is the model's own: `wfi_sleep()` (`classic.c:1289`) advances the
machine's timers by the ticks the next event needs, and the interpreter batch is
fixed at 4096 instructions. The only host-clock reads are the radio helper's
subprocess deadline and the elapsed-time report line; neither reaches the guest.

The earlier budget-to-budget disagreement was an instrument defect: the report
printed the busiest power-chip register and then cleared its counters, so a
register that happened to be busiest was reported as zero on the cable line one
line below. The cable line now snapshots its six values first
(`classic.c:5822`). After the fix the budgets agree: `0x4b` is read 36 times at
300 M and 20 times at 120 M.

## The register path

`0x8363dec(reg, len, buf)` hardcodes device `0x73` and calls `0x83625b8`
(transmit, `IICSTAT 0xF0` at `0x08362644`) and `0x8362384` (receive,
`IICSTAT 0xB0` at `0x08362414`). The driver loads its register index **before**
the address and the START (`@4898044 IICDS 0x004b`, `@4898101 IICCON 0x0194`,
`@4898411 IICDS 0x00e6`, `@4898419 IICSTAT 0x00f0`). The model holds that fresh
byte and latches it at the transmit START, so `0x4b` and `0x12` are served as
reads and `0x4b` returns `0x07` with a cable on the port.

## The cable consumer and its next gate

`0x08389A04` polls A, B, C, D, then posts `(4, r1)` through `0x80cccd4`, which
calls method `+0x10` of the object at `0x089d2fa8`. The slot is **0 for the whole
run** (`peek = 0x00000000`), so the post returns `0x11` and no subscriber runs.
Twelve PC-relative loads produce that address and every one is a reader; the
only write the bus watch sees is a zero copied by the IRAM copy loop at
`0x22000188`. The guest never creates the object, so this is not a registration
the model drops.

**The gate the guest is in:** a four-character name lookup. `0x081c7e7c` loads
the tag `0x534c5652` (`"RVLS"`) and calls `0x8193fa8` with it to create a
72-byte object, and the string `RVLS` appears exactly once in the body
(file offset `0x1D2F78`) and **nowhere on `classic-disk.img`**. The run ends at
`0x0829b2f8`, the comparator of the container scan, entered **72,972 times in
60 M**, and the ATA command count is **11 at both 120 M and 300 M**: the guest
issues no new disk command while it scans. The model supplies the disk it asks
for (`disk live 328 of 328`), its timers and its memory, and refuses nothing;
what is missing is a resource the lookup wants, and that is a media question,
not a machine question, unless a later trace shows the lookup is over a list the
model should have filled.

## Rockbox against retail, same build

| step | Rockbox | retail |
|---|---|---|
| power-chip status | `oocstat 0x12 1/0`, `mbcs1 0x4b 1/0`, `int1 0x02 2/0` | `oocstat 25/25`, `mbcs1 36/36`, `int1 0/11` |
| registers served | its own map plus the cable registers | `0x4b` x20, `0x12` x13, plus `0x67..0x6b`, `0x6e`, `0x72`, `0xe6..0xee` |
| dispatch object | not used | `0x089d2fa8` is 0; every post returns `0x11` |
| USB window accesses | non-zero (718 in the comparable run) | 0 |
| core claimed / host requests | 1 / **11 of 11**, 172 descriptor bytes | 0 / 0 of 11 |
| READ CAPACITY data stage | **0 of 8 bytes** - the guest arms `ep1 IN, 0 bytes, dma 0x00000000` for it | not reached |
| disk | no disk-live line in this invocation | `disk live 328 of 328`, 11 ATA commands |
| panel | n/a | 3 commands, 8 pixel writes |
| budget end | instruction limit | `0x0829b2f8` |

## Unserved registers and gates

- **Served:** `0x4b`, `0x12`, `0x67..0x6b`, `0x6e`, `0x72`, `0xe6..0xee`. No
  retail register is asked for and refused.
- **Model-side unserved:** none found in this pass. The scan is guest code.
- **The dispatch:** `0x089d2fa8` is never created; expected answer is method
  `+0x10` with `(4, 1)`, actual answer is `0x11` from `0x080ccce0`.
- **Firmware's own short-circuit, not a gap:** B (`0x082dc598`), C
  (`0x080bb544`), D (`0x080c8e94`) are skipped because A answers "cable".
- **Media gap, stated as such:** the `"RVLS"` lookup has no match on the disk
  image, and the guest issues no further ATA command while scanning it.

## Not verified

- Whether the `"RVLS"` lookup reads the disk or only the loaded image; the
  string is in the body, not on the disk, and the lookup function
  `0x8193fa8` is not yet traced.
- Rockbox's READ CAPACITY data stage is **not** back to a pass. With the
  current `E.img` the only transfer the guest arms for it is
  `xfer: ep1 IN armed, 0 bytes, dma 0x00000000` (40 M and 100 M alike), so the
  host reports 0 of 8 bytes and no disk-live line prints. Whether that is a
  real zero-length packet or an arm whose size and DMA address are written
  after the enable is not established, so no fix is invented for it.
- Anything on the player: host runs only.
