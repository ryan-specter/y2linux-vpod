# Coverage: the proof that every access is accounted for

Status: 2026-12-14. A boot is not evidence. This page defines the six ledgers
that together prove the HAL answered **every** execution, trap, interrupt and DMA
the guest performed, and define the run as failed when one is missing.

The existing hooks in `firmware/runner/classic.c` are the base: 4 KiB page
coverage, `VPOD_HOT`, `VPOD_COUNT_PC`, `VPOD_SAMPLE`, `VPOD_PC_HIT` and
`VPOD_STORE_HIST`. They answer "was this page touched". The ledgers below answer
"was it answered correctly, by which model, and does the answer match a real
device".

## 1. The six ledgers

| # | Ledger | Question it answers | Recorded per | Fails when |
|---|---|---|---|---|
| 1 | **MMIO hit map** | which register was read or written, and with what | offset, width, value, pc page | an access lands on an unlisted window, or a read returns a value the model did not compute |
| 2 | **IRQ ledger** | which line fired, how often, and why | line, count, source bit, guest handler | a line that a path needs never fires, or fires >10x its expected rate |
| 3 | **DMA ledger** | which channel moved what | channel, direction, length, first 16 bytes, completion | a programmed transfer never runs, or runs with the wrong length |
| 4 | **Trap ledger** | which fault was taken and what caused it | fault kind, pc, target, decoded instruction | an unexplained fault, or a fault loop on one instruction |
| 5 | **Function attribution** | which guest function caused each access | pc page -> function name, count | a hot page has no attribution, or an access has no plausible caller |
| 6 | **Fallback ledger** | which model answered when two were possible | adaptive choice, path taken, value | a path is taken that the firmware's own reads contradict |

Each ledger is written on every reference run, for every firmware family. They
are compared, not merely printed: `12.5`.

## 2. What "accounted for" means

For a run to pass, all of these must be true:

1. **Every touched MMIO page is in the hit map**, and every offset in it maps to
   a named field in `09-device-map.md` §2.
2. **Every raise in the IRQ ledger has a cause** in the model, and every cause
   the guest acted on has a raise.
3. **Every DMA the guest programmed completed** with the length and order it
   asked for, or was refused with the device's own error contract.
4. **Every fault in the trap ledger is decoded** to an instruction and a model
   action. An undecoded fault is a hole.
5. **Every hot pc page (top 200 by count) has a function attribution.** Pages
   without one are listed, with a reason, in the run report.
6. **No fallback fired that the guest's own read contradicted.** An adaptive
   answer must be consistent with what the firmware then did.
7. **The hole table** (`09-device-map.md` §14) has no row touched by the run.

## 3. Function attribution

Attribution is the link between a coverage page and a reason. Three sources, in
order of strength:

1. **Symbol/signature**: a known function from `RE-MAP.md` (name, address, entry
   bytes).
2. **Call context**: the return address on the guest stack points into a known
   function, so the callee is attributed by its caller.
3. **Behaviour**: the page performs a recognisable sequence (a specific register
   order) that only one subsystem does.

A function record holds: name, entry, end, tier (guest driver, guest UI, guest
runtime, unknown), the windows it touches, the lines it waits on, and the
evidence that named it. Unknown is a valid value, but the **count** of unknown
hot pages is a release metric that must trend to zero.

Attribution never enters the HAL: it is a debugging index, not a branch. Code in
`firmware/runner` may not read an attributed address to decide behaviour
(invariant 2 of `11-hal-contract.md`).

## 4. Differential coverage

The same ledger set is captured for two guests on the same run path. The value is
in the difference:

| Comparison | What it reveals |
|---|---|
| retail 2.0.5 vs RepriseOS | which windows the payload add, and whether they are modelled |
| retail vs Rockbox `ipod6g` | two independent drivers for the same silicon: any register either one uses must be modelled |
| Rockbox 6G vs 6G-fork | whether a fork needs anything the base does not |
| Classic vs Video machine | which contracts are genuinely shared and which are per-silicon |
| Y2 run vs real Classic capture (where available) | the ground truth for register values |

A window used by **either** guest must be in the map. That is how a firmware that
does not exist yet gets served: the union of the observed contracts is the model,
not one product's behaviour.

## 5. The report

One run writes one report, under `docs/evidence/<date>-coverage-<firmware>/`:

```
run.json          build hash, flags, firmware, duration, verdict
mmio.tsv          window, offset, width, reads, writes, last value, model
irq.tsv           line, count, cause, handler page
dma.tsv           channel, direction, length, first16, completed
trap.tsv          kind, pc, target, decode, count
functions.tsv     page, function, tier, count, source
fallback.tsv      question, choice, value, guest corroboration
holes.txt         every unlisted or undecoded access, with the pc
```

`run.json` carries `verdict: pass|fail` and the list of failed rules. A pass with
`holes.txt` non-empty is not possible: the runner exits non-zero.

## 6. The commands

| Command | Effect |
|---|---|
| `tools/hwmap check` | the code and `hardware/ipod-map.tsv` agree; anti-drift |
| `tools/coverage run <firmware>` | boot, drive a scripted path, write the report |
| `tools/coverage diff <a> <b>` | the union/difference report in §4 |
| `tools/coverage gate <report>` | exits non-zero if any rule in §2 fails |

The scripted path is small and fixed, so reports are comparable: boot to menu,
one list scroll each way, one volume step, open Extras > Clock for 30 s, attach
a host and detach, sleep and resume. Each step has a coverage expectation, so a
missing raise is visible.

## 7. Growth policy

- Add a fact to `09-device-map.md`, then to `hardware/ipod-map.tsv` with a source
  file and a literal that `tools/hwmap check` can find, then use it in code.
- Never add a model that the map does not describe.
- When a run finds an unlisted window, the fix is the map first, the model
  second, the run third.
- A hole closes only when a run shows the access answered and the guest's next
  state correct. A closed hole gets a regression row.

## 8. What coverage does not prove

- It does not prove the value is right for the real silicon. Only a real-device
  capture or a known-good behaviour does that.
- It does not prove the panel is right. Frames are checked by capture
  (`07-validation-lab.md`).
- It does not prove audible sound. That needs a microphone pass.
- It does not prove a host sync. That needs a real host mount and a guest read.

Coverage proves there are no unseen holes. The other proofs are named per feature
in `13-delivery.md`.
