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
    puts("pmu cable contract: ok");
    return 0;
}
