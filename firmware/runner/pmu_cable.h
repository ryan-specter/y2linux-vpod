#ifndef PODIUM_PMU_CABLE_H
#define PODIUM_PMU_CABLE_H
#include <stdint.h>

/* The PCF50635's external-power level, and with it whether the battery can
 * charge. One function, because every register that reports the cable (MBCS1
 * 0x4b, OOCSTAT 0x12 and the INT3.EXT2ON2R latch) must be derived from the
 * same answer or the guest is told two different things.
 *
 * now_us is the time since the first PMU read. plug_us holds the cable off
 * until that point; unplug_us/replug_us remove and restore it later (a cable
 * taken out and put back while the player runs); 0 means "never". charging is
 * the host battery's charger bit, env_vbus the VPOD_USB_VBUS override. A cable
 * that is held off or unplugged does not charge. */
static inline int pmu_cable_level(uint64_t now_us, uint64_t plug_us,
                                  uint64_t unplug_us, uint64_t replug_us,
                                  int charging, int env_vbus) {
    if (plug_us && now_us < plug_us)
        return 0;
    if (unplug_us && now_us >= unplug_us &&
        (!replug_us || now_us < replug_us))
        return 0;
    if (charging)
        return 1;
    return env_vbus;
}
#endif
