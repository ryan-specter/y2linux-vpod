# Retail cable path: register selection is already implemented; the wall moved

Machine: linux (this workstation). Host only: nothing deployed, no player contact.

## Measured

`VPOD_I2C_TRACE=1 tools/test-vpod-classic.sh` -> exit 0, suite PASS. The trace
shows the guest's write-index then read pair landing on the register it named:

    i2c: addr 0xe6 (dev 0x73 reg 0xe6)
    i2c: data 0x4b (dev 0x73 reg 0xe6)
    i2c deliver dev 0x73 reg 0x4b
    i2c: addr 0xe7 (dev 0x73 reg 0x4b)
    i2c: read 0x00 (dev 0x73 reg 0x4c)

So `docs/RETAIL-CABLE-PATH.md`'s first next-step - carry the register index across
the transmit/receive pair - is already done in `i2c_step()` (`i2c_reg_saved` on
START, restored on STOP). The document is corrected.

## Still open

Retail claims the USB core 0 times and answers 0 of 11 host requests, while the
other guest on the same machine claims it and answers 11 of 11. The byte read at
`0x4b` in the flat run was `0x00` (no cable) against `0x03` in the cable-present
boot log, so the register follows the cable. The next probe is what the firmware
does with the level after the read, not the read itself.
