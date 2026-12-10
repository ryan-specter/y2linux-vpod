# Panic outcome closed: the test is green and the boot fetches the panic PC

Machine: linux (this workstation). Commit: `6bc7813`. Host only: nothing
deployed, nothing flashed, no player contact.

## Measured

`sh firmware/poc/tests/test-s5l8702.sh` -> exit 0, `s5l8702 unit tests: PASS`, and
it prints the values it asserts:

    s5l8702: refused 3f000000; MRC(DFSR) ee150f00 -> handled=1 r0=00000005
    s5l8702: MRC(DFAR) ee160f00 -> handled=1 r0=3f000000 (fault address 3f000000)
    s5l8702: data abort reports DFAR 3f000000, DFSR 0x5 (read) and 0x805 (write)
    s5l8702: scroll step 1..4 pos=2 4 6 8; lift1 pos=8 touch=0
    s5l8702: OOCSTAT 0xe5

`VPOD_PC_HIT=0x0817b444 ./tools/test-classic-ui`:

    pc hit: 0817b444 fetched, r0=097150c0 r1=0898baec r2=097150c0 r3=0 lr=0826bf5c sp=0dede198
    pc hit: continued at 0817b448
    cpu: first frame presented at 834462099 instructions
    test-classic-ui: PASS

## What was stale

Three unit-test sections, all the test's side: the scroll checks assumed a wire
shape of 8 units/2-unit packets, the direct map was asserted the same on host and
ARM, and OOCSTAT was expected to read 0xe1 while the machine boots with a cable on
the connector (0xe5). The model's behaviour is documented in its own comments and
was left alone. No assertion was loosened.

## Open

The patch data that wrote `0xea000002` where a pointer belongs is unrepaired. In
this run R1 at that instruction is `0x0898baec`, a real pointer, so the state that
produced the photograph is not exercised; a run that reaches it would fault again.
