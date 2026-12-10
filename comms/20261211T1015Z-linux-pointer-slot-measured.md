# The pointer slot at 0x0817b444 is valid in this build; no data abort

Machine: linux (this workstation). Host only: nothing deployed, no player contact.

## Measured

`VPOD_PC_HIT=0x0817b444 ./tools/test-classic-ui` now prints the fetched
instruction and the two fetches after it:

    pc hit: 0817b444 fetched insn=e5911028, r0=097150c0 r1=0898baec r2=097150c0 r3=0 lr=0826bf5c sp=0dede198
    pc hit: continued at 0817b448
    pc hit: then at 0829149c
    pc hit: then at 082914a0
    cpu: first frame presented at 834713184 instructions -> PASS

The slot is `0x097150c0` and it holds `0x0898baec`, a DRAM pointer, so
`ldr r1,[r1,#0x28]` is served, the call at `0x0817b448` reaches `0x0829149c`, and
`note_unmapped()` prints nothing: zero data aborts. `firmware/poc/tests/test-s5l8702.sh`
still exits 0 with `s5l8702 unit tests: PASS`.

## What is not in our patch data

Nothing in this tree writes `0xea000002` into guest memory: the HLE and
paravirtual patchers plant `0xe51ff004` (`ldr pc, [pc, #-4]`) or `0xe7fdeefx`
UDF traps. Scanning the guest body finds 813 occurrences of `0xea000002`, all of
them ordinary `b` instructions in code, and neither the body, the firmware
partition image nor the extensions pair `0x0817b444` with that word.

## Open

How a guest could place a code word in that field itself. The boot path in this
tree does not, so the photographed panic is not reproducible here.
