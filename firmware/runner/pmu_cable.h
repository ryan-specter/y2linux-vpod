#ifndef PODIUM_PMU_CABLE_H
#define PODIUM_PMU_CABLE_H
#include <stdint.h>

/* The PCF50635's external-power level, and with it whether the battery can
 * charge. One function, because every register that reports the cable (MBCS1
 * 0x4b, OOCSTAT 0x12 and the INT2.EXT2ON2R/EXT2ON2F latches) must be derived from the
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
 * carries USBPRES|USBOK and bit 2, the bit the guest power task tests at
 * 0x082dbe0c (`and #4, lsr #2`) before it will read the charger-status pin.
 * ADAPTOK (bit 3) stays clear: that bit puts the retail manager into a
 * full-screen charging lock. INT2 0x03 bit 4 is EXT2ON2R and bit 5 is EXT2ON2F. */
static inline uint8_t pmu_oocstat(int cable) {
    return (uint8_t)(0xe1u | (cable ? 0x04u : 0u));
}
static inline uint8_t pmu_mbcs1(int cable) { return cable ? 0x07u : 0x00u; }
static inline uint8_t pmu_int2_edge(void) { return 0x10u; }  /* EXTON2 rising */
static inline uint8_t pmu_int2_fall(void) { return 0x20u; }  /* EXTON2 falling */
static inline uint8_t pmu_int2_any(void) { return 0x30u; }

/* What a read of `reg` returns at cable level `vbus`: OOCSTAT is derived from
 * the level on every read; every other register is the stored file, so an
 * unrelated read returns data and never rewrites MBCS1. */
static inline uint8_t pmu_read_value(uint8_t reg, int vbus, const uint8_t *stored) {
    return reg == 0x12u ? pmu_oocstat(vbus) : stored[reg];
}
/* The latch after one level sample: a 0-to-1 change adds EXT2ON2R and a
 * 1-to-0 change adds EXT2ON2F (PCF50635 INT2 bits 4 and 5). Both are
 * clear-on-read and both assert the shared INT pin. An unplug that set no
 * latch was invisible until the guest's slow fallback poll, which left
 * Charging on screen for a minute after the cable came out. */
static inline uint8_t pmu_latch_next(uint8_t int2, int prev, int now) {
    if (prev == 0 && now) return (uint8_t)(int2 | pmu_int2_edge());
    if (prev == 1 && !now) return (uint8_t)(int2 | pmu_int2_fall());
    return int2;
}
#endif
