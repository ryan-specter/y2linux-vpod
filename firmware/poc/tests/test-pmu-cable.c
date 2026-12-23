/* The PMU cable contract, asserted without a machine: the three registers the
 * guest reads are all derived from this one level, so these cases pin what the
 * runner reports at reset, across a late plug and across an unplug/replug. */
#include <assert.h>
#include <stdio.h>
#include "pmu_cable.h"

int main(void) {
    /* Cable held off: no external power, and the host charging bit cannot
     * override the hold (a cable that is not there does not charge). */
    assert(pmu_cable_level(5000000, 40000000, 0, 0, 1, 1) == 0);
    /* The plug edge itself and everything after it. */
    assert(pmu_cable_level(40000000, 40000000, 0, 0, 1, 1) == 1);
    assert(pmu_cable_level(41000000, 40000000, 0, 0, 1, 1) == 1);
    /* Unplugged after boot, then put back: down in the window, up after. */
    assert(pmu_cable_level(32000000, 0, 30000000, 35000000, 1, 1) == 0);
    assert(pmu_cable_level(34999999, 0, 30000000, 35000000, 1, 1) == 0);
    assert(pmu_cable_level(36000000, 0, 30000000, 35000000, 1, 1) == 1);
    /* Default: no window, the host says charging -> cable in. On battery with
     * no override -> no cable. */
    assert(pmu_cable_level(0, 0, 0, 0, 1, 0) == 1);
    assert(pmu_cable_level(0, 0, 0, 0, 0, 0) == 0);
    assert(pmu_cable_level(0, 0, 0, 0, 0, 1) == 1);
    /* The registers the guest reads, from the same level: the cable bit in
     * OOCSTAT, USBPRES|USBOK|bit2 in MBCS1, EXT2ON2R in INT2. */
    assert(pmu_oocstat(0) == 0xe1);
    assert(pmu_oocstat(1) == 0xe5);
    assert(pmu_mbcs1(0) == 0x00);
    assert(pmu_mbcs1(1) == 0x07);
    assert(pmu_int2_edge() == 0x10);
    assert(pmu_int2_fall() == 0x20);
    assert(pmu_int2_any() == 0x30);
    /* The reader itself: a sample of 0x4b then 0x12 after an edge agrees, and
     * a read of an unrelated register returns stored data without rewriting
     * MBCS1 (the edge refresh is the only writer). */
    uint8_t stored[256] = {0};
    assert(pmu_read_value(0x4b, 0, stored) == 0x00);
    stored[0x4b] = pmu_mbcs1(1);              /* what pmu_cable_edge stores */
    assert(pmu_read_value(0x4b, 1, stored) == 0x07);
    assert(pmu_read_value(0x12, 1, stored) == 0xe5);
    stored[0x55] = 0xaa;
    assert(pmu_read_value(0x55, 1, stored) == 0xaa);
    assert(stored[0x4b] == 0x07);             /* unrelated read wrote nothing */
    /* The latch action: EXT2ON2R on the rising edge and EXT2ON2F on the
     * falling edge, so an unplug wakes the guest's power task as well. */
    assert(pmu_latch_next(0x00, 0, 0) == 0x00);
    assert(pmu_latch_next(0x00, 0, 1) == 0x10);
    assert(pmu_latch_next(0x00, 1, 0) == 0x20);
    assert(pmu_latch_next(0x10, 1, 0) == 0x30);
    assert(pmu_latch_next(0x10, 1, 1) == 0x10);
    puts("pmu cable contract: ok");
    return 0;
}
