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
/* The register encodings the guest reads, kept beside the level so the PMU
 * cable test pins the mapping and not only the level: OOCSTAT 0x12 carries
 * ONKEY|SYSOK|BATOK|TMPOK plus EXT2ON2 (bit 2) for the cable; MBCS1 0x4b
 * carries USBPRES|USBOK; INT3 0x03 bit 4 is EXT2ON2R, the edge latch. */
static inline uint8_t pmu_oocstat(int cable) {
    return (uint8_t)(0xe1u | (cable ? 0x04u : 0u));
}
static inline uint8_t pmu_mbcs1(int cable) { return cable ? 0x03u : 0x00u; }
static inline uint8_t pmu_int3_edge(void) { return 0x10u; }

/* What a read of `reg` returns at cable level `vbus`: OOCSTAT is derived from
 * the level on every read; every other register is the stored file, so an
 * unrelated read returns data and never rewrites MBCS1. */
static inline uint8_t pmu_read_value(uint8_t reg, int vbus, const uint8_t *stored) {
    return reg == 0x12u ? pmu_oocstat(vbus) : stored[reg];
}
/* The latch after one level sample: a 0-to-1 change adds EXT2ON2R, an unplug
 * keeps it (the PCF50635 latch is not cleared by the cable going away). */
static inline uint8_t pmu_latch_next(uint8_t int3, int prev, int now) {
    return (prev == 0 && now) ? (uint8_t)(int3 | pmu_int3_edge()) : int3;
}
#endif
